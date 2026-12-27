#pragma once

#include <atomic>

#ifdef _WIN64
#    include <windows.h>
#endif

#include <core/threading/thread_vector.hpp>

namespace fastchess {

namespace atomic {
extern std::atomic_bool stop;
extern std::atomic_bool abnormal_termination;
// set when the user stopped the tournament (SIGINT/SIGTERM/console close)
extern std::atomic_bool interrupted;
}  // namespace atomic

/**
 * Information about the started processes (engines).
 */
struct ProcessInformation {
#ifdef _WIN64
    HANDLE identifier;
    // wakes a thread that waits for output of the engine
    HANDLE stop_event;
#else
    int identifier;
    int fd_write;
#endif
};

// The engines which are running.
extern util::ThreadVector<ProcessInformation> process_list;

/**
 * When we receive a SIGINT (Ctrl+C) we want to stop all processes gracefully,
 * we also want to do this as quick as possible and without having to wait for
 * any timeout limits.
 * A thread that waits for output of an engine therefore also waits for a signal of ours: a pipe or an eventfd on
 * POSIX, an event on Windows. It must not be the engine's own output pipe: writing to it blocks when it is full.
 * Approaches are described here:
 * https://stackoverflow.com/questions/43555398/correctly-processing-ctrl-c-when-using-poll A fancier approach is
 * described here, though lacks a windows counter part: https://mazzo.li/posts/stopping-linux-threads.html
 * At the end of the day, we want to make really sure we don't leave any processes hanging around (zombies).
 */

// Wake all threads which wait for output of an engine, such that blocking read calls return.
// This is used to stop the engines gracefully, afterwards we can check the stop flag.
void interruptReaders();

// Forcefully stop all processes, which we spawned for the engines.
void stopProcesses();

// Set the signal handler for SIGINT (Ctrl+C) to trigger the stop flag.
void setCtrlCHandler();
}  // namespace fastchess
