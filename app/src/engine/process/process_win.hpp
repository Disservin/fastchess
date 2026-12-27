#pragma once

#ifdef _WIN64

#    include <engine/process/iprocess.hpp>

#    include <algorithm>
#    include <array>
#    include <cassert>
#    include <chrono>
#    include <mutex>
#    include <string>
#    include <thread>
#    include <vector>

#    include <windows.h>

#    include <affinity/affinity.hpp>
#    include <core/globals/globals.hpp>
#    include <core/logger/logger.hpp>
#    include <engine/process/anon_pipe.hpp>
#    include <engine/process/job_win.hpp>
#    include <engine/process/line_reader.hpp>
#    include <engine/process/stream_win.hpp>

namespace fastchess::engine::process {

class Process : public IProcess {
    HANDLE hChildStdoutWrite = NULL;
    HANDLE hChildStdinRead   = NULL;
    HANDLE hChildStderrWrite = NULL;
    HANDLE hChildStdinWrite  = NULL;
    // signaled by interruptReaders()
    HANDLE stop_event_ = NULL;

    Stream stdout_;
    // only open when logging
    Stream stderr_;

   public:
    ~Process() override {
        LOG_TRACE_THREAD("Process destructor called for {} with pid {}", log_name_, pi_.dwProcessId);
        terminate();
    }

    Result init(const std::string& dir, const std::string& path, const std::string& args,
                const std::string& log_name) override {
        wd_       = dir;
        command_  = getPath(dir, path);
        args_     = args;
        log_name_ = log_name;

        pi_ = PROCESS_INFORMATION{};

        if (const auto result = createPipes(); !result) {
            closeHandles();
            return result;
        }

        try {
            STARTUPINFOEXA si_ex = {};
            STARTUPINFOA& si     = si_ex.StartupInfo;
            si.cb                = sizeof(STARTUPINFOEXA);
            si.hStdOutput        = hChildStdoutWrite;
            si.hStdInput         = hChildStdinRead;
            si.hStdError         = hChildStderrWrite;
            si.dwFlags |= STARTF_USESTDHANDLES;

            const bool started = createProcess(si_ex);

            // Only the engine holds its ends of the pipes from now on: once it has ended, reading its output reports
            // the end, and writing to it fails instead of waiting for someone to read.
            closeHandle(hChildStdoutWrite);
            closeHandle(hChildStderrWrite);
            closeHandle(hChildStdinRead);

            if (started) {
                process_list.push(ProcessInformation{pi_.hProcess, stop_event_});
                return Result::OK();
            }
        } catch (const std::exception& e) {
            return Result::Error(e.what());
        }

        return Result::Error("process creation failed");
    }

    void closeHandles() {
        stdout_.close();
        stderr_.close();
        closeHandle(hChildStdoutWrite);
        closeHandle(hChildStderrWrite);
        closeHandle(hChildStdinRead);
        closeHandle(hChildStdinWrite);
        closeHandle(stop_event_);
    }

    [[nodiscard]] Result alive() noexcept override {
        assert(is_initialized_);

        // not GetExitCodeProcess(): an engine may exit with STILL_ACTIVE (259)
        return WaitForSingleObject(pi_.hProcess, 0) == WAIT_TIMEOUT ? Result::OK()
                                                                    : Result::Error("process terminated");
    }

    bool setAffinity(const std::vector<int>& cpus) noexcept override {
        assert(is_initialized_);
        return affinity::setProcessAffinity(cpus, pi_.hProcess);
    }

    void terminate() {
        // before the handles are closed, interruptReaders() uses them
        if (is_initialized_) {
            process_list.remove_if([this](const auto& pi) { return pi.identifier == pi_.hProcess; });
        }

        closeHandles();

        if (!is_initialized_) {
            return;
        }

        // give the process time to die gracefully
        constexpr auto kill_timeout_ms = std::chrono::duration_cast<std::chrono::milliseconds>(kill_timeout).count();

        if (WaitForSingleObject(pi_.hProcess, static_cast<DWORD>(kill_timeout_ms)) == WAIT_TIMEOUT) {
            LOG_TRACE_THREAD("Force terminating process with pid: {}", pi_.hProcess);
            kill();
        } else {
            DWORD exitCode = 0;
            GetExitCodeProcess(pi_.hProcess, &exitCode);
            LOG_TRACE_THREAD("Process with pid: {} terminated with status: {}", pi_.hProcess, exitCode);
        }

        // ends the processes the engine started and left running
        job_.close();

        if (pi_.hProcess) CloseHandle(pi_.hProcess);
        pi_ = PROCESS_INFORMATION{};

        is_initialized_ = false;
    }

    void setupRead() override {
        stdout_.lines().dropPartial();
        stderr_.lines().dropPartial();
    }

    // Read stdout until the line matches last_word or timeout is reached
    // 0 means no timeout
    Result readOutput(std::vector<Line>& lines, std::string_view last_word,
                      std::chrono::milliseconds threshold) override {
        assert(is_initialized_);

        lines.clear();

        // lines a previous call read after its searchword
        if (stdout_.lines().takeLines(lines, last_word, line_callback_)) return Result::OK();

        const auto startTime = std::chrono::steady_clock::now();
        // WaitForMultipleObjects takes a DWORD, INFINITE being its largest value: a longer wait is capped rather
        // than truncated (2^32 ms + 1 would be 1 ms).
        constexpr auto max_wait = static_cast<std::chrono::milliseconds::rep>(INFINITE - 1);
        const auto timeout =
            threshold.count() == 0 ? INFINITE : static_cast<DWORD>((std::min)(threshold.count(), max_wait));

        const HANDLE wait_handles[] = {stdout_.event(), pi_.hProcess, stop_event_, stderr_.event()};

        while (true) {
            auto currentTime = std::chrono::steady_clock::now();
            auto elapsedMs   = std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - startTime).count();

            if (elapsedMs >= timeout) {
                return Result{Status::TIMEOUT, "timeout"};
            }

            if (atomic::stop) {
                return Result::Error("stop requested");
            }

            auto status = stdout_.read();

            if (status == Stream::Status::END) return outputEnded(lines);
            if (status == Stream::Status::ERR) return Result::Error("failed to read from pipe");
            if (status == Stream::Status::DATA && stdout_.lines().takeLines(lines, last_word, line_callback_)) {
                return Result::OK();
            }

            if (status == Stream::Status::PENDING && stderr_.isOpen()) {
                status = stderr_.read();

                if (status == Stream::Status::DATA) {
                    stderr_.lines().takeLines(lines);
                } else if (status != Stream::Status::PENDING) {
                    // the engine may close its stderr and go on
                    stderr_.close();
                    status = Stream::Status::PENDING;
                }
            }

            // there may be more
            if (status == Stream::Status::DATA) continue;

            switch (WaitForMultipleObjects(stderr_.isOpen() ? 4 : 3, wait_handles, FALSE, timeout)) {
                case WAIT_OBJECT_0:      // there is output
                case WAIT_OBJECT_0 + 3:  // there is output on stderr
                case WAIT_OBJECT_0 + 2:  // interrupted, atomic::stop tells whether to stop
                    break;
                case WAIT_OBJECT_0 + 1:
                    // a process started by the engine may keep the pipe open, so this is not always seen as its end
                    return processTerminated(lines);
                case WAIT_TIMEOUT:
                    return Result{Status::TIMEOUT, "timeout"};
                default:
                    LOG_FATAL_THREAD("Wait failed (error {})", GetLastError());
                    return Result::Error("wait failed");
            }
        }
    }

    Result writeInput(const std::string& input) noexcept override {
        assert(is_initialized_);

        if (!alive()) {
            return Result::Error("process not alive");
        }

        DWORD bytes_written;
        auto res = WriteFile(hChildStdinWrite, input.c_str(), input.length(), &bytes_written, nullptr);

        return res ? Result::OK() : Result::Error("failed to write to stdin");
    }

   private:
    // On failure, what was created so far is left to closeHandles().
    [[nodiscard]] Result createPipes() {
        stop_event_ = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (!stop_event_) return Result::Error("failed to create stop event");

        SECURITY_ATTRIBUTES inheritable;
        inheritable.nLength              = sizeof(SECURITY_ATTRIBUTES);
        inheritable.bInheritHandle       = TRUE;
        inheritable.lpSecurityDescriptor = NULL;

        if (auto res = createOutputPipe(stdout_, hChildStdoutWrite, Standard::OUTPUT, inheritable); !res) return res;

        // stderr is only read when logging, it must not end up between the lines of stdout
        if (Logger::should_log_) {
            if (auto res = createOutputPipe(stderr_, hChildStderrWrite, Standard::ERR, inheritable); !res) return res;
        } else {
            const HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (nul == INVALID_HANDLE_VALUE) return Result::Error("failed to open NUL");

            hChildStderrWrite = nul;
        }

        // Synchronous on both ends: writeInput() writes without an OVERLAPPED structure, which an overlapped handle
        // does not allow.
        if (!CreatePipe(&hChildStdinRead, &hChildStdinWrite, &inheritable, 0)) {
            return Result::Error("failed to create stdin pipe");
        }

        if (!SetHandleInformation(hChildStdinWrite, HANDLE_FLAG_INHERIT, 0)) {
            return Result::Error("failed to set stdin handle information");
        }

        return Result::OK();
    }

    // A pipe the engine writes to and stream reads from.
    [[nodiscard]] Result createOutputPipe(Stream& stream, HANDLE& write_end, Standard type,
                                          SECURITY_ATTRIBUTES& inheritable) const {
        const auto name = type == Standard::ERR ? "stderr" : "stdout";

        HANDLE read_end = NULL;
        if (!CreateOverlappedReadPipe(&read_end, &write_end, &inheritable)) {
            return Result::Error(fmt::format("failed to create {} pipe", name));
        }

        if (!stream.open(read_end, LineReader(type, log_name_, realtime_logging_, thread_id_))) {
            return Result::Error("failed to create event for overlapped I/O");
        }

        if (!SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0)) {
            return Result::Error(fmt::format("failed to set {} handle information", name));
        }

        return Result::OK();
    }

    static void closeHandle(HANDLE& handle) {
        if (handle) CloseHandle(handle);
        handle = NULL;
    }

    // The engine closed its output, usually because it has ended.
    Result outputEnded(std::vector<Line>& lines) {
        // The handles of a process are closed shortly before it counts as ended, wait for alive() to agree. An engine
        // that closed its output but still runs is of no use either.
        WaitForSingleObject(pi_.hProcess, 1000);

        return processTerminated(lines);
    }

    // The engine has exited, a last line without a newline is still part of its output.
    Result processTerminated(std::vector<Line>& lines) {
        // what it wrote before is already in the pipe, nothing is awaited
        do {
            (void)stdout_.lines().takeLines(lines, "", line_callback_);
        } while (stdout_.read() == Stream::Status::DATA);

        if (stdout_.lines().takePartial(lines) && line_callback_) line_callback_(lines.back().line);

        if (stderr_.isOpen()) {
            do {
                stderr_.lines().takeLines(lines);
            } while (stderr_.read() == Stream::Status::DATA);

            stderr_.lines().takePartial(lines);
        }

        return Result::Error("process terminated");
    }

    [[nodiscard]] bool createProcess(STARTUPINFOEXA& si) {
        // Without a list the engine inherits every inheritable handle, those of engines which other threads start at
        // the same time included: their pipes would then stay open after they have ended.
        std::array<HANDLE, 3> inherited = {si.StartupInfo.hStdInput, si.StartupInfo.hStdOutput,
                                           si.StartupInfo.hStdError};

        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> attributes(size);

        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size)) return false;

        const bool success = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                       inherited.data(), sizeof(inherited), nullptr, nullptr) &&
                             launch(si);

        DeleteProcThreadAttributeList(si.lpAttributeList);

        return success;
    }

    [[nodiscard]] bool launch(STARTUPINFOEXA& si) {
        // Unquoted, Windows splits the path at its spaces: "C:\My Engines\engine.exe" may start C:\My.exe, and the
        // engine gets "C:\My" as argv[0]. A path cannot contain '"', so one that starts with it is already quoted.
        const bool quoted = !command_.empty() && command_.front() == '"';
        const auto cmd    = fmt::format("{} {}", quoted ? command_ : fmt::format("\"{}\"", command_), args_);

        // suspended until it is in its job, so that nothing it starts escapes the job
        constexpr DWORD flags = CREATE_NEW_PROCESS_GROUP | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT;

        // The engine inherits the error mode: with these flags, an engine that is missing a DLL or crashes exits at
        // once, instead of waiting for someone to close a system error dialog. The error mode of fastchess itself is
        // restored right after; the lock keeps engines started at the same time from restoring it too early.
        static std::mutex error_mode_mutex;
        std::lock_guard<std::mutex> lock(error_mode_mutex);

        const UINT error_mode = GetErrorMode();
        SetErrorMode(error_mode | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

        const auto success = CreateProcessA(      //
            nullptr,                              //
            const_cast<char*>(cmd.c_str()),       //
            nullptr,                              //
            nullptr,                              //
            TRUE,                                 //
            flags,                                //
            nullptr,                              //
            wd_.empty() ? nullptr : wd_.c_str(),  //
            &si.StartupInfo,                      //
            &pi_                                  //
        );

        SetErrorMode(error_mode);

        is_initialized_ = true;

        if (!success) return false;

        assignJob();

        const bool resumed = ResumeThread(pi_.hThread) != static_cast<DWORD>(-1);

        // only needed to resume the process
        CloseHandle(pi_.hThread);
        pi_.hThread = NULL;

        if (!resumed) {
            // a process that never runs would only show up as a timeout later
            kill();
            job_.close();

            CloseHandle(pi_.hProcess);
            pi_.hProcess = NULL;

            return false;
        }

        return true;
    }

    void assignJob() {
        const DWORD error = job_.assign(pi_.hProcess);
        if (error == ERROR_SUCCESS) return;

        // the engine still runs, only what it starts may outlive it
        LOG_WARN_THREAD("Failed to put engine {} in a job object (error {}), processes it starts may keep running",
                        log_name_, error);
    }

    // Kills the engine, and the processes it started if it is in a job.
    void kill() {
        if (!job_.terminate()) TerminateProcess(pi_.hProcess, 1);
        WaitForSingleObject(pi_.hProcess, 1000);
    }

    // The working directory
    std::string wd_;
    // The command to execute
    std::string command_;
    // The arguments for the engine
    std::string args_;
    // The name in the log file
    std::string log_name_;

    // True if the process has been initialized
    bool is_initialized_ = false;

    PROCESS_INFORMATION pi_{};
    Job job_;

    // Lines are logged with the thread that created the process
    const std::thread::id thread_id_ = std::this_thread::get_id();
};

}  // namespace fastchess::engine::process

#endif
