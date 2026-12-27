#include <core/globals/globals.hpp>

#include <cassert>

#ifdef _WIN64
#    include <windows.h>
#else
#    include <signal.h>
#    include <unistd.h>
#    include <cstdlib>
#endif

#include <core/logger/logger.hpp>
#include <core/threading/thread_vector.hpp>

namespace fastchess {

namespace atomic {
std::atomic_bool stop                 = false;
std::atomic_bool abnormal_termination = false;
std::atomic_bool interrupted          = false;
}  // namespace atomic

util::ThreadVector<ProcessInformation> process_list;

void interruptReaders() {
    process_list.lock();

    for (const auto& process : process_list) {
        LOG_TRACE("Interrupting reads from process with pid/handle: {}", process.identifier);
#ifdef _WIN64
        SetEvent(process.stop_event);
#else
        const uint64_t dummy_data = 1;
        [[maybe_unused]] ssize_t bytes_written;
        bytes_written = write(process.fd_write, &dummy_data, sizeof(dummy_data));
        assert(bytes_written == sizeof(dummy_data));
#endif
    }

    process_list.unlock();
}

void stopProcesses() {
    process_list.lock();

    for (const auto& process : process_list) {
        LOG_TRACE("Cleaning up process with pid/handle: {}", process.identifier);

#ifdef _WIN64
        // the handle belongs to the engine's Process, which closes it
        TerminateProcess(process.identifier, 1);
#else
        // an engine leads a process group, which the processes it started belong to
        kill(-process.identifier, SIGINT);
        kill(-process.identifier, SIGKILL);
#endif
    }

    process_list.unlock();
}

void consoleHandlerAction() {
    // Logger::print<Logger::Level::WARN>("Received signal, stopping tournament.");

    atomic::interrupted          = true;
    atomic::stop                 = true;
    atomic::abnormal_termination = true;
}

#ifdef _WIN64
BOOL WINAPI handler(DWORD signal) {
    switch (signal) {
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            consoleHandlerAction();
            // Windows ends the process as soon as this returns, or after a few seconds. The handler has a thread of its
            // own: keep it waiting, so that the main thread can save the results and exit.
            Sleep(INFINITE);
            break;
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
            consoleHandlerAction();
        default:
            break;
    }
    return TRUE;
}

void setCtrlCHandler() {
    if (!SetConsoleCtrlHandler(handler, TRUE)) {
        LOG_FATAL("Could not set control handler.");
    }
}

#else
void handler(int, siginfo_t*, void*) { consoleHandlerAction(); }

void setCtrlCHandler() {
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));

    // Let pipe writes report EPIPE so engine failures can be handled normally.
    sa.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &sa, NULL) == -1) {
        perror("Error ignoring SIGPIPE");
    }

    sa.sa_sigaction = handler;
    sa.sa_flags     = SA_SIGINFO;

    sigfillset(&sa.sa_mask);

    if (sigaction(SIGINT, &sa, NULL) == -1) {
        perror("Error setting up signal handler");
    }

    // Handle SIGTERM like SIGINT, so that job schedulers and container
    // stops wind the tournament down gracefully as well.
    if (sigaction(SIGTERM, &sa, NULL) == -1) {
        perror("Error setting up signal handler");
    }

    // Sent when the terminal is closed. It stays ignored if it already is, as with nohup.
    struct sigaction hup;
    if (sigaction(SIGHUP, NULL, &hup) == -1 || (hup.sa_handler != SIG_IGN && sigaction(SIGHUP, &sa, NULL) == -1)) {
        perror("Error setting up signal handler");
    }
}
#endif

}  // namespace fastchess
