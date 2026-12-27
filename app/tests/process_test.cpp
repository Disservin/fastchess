#include <core/globals/globals.hpp>
#ifndef _WIN64
#    include <engine/process/process_posix.hpp>
#endif

#include <doctest/doctest.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifndef _WIN64
#    include <signal.h>
#    include <unistd.h>
#endif

namespace fastchess {

#ifndef _WIN64
namespace {

// The pid of the engine that was started last.
pid_t lastStarted() {
    pid_t pid = -1;
    process_list.lock();
    for (const auto& process : process_list) pid = process.identifier;
    process_list.unlock();
    return pid;
}

}  // namespace
#endif

#ifdef __linux__
namespace {

// The pipes a process holds besides its stdin, stdout and stderr ("pipe:[inode]"), read from /proc/<pid>/fd.
std::set<std::string> pipesOf(const std::string& pid) {
    std::set<std::string> pipes;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/" + pid + "/fd", ec)) {
        const auto fd = entry.path().filename().string();
        if (fd == "0" || fd == "1" || fd == "2") continue;
        std::error_code link_error;
        const auto target = std::filesystem::read_symlink(entry.path(), link_error).string();
        if (!link_error && target.rfind("pipe:", 0) == 0) pipes.insert(target);
    }
    return pipes;
}

}  // namespace
#endif

TEST_SUITE("Engine Process") {
    TEST_CASE("Engines started side by side inherit none of each other's pipes") {
#ifdef __linux__
        // Several threads start processes at once, as the games of a tournament start their engines. Each process
        // must hold only its own stdin, stdout and stderr: a pipe end it inherited from another engine's pipes keeps
        // them open, so that when that engine ends, the read of its output never sees the end.
        constexpr int threads    = 8;
        constexpr int per_thread = 8;
        constexpr int rounds     = 8;

        // Pipes the test process already holds, inherited from whatever started it (a CI runner gives it some), are
        // inherited by every child too: only the pipes made while the test runs count.
        const auto outside = pipesOf("self");

        int stray = 0;
        for (int round = 0; round < rounds && stray == 0; ++round) {
            std::vector<std::unique_ptr<engine::process::Process>> processes(threads * per_thread);
            std::vector<std::thread> workers;
            for (int t = 0; t < threads; ++t) {
                workers.emplace_back([&processes, t] {
                    for (int i = 0; i < per_thread; ++i) {
                        auto process = std::make_unique<engine::process::Process>();
                        // Outlives the look below however slow the machine is; it is killed right after.
                        if (process->init("", "sleep", "60", "sleep").code == engine::process::Status::OK)
                            processes[t * per_thread + i] = std::move(process);
                    }
                });
            }
            for (auto& worker : workers) worker.join();

            std::vector<pid_t> pids;
            process_list.lock();
            for (const auto& process : process_list) pids.push_back(process.identifier);
            process_list.unlock();

            // Every child must still be running, or a pipe it leaked would not be seen.
            REQUIRE(pids.size() == processes.size());
            for (const auto pid : pids) {
                REQUIRE(std::filesystem::exists("/proc/" + std::to_string(pid) + "/fd"));
                for (const auto& pipe : pipesOf(std::to_string(pid)))
                    if (outside.count(pipe) == 0) ++stray;
            }

            // Kill the children so that the Process destructors reap them at once rather than wait for them.
            for (const auto pid : pids) kill(pid, SIGKILL);
        }
        CHECK(stray == 0);
#else
        CHECK(true);
#endif
    }

#ifndef _WIN64
    TEST_CASE("An engine is started in a process group of its own") {
        engine::process::Process process;
        process.setRealtimeLogging(false);
        REQUIRE(process.init("", "cat", "", "cat").code == engine::process::Status::OK);

        const auto pid = lastStarted();
        CHECK(getpgid(pid) == pid);
        CHECK(getpgid(pid) != getpgrp());
    }

    TEST_CASE("The end of an engine is seen while a process it started keeps its output open") {
        engine::process::Process process;
        process.setRealtimeLogging(false);
        REQUIRE(process.init("", "sh", "-c \"echo last; sleep 60 & exit 3\"", "sh").code ==
                engine::process::Status::OK);

        // without a timeout, this would otherwise wait for the sleep
        std::vector<engine::process::Line> lines;
        const auto start = std::chrono::steady_clock::now();
        CHECK(process.readOutput(lines, "bestmove", std::chrono::milliseconds(0)).code == engine::process::Status::ERR);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
        REQUIRE(lines.size() == 1);
        CHECK(lines[0].line == "last");
    }

    TEST_CASE("A long wait without output still ends with a timeout") {
        engine::process::Process process;
        process.setRealtimeLogging(false);
        REQUIRE(process.init("", "cat", "", "cat").code == engine::process::Status::OK);

        std::vector<engine::process::Line> lines;
        const auto start  = std::chrono::steady_clock::now();
        const auto result = process.readOutput(lines, "bestmove", std::chrono::milliseconds(1200));
        const auto waited = std::chrono::steady_clock::now() - start;
        CHECK(result.code == engine::process::Status::TIMEOUT);
        CHECK(waited >= std::chrono::milliseconds(1200));
        CHECK(waited < std::chrono::seconds(10));
    }

    TEST_CASE("The processes an engine started end with it") {
        const auto run = [](const std::string& args, bool quits) {
            engine::process::Process process;
            process.setRealtimeLogging(false);
            REQUIRE(process.init("", "sh", args, "sh").code == engine::process::Status::OK);

            const auto group = lastStarted();
            std::vector<engine::process::Line> lines;
            REQUIRE(process.readOutput(lines, "ready", std::chrono::seconds(10)).code == engine::process::Status::OK);

            if (!quits) stopProcesses();
            process.terminate();

            // they are reaped by init, which may take a moment
            for (int i = 0; i < 500 && kill(-group, 0) == 0; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            CHECK(kill(-group, 0) == -1);
        };

        // the engine exits, the process it started doesn't
        run("-c \"sleep 60 & echo ready; read line\"", true);
        // the engine is behind a script and both are killed
        run("-c \"sleep 60 & echo ready; wait\"", false);
    }

    TEST_CASE("An engine that only quits at the end of its input is not waited for") {
        engine::process::Process process;
        process.setRealtimeLogging(false);
        REQUIRE(process.init("", "cat", "", "cat").code == engine::process::Status::OK);

        const auto start = std::chrono::steady_clock::now();
        process.terminate();
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    }

    TEST_CASE("An engine that is blocked writing its output is not waited for") {
        engine::process::Process process;
        process.setRealtimeLogging(false);
        REQUIRE(process.init("", "yes", "", "yes").code == engine::process::Status::OK);

        // the pipe is full once the first line can be read and some time has passed
        std::vector<engine::process::Line> lines;
        REQUIRE(process.readOutput(lines, "y", std::chrono::seconds(10)).code == engine::process::Status::OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        const auto start = std::chrono::steady_clock::now();
        process.terminate();
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    }
#endif
}

}  // namespace fastchess
