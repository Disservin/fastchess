#pragma once

#ifndef _WIN64

#    include <engine/process/iprocess.hpp>

#    include <algorithm>
#    include <array>
#    include <cassert>
#    include <chrono>
#    include <limits>
#    include <string>
#    include <string_view>
#    include <thread>
#    include <vector>

#    include <errno.h>
#    include <fcntl.h>
#    include <poll.h>
#    include <signal.h>
#    include <spawn.h>
#    include <string.h>
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <unistd.h>

#    include <affinity/affinity.hpp>
#    include <argv_split.hpp>
#    include <core/globals/globals.hpp>
#    include <core/logger/logger.hpp>
#    include <engine/process/interrupt.hpp>
#    include <engine/process/line_reader.hpp>
#    include <engine/process/pipe.hpp>
#    include <engine/process/signal.hpp>
#    include <engine/process/spawn_posix.hpp>
#    include <engine/process/stream_posix.hpp>
#    include <types/exception.hpp>

extern char** environ;

namespace fastchess::engine::process {

class Process : public IProcess {
   public:
    virtual ~Process() override { terminate(); }

    Result init(const std::string& wd, const std::string& command, const std::string& args,
                const std::string& log_name) override {
        assert(!is_initialized_);

        wd_       = wd;
        command_  = command;
        args_     = args;
        log_name_ = log_name;

        is_initialized_ = true;
        startup_error_  = false;

#    ifdef NO_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
        command_ = getPath(wd_, command_);
#    endif

        argv_split parser(command_);
        parser.parse(args_);
        char* const* execv_argv = (char* const*)parser.argv();

        const auto success = spawnWith(execv_argv, posix_spawnp)  //
                                 .on_error([&]() { return spawnWith(execv_argv, posix_spawn); });

        if (success.code != Status::OK) {
            startup_error_ = true;
            return Result::Error(success.message);
        }

        stdout_ = Stream(stdout_pipe_.read_end(), LineReader(Standard::OUTPUT, log_name_, realtime_logging_));

        // stderr is only read when logging
        stderr_ = Logger::should_log_
                      ? Stream(stderr_pipe_.read_end(), LineReader(Standard::ERR, log_name_, realtime_logging_))
                      : Stream();

        // create a control pipe to interrupt polling when terminating
        interrupt_.cleanup();
        if (!interrupt_.setup())
            LOG_WARN_THREAD("Failed to create the interrupt pipe for engine {} ({}), stopping it may wait for its timeout",
                            log_name_, strerror(errno));

        // Append the process to the list of running processes
        // which are killed when the program exits, as a last resort
        process_list.push(ProcessInformation{process_pid_, interrupt_.get_write_fd()});

        // Close the parent's duplicates of the child-owned pipe ends so EOF/HUP
        // is observable when the child exits. macOS uses a pipe-based interrupt
        // fallback, so this cannot depend on eventfd availability.
        stdout_pipe_.close_write_end();
        stderr_pipe_.close_write_end();
        stdin_pipe_.close_read_end();

        if (interrupt_.has_eventfd()) {
            LOG_TRACE("Using eventfd for process interrupt signaling");
        }

        return Result::OK();
    }

    Result alive() noexcept override {
        assert(is_initialized_);

        return state() == State::RUNNING ? Result::OK() : Result::Error("process terminated");
    }

    bool setAffinity(const std::vector<int>& cpus) noexcept override {
        assert(is_initialized_);
        // Apple does not support setting the affinity of a pid
#    ifdef __APPLE__
        assert(false && "This function should not be called on Apple devices");
#    endif

        return affinity::setProcessAffinity(cpus, process_pid_);
    }

    void terminate() {
        if (startup_error_) {
            is_initialized_ = false;
            return;
        }

        if (!is_initialized_) return;

        process_list.remove_if([this](const ProcessInformation& pi) { return pi.identifier == process_pid_; });

        // The engine sees the end of its input, and a write nobody reads anymore fails instead of blocking: otherwise
        // an engine that waits for either would only end once it is killed.
        closePipes();

        const int status = waitAndKillGroup();

        // log the status of the process
        Logger::readFromEngine(signalToString(status), time::datetime_precise(), log_name_, true);
        is_initialized_ = false;
    }

    void setupRead() override {
        stdout_.lines().dropPartial();
        stderr_.lines().dropPartial();
    }

    // Read stdout until the line matches searchword or timeout is reached
    // 0 means no timeout clears the lines vector
    Result readOutput(std::vector<Line>& lines, std::string_view searchword,
                      std::chrono::milliseconds threshold) override {
        assert(is_initialized_);
        lines.clear();

        // lines a previous call read after its searchword
        if (stdout_.lines().takeLines(lines, searchword, line_callback_)) return Result::OK();

        const int timeout_ms = pollTimeout(threshold);

        enum { OUT, INTERRUPT, ERR, COUNT };

        std::array<pollfd, COUNT> fds{};
        fds[OUT]       = {stdout_pipe_.read_end(), POLLIN, 0};
        fds[INTERRUPT] = {interrupt_.get_read_fd(), POLLIN, 0};
        fds[ERR]       = {stderr_.fd(), POLLIN, 0};

        // stderr is only read when logging
        const nfds_t fds_count = Logger::should_log_ ? COUNT : ERR;

        // Continue reading output lines until the line
        // matches the specified searchword or a timeout occurs
        while (true) {
            // We prefer to use poll instead of select because
            // poll is more efficient and select has a filedescriptor limit of 1024
            // which can be a problem when running with a high concurrency
            int ready     = 0;
            int remaining = timeout_ms;

            // A process started by the engine may keep the pipe open, so the end of the engine is not always seen as
            // its end. Look for it only while there is no output, to not spend any time on it when there is.
            do {
                const int wait = remaining < 0 ? idle_check_ms : (std::min)(remaining, idle_check_ms);

                ready = poll(fds.data(), fds_count, wait);
                if (ready != 0) break;

                if (remaining > 0) remaining -= wait;
                if (!alive()) return engineEnded(lines, "process terminated");
            } while (remaining != 0);

            if (ready == -1) return Result::Error("poll failed");
            if (ready == 0) {
                stdout_.lines().takePartial(lines);
                stderr_.lines().takePartial(lines);
                return Result{Status::TIMEOUT, "timeout"};
            }

            // 1. Check Interrupt
            if (fds[INTERRUPT].revents & POLLIN) {
                [[maybe_unused]] uint64_t junk;
                [[maybe_unused]] auto r = read(fds[INTERRUPT].fd, &junk, sizeof(junk));
                assert(junk > 0);
                return Result::Error("Interrupted by control pipe");
            }

            // 2. Check Stdout
            // POLLHUP may come with data still in the pipe, read() only reports the end once it is empty.
            if (fds[OUT].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (!stdout_.read()) return engineEnded(lines, "Engine crashed (stdout)");
                if (stdout_.lines().takeLines(lines, searchword, line_callback_)) return Result::OK();
            }

            // 3. Check Stderr
            if (fds[ERR].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (stderr_.read()) {
                    stderr_.lines().takeLines(lines);
                } else {
                    // the engine may close its stderr and go on, only the end of stdout is the end of the engine
                    stderr_.lines().takePartial(lines);
                    stderr_     = Stream();
                    fds[ERR].fd = -1;
                }
            }
        }
    }

    Result writeInput(const std::string& input) noexcept override {
        assert(is_initialized_);
        if (!alive()) return Result::Error("process not alive");

        if (write(stdin_pipe_.write_end(), input.c_str(), input.size()) == -1) {
            return Result::Error(strerror(errno));
        }

        return Result::OK();
    }

   private:
    void closePipes() {
        stdout_ = Stream();
        stderr_ = Stream();
        stdout_pipe_.close_fds();
        stdin_pipe_.close_fds();
        stderr_pipe_.close_fds();
    }

    template <typename SpawnFunc>
    Result spawnWith(char* const* execv_argv, SpawnFunc spawn_func) {
        try {
            // reset pipes each attempt
            stdin_pipe_  = {};
            stdout_pipe_ = {};

            if (Logger::should_log_) {
                stderr_pipe_ = {};
            } else {
                stderr_pipe_.close_fds();
            }

            SpawnFileActions fa;

            fa.add_dup2(stdin_pipe_.read_end(), STDIN_FILENO);
            fa.add_dup2(stdout_pipe_.write_end(), STDOUT_FILENO);

            if (Logger::should_log_) {
                fa.add_dup2(stderr_pipe_.write_end(), STDERR_FILENO);
            }

            fa.add_workdir(wd_);

            SpawnAttributes attr;
            attr.reset_sigpipe();
            attr.set_own_process_group();

            const int rc =
                spawn_func(&process_pid_, command_.c_str(), &fa.actions, &attr.attributes, execv_argv, environ);
            if (rc != 0) {
                throw fastchess_exception::format("posix_spawn failed: {}", std::strerror(rc));
            }
        } catch (const std::exception& e) {
            return Result::Error(e.what());
        }

        return Result::OK();
    }

    // How long there has to be no output before looking whether the engine has exited.
    static constexpr int idle_check_ms = 1000;

    enum class State { RUNNING, EXITED, GONE };

    // Leaves the exit status to be collected: until it is, neither the pid nor the process group can belong to another
    // process. GONE if there is no such child.
    [[nodiscard]] State state() const noexcept {
        siginfo_t info{};
        if (waitid(P_PID, static_cast<id_t>(process_pid_), &info, WEXITED | WNOHANG | WNOWAIT) != 0) return State::GONE;
        return info.si_pid == 0 ? State::RUNNING : State::EXITED;
    }

    // Gives the engine time to exit, then ends whatever is left of it and of the processes it started.
    int waitAndKillGroup() {
        const auto start = std::chrono::steady_clock::now();

        // most engines exit at once, look often at first and then less and less
        constexpr std::chrono::milliseconds max_delay{100};
        std::chrono::milliseconds delay{1};

        auto current = state();
        while (current == State::RUNNING && std::chrono::steady_clock::now() - start < IProcess::kill_timeout) {
            std::this_thread::sleep_for(delay);
            delay   = (std::min)(delay * 2, max_delay);
            current = state();
        }

        int status = 0;
        // the pid may already belong to another process
        if (current == State::GONE) return status;

        if (current == State::RUNNING) LOG_TRACE_THREAD("Force terminating process with pid: {}", process_pid_);

        kill(-process_pid_, SIGKILL);
        while (waitpid(process_pid_, &status, 0) == -1 && errno == EINTR) {
        }

        LOG_TRACE_THREAD("Process with pid: {} terminated with status: {}", process_pid_, status);

        return status;
    }

    static int pollTimeout(std::chrono::milliseconds threshold) {
        // wait indefinitely
        if (threshold.count() <= 0) return -1;
        // poll() takes an int: a longer wait is capped rather than truncated (2^32 ms + 1 would be 1 ms).
        if (threshold.count() > (std::numeric_limits<int>::max)()) return (std::numeric_limits<int>::max)();
        return static_cast<int>(threshold.count());
    }

    // The engine closed one of its pipes: whatever it wrote before that is already in the pipes, read it so that
    // its last lines (e.g. why it failed) are not lost. Nothing is awaited, a process started by the engine may
    // keep a pipe open.
    Result engineEnded(std::vector<Line>& lines, const std::string& reason) {
        stdout_.readRemaining(lines, line_callback_);
        stderr_.readRemaining(lines);
        return Result::Error(reason);
    }

   private:
    std::string wd_;
    std::string command_;
    std::string args_;
    std::string log_name_;

    Stream stdout_;
    Stream stderr_;

    bool is_initialized_ = false;
    bool startup_error_  = false;

    pid_t process_pid_{0};
    Pipe stdout_pipe_, stdin_pipe_, stderr_pipe_;

    InterruptSignaler interrupt_{};
};

}  // namespace fastchess::engine::process

#endif
