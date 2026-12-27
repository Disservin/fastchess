#pragma once

#ifndef _WIN64

#    include <engine/process/iprocess.hpp>

#    include <algorithm>
#    include <array>
#    include <cassert>
#    include <chrono>
#    include <limits>
#    include <optional>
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
#    include <core/threading/thread_vector.hpp>
#    include <engine/process/interrupt.hpp>
#    include <engine/process/line_buffer.hpp>
#    include <engine/process/pipe.hpp>
#    include <engine/process/signal.hpp>
#    include <types/exception.hpp>

extern char** environ;

#    if !defined(HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR) && !defined(HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR_NP)
#        define NO_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR 1
#    endif

/* Available on:
 * - Solaris/illumos
 * - macOS 10.15 (Catalina) and newer
 * - glibc 2.29 and newer
 * - FreeBSD 13.1 and newer
 */
static inline int portable_spawn_file_actions_addchdir(posix_spawn_file_actions_t* file_actions, const char* path) {
#    ifdef HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
    return posix_spawn_file_actions_addchdir(file_actions, path);
#    elif HAVE_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR_NP
    return posix_spawn_file_actions_addchdir_np(file_actions, path);
#    else
    // Fall back to no-op or error if neither variant is available
    (void)file_actions;
    (void)path;
    return ENOSYS;
#    endif
}

namespace fastchess {
extern util::ThreadVector<ProcessInformation> process_list;

namespace engine::process {

class Stream {
   public:
    Stream() = default;

    Stream(int fd, bool realtime_logging, Standard type, const std::string& log_name)
        : fd_(fd), realtime_logging_(realtime_logging), log_name_(log_name), type_(type) {
        line_.reserve(300);
    }

    // -1 if there is nothing to read
    [[nodiscard]] int fd() const { return fd_; }

    // Reads what is in the pipe into the line buffer.
    Result read() {
        const ssize_t bytes_read = ::read(fd_, buffer_.data(), buffer_.size());

        if (bytes_read == -1) {
            return Result::Error("read failed");
        }

        if (bytes_read == 0) {
            return Result::Error("EOF");
        }

        lines_.append({buffer_.data(), static_cast<size_t>(bytes_read)});
        return Result::OK();
    }

    // Takes the complete lines out of the line buffer, up to the first one starting with searchword. Returns true
    // if it was found, the lines after it stay for the next call.
    [[nodiscard]] bool takeLines(std::vector<Line>& lines, std::string_view searchword,
                                 const IProcess::LineCallback* callback = nullptr) {
        while (lines_.next(line_)) {
            addLine(lines);

            if (callback && *callback) (*callback)(line_);

            if (!searchword.empty() && line_.rfind(searchword, 0) == 0) return true;
        }

        return false;
    }

    void setup() { lines_.dropPartial(); }

    void flushPartial(std::vector<Line>& lines) {
        if (lines_.takePartial(line_)) addLine(lines);
    }

    // Read what is already in the pipe without waiting for more, then keep a last line without a newline.
    void readRemaining(std::vector<Line>& lines, const IProcess::LineCallback* callback = nullptr) {
        pollfd pfd{fd_, POLLIN, 0};

        do {
            (void)takeLines(lines, "", callback);
        } while (poll(&pfd, 1, 0) > 0 && read().code == Status::OK);

        flushPartial(lines);
    }

   private:
    void addLine(std::vector<Line>& lines) const {
        const auto ts = Logger::should_log_ ? time::datetime_precise() : "";

        lines.emplace_back(Line{line_, ts, type_});

        if (realtime_logging_) {
            Logger::readFromEngine(line_, ts, log_name_, type_ == Standard::ERR);
        }
    }

    // a negative fd is ignored by poll(), so a stream that was never set up has nothing to read
    int fd_                = -1;
    bool realtime_logging_ = false;

    std::string log_name_;
    Standard type_;

    std::array<char, 4096> buffer_{};
    LineBuffer lines_{"\r\n"};
    // the line taken out of lines_ last, avoids reallocations
    std::string line_;
};

class Process : public IProcess {
   public:
    virtual ~Process() override { terminate(); }

    Result init(const std::string& wd, const std::string& command, const std::string& args,
                const std::string& log_name) override {
        assert(!is_initalized_);

        wd_       = wd;
        command_  = command;
        args_     = args;
        log_name_ = log_name;

        is_initalized_ = true;
        startup_error_ = false;

#    ifdef NO_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
        command_ = getPath(wd_, command_);
#    endif

        argv_split parser(command_);
        parser.parse(args_);
        char* const* execv_argv = (char* const*)parser.argv();

        const auto success = spawn_with(execv_argv, posix_spawnp)  //
                                 .on_error([&]() { return spawn_with(execv_argv, posix_spawn); });

        if (success.code != Status::OK) {
            startup_error_ = true;
            return Result::Error(success.message);
        }

        sg_out_ = Stream(in_pipe_.read_end(), realtime_logging_, Standard::OUTPUT, log_name_);

        // stderr is only read when logging
        sg_err_ =
            Logger::should_log_ ? Stream(err_pipe_.read_end(), realtime_logging_, Standard::ERR, log_name_) : Stream();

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
        in_pipe_.close_write_end();
        err_pipe_.close_write_end();
        out_pipe_.close_read_end();

        if (interrupt_.has_eventfd()) {
            LOG_TRACE("Using eventfd for process interrupt signaling");
        }

        return Result::OK();
    }

    Result alive() noexcept override {
        assert(is_initalized_);

        return state() == State::RUNNING ? Result::OK() : Result::Error("process terminated");
    }

    bool setAffinity(const std::vector<int>& cpus) noexcept override {
        assert(is_initalized_);
        // Apple does not support setting the affinity of a pid
#    ifdef __APPLE__
        assert(false && "This function should not be called on Apple devices");
#    endif

        return affinity::setProcessAffinity(cpus, process_pid_);
    }

    void terminate() {
        if (startup_error_) {
            is_initalized_ = false;
            return;
        }

        if (!is_initalized_) return;

        process_list.remove_if([this](const ProcessInformation& pi) { return pi.identifier == process_pid_; });

        // The engine sees the end of its input, and a write nobody reads anymore fails instead of blocking: otherwise
        // an engine that waits for either would only end once it is killed.
        closePipes();

        const int status = wait_and_kill_group();

        // log the status of the process
        Logger::readFromEngine(signalToString(status), time::datetime_precise(), log_name_, true);
        is_initalized_ = false;
    }

    void setupRead() override {
        sg_out_.setup();
        sg_err_.setup();
    }

    // Read stdout until the line matches searchword or timeout is reached
    // 0 means no timeout clears the lines vector
    Result readOutput(std::vector<Line>& lines, std::string_view searchword,
                      std::chrono::milliseconds threshold) override {
        assert(is_initalized_);
        lines.clear();

        // lines a previous call read after its searchword
        if (sg_out_.takeLines(lines, searchword, &line_callback_)) return Result::OK();

        const int poll_timeout_ms = normalize_poll_timeout_ms(threshold);

        std::array<pollfd, 3> fds;
        size_t fds_count = 0;

        const size_t STDOUT_IDX = fds_count++;
        fds[STDOUT_IDX]         = create_pollfd(in_pipe_.read_end(), POLLIN | POLLERR | POLLHUP);

        const size_t INT_IDX = fds_count++;
        fds[INT_IDX]         = create_pollfd(interrupt_.get_read_fd(), POLLIN);

        std::optional<size_t> STDERR_IDX;
        if (Logger::should_log_) {
            STDERR_IDX       = fds_count++;
            fds[*STDERR_IDX] = create_pollfd(sg_err_.fd(), POLLIN | POLLERR | POLLHUP);
        }

        // Continue reading output lines until the line
        // matches the specified searchword or a timeout occurs
        while (true) {
            // We prefer to use poll instead of select because
            // poll is more efficient and select has a filedescriptor limit of 1024
            // which can be a problem when running with a high concurrency
            int ready     = 0;
            int remaining = poll_timeout_ms;

            // A process started by the engine may keep the pipe open, so the end of the engine is not always seen as
            // its end. Look for it only while there is no output, to not spend any time on it when there is.
            do {
                const int wait = remaining < 0 ? idle_check_ms : (std::min)(remaining, idle_check_ms);

                ready = poll(fds.data(), static_cast<nfds_t>(fds_count), wait);
                if (ready != 0) break;

                if (remaining > 0) remaining -= wait;
                if (!alive()) return engine_ended(lines, "process terminated");
            } while (remaining != 0);

            if (ready == -1) return Result::Error("poll failed");
            if (ready == 0) {
                flush_partials_on_timeout(lines);
                return Result{Status::TIMEOUT, "timeout"};
            }

            // 1. Check Interrupt
            if (fds[INT_IDX].revents & POLLIN) {
                [[maybe_unused]] uint64_t junk;
                [[maybe_unused]] auto r = read(fds[INT_IDX].fd, &junk, sizeof(junk));
                assert(junk > 0);
                return Result::Error("Interrupted by control pipe");
            }

            // 2. Check Stdout
            // POLLHUP may come with data still in the pipe, read() only reports the end once it is empty.
            if (fds[STDOUT_IDX].revents & (POLLIN | POLLHUP | POLLERR)) {
                if (sg_out_.read().code != Status::OK) return engine_ended(lines, "Engine crashed (stdout)");
                if (sg_out_.takeLines(lines, searchword, &line_callback_)) return Result::OK();
            }

            // 3. Check Stderr
            if (STDERR_IDX && (fds[*STDERR_IDX].revents & (POLLIN | POLLHUP | POLLERR))) {
                if (sg_err_.read().code == Status::OK) {
                    (void)sg_err_.takeLines(lines, "");
                } else {
                    // the engine may close its stderr and go on, only the end of stdout is the end of the engine
                    sg_err_.flushPartial(lines);
                    sg_err_             = Stream();
                    fds[*STDERR_IDX].fd = -1;
                }
            }
        }

        return Result::OK();
    }

    Result writeInput(const std::string& input) noexcept override {
        assert(is_initalized_);
        if (!alive()) return Result::Error("process not alive");

        if (write(out_pipe_.write_end(), input.c_str(), input.size()) == -1) {
            return Result::Error(strerror(errno));
        }

        return Result::OK();
    }

   private:
    void closePipes() {
        sg_out_ = Stream();
        sg_err_ = Stream();
        in_pipe_.close_fds();
        out_pipe_.close_fds();
        err_pipe_.close_fds();
    }

    struct SpawnFileActions {
        posix_spawn_file_actions_t actions{};
        SpawnFileActions() {
            const int rc = posix_spawn_file_actions_init(&actions);
            if (rc != 0) throw fastchess_exception::format("posix_spawn_file_actions_init failed: {}", strerror(rc));
        }

        ~SpawnFileActions() { posix_spawn_file_actions_destroy(&actions); }

        SpawnFileActions(const SpawnFileActions&)            = delete;
        SpawnFileActions& operator=(const SpawnFileActions&) = delete;

        void add_dup2(int from_fd, int to_fd) {
            const int rc = posix_spawn_file_actions_adddup2(&actions, from_fd, to_fd);
            if (rc != 0) throw fastchess_exception("posix_spawn_file_actions_adddup2 failed");
        }

        void add_workdir(const std::string& wd) {
            if (wd.empty()) return;

#    ifdef NO_POSIX_SPAWN_FILE_ACTIONS_ADDCHDIR
            // wd already baked into command path
            return;
#    endif

            const int rc = portable_spawn_file_actions_addchdir(&actions, wd.c_str());
            if (rc != 0) {
                // chdir is broken on some macOS setups, ignore in that case
#    if !(defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 101500)
                throw fastchess_exception("posix_spawn_file_actions_addchdir failed");
#    endif
            }
        }
    };

    struct SpawnAttributes {
        posix_spawnattr_t attributes{};
        SpawnAttributes() {
            const int rc = posix_spawnattr_init(&attributes);
            if (rc != 0) throw fastchess_exception::format("posix_spawnattr_init failed: {}", strerror(rc));
        }

        ~SpawnAttributes() { posix_spawnattr_destroy(&attributes); }

        SpawnAttributes(const SpawnAttributes&)            = delete;
        SpawnAttributes& operator=(const SpawnAttributes&) = delete;

        // An ignored signal stays ignored in the new process. We ignore SIGPIPE, but an engine should be ended by it
        // when nobody reads its output anymore.
        void reset_sigpipe() {
            sigset_t signals;
            sigemptyset(&signals);
            sigaddset(&signals, SIGPIPE);

            const int rc = posix_spawnattr_setsigdefault(&attributes, &signals);
            if (rc != 0) throw fastchess_exception::format("resetting SIGPIPE failed: {}", strerror(rc));

            add_flag(POSIX_SPAWN_SETSIGDEF);
        }

        // Ctrl+C in a terminal is sent to its whole foreground process group. In a group of its own, led by itself, the
        // engine doesn't get it, and is stopped by us instead.
        void set_own_process_group() {
            const int rc = posix_spawnattr_setpgroup(&attributes, 0);
            if (rc != 0) throw fastchess_exception::format("posix_spawnattr_setpgroup failed: {}", strerror(rc));

            add_flag(POSIX_SPAWN_SETPGROUP);
        }

       private:
        void add_flag(short flag) {
            short flags = 0;

            int rc = posix_spawnattr_getflags(&attributes, &flags);
            if (rc == 0) rc = posix_spawnattr_setflags(&attributes, static_cast<short>(flags | flag));
            if (rc != 0) throw fastchess_exception::format("posix_spawnattr_setflags failed: {}", strerror(rc));
        }
    };

    template <typename SpawnFunc>
    Result spawn_with(char* const* execv_argv, SpawnFunc spawn_func) {
        try {
            // reset pipes each attempt
            out_pipe_ = {};
            in_pipe_  = {};

            if (Logger::should_log_) {
                err_pipe_ = {};
            } else {
                err_pipe_.close_fds();
            }

            SpawnFileActions fa;

            fa.add_dup2(out_pipe_.read_end(), STDIN_FILENO);
            fa.add_dup2(in_pipe_.write_end(), STDOUT_FILENO);

            if (Logger::should_log_) {
                fa.add_dup2(err_pipe_.write_end(), STDERR_FILENO);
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
    int wait_and_kill_group() {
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

    static int normalize_poll_timeout_ms(std::chrono::milliseconds threshold) {
        // wait indefinitely
        if (threshold.count() <= 0) return -1;
        // poll() takes an int: a longer wait is capped rather than truncated (2^32 ms + 1 would be 1 ms).
        if (threshold.count() > (std::numeric_limits<int>::max)()) return (std::numeric_limits<int>::max)();
        return static_cast<int>(threshold.count());
    }

    // The engine closed one of its pipes: whatever it wrote before that is already in the pipes, read it so that
    // its last lines (e.g. why it failed) are not lost. Nothing is awaited, a process started by the engine may
    // keep a pipe open.
    Result engine_ended(std::vector<Line>& lines, const std::string& reason) {
        sg_out_.readRemaining(lines, &line_callback_);
        sg_err_.readRemaining(lines);
        return Result::Error(reason);
    }

    void flush_partials_on_timeout(std::vector<Line>& lines) {
        sg_out_.flushPartial(lines);
        if (Logger::should_log_) {
            sg_err_.flushPartial(lines);
        }
    }

    [[nodiscard]] pollfd create_pollfd(int fd, short events) const {
        pollfd pfd;
        pfd.fd      = fd;
        pfd.events  = events;
        pfd.revents = 0;
        return pfd;
    }

   private:
    std::string wd_;
    std::string command_;
    std::string args_;
    std::string log_name_;

    Stream sg_out_;
    Stream sg_err_;

    bool is_initalized_ = false;
    bool startup_error_ = false;

    pid_t process_pid_{0};
    Pipe in_pipe_, out_pipe_, err_pipe_;

    InterruptSignaler interrupt_{};
};

}  // namespace engine::process
}  // namespace fastchess

#endif
