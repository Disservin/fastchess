#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>

#ifdef _WIN64
#    include <windows.h>
#endif

bool contains(std::string_view haystack, std::string_view needle) { return haystack.find(needle) != std::string::npos; }

using namespace std;

int main(int argc, char const* argv[]) {
    std::vector<std::string> moves = {"f2f3", "e7e5", "g2g4", "d8h4"};
    int moveIndex                  = 0;
    bool crash_on_go_nodes         = false;
    bool advertise_button          = false;
    std::vector<std::string> commands;

    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            const std::string_view arg(argv[i]);
            if (arg == "--crash-on-go-nodes") {
                crash_on_go_nodes = true;
            } else if (arg == "--button-option") {
                advertise_button = true;
            } else if (arg == "--sleep") {
                this_thread::sleep_for(chrono::seconds(60));
                return 0;
            }

            std::cout << "argv[" << i << "]: " << argv[i] << std::endl;
        }
    }

    while (true) {
        string cmd;
        getline(cin, cmd);
        commands.push_back(cmd);

        if (cmd == "quit") {
            break;
        } else if (cmd == "dump_commands") {
            for (const auto& command : commands) {
                std::cout << "command: " << command << std::endl;
            }
            std::cout << "commands done" << std::endl;
        } else if (cmd == "isready") {
            cout << "readyok" << endl;
        } else if (cmd == "ucinewgame") {
            cout << "new game" << endl;
        } else if (cmd == "uci") {
            cout << "id name Dummy Engine" << endl;
            cout << "id author Fastchess" << endl;
            cout << "option name Threads type spin default 1 min 1 max 1024" << endl;
            cout << "option name Hash type spin default 1 min 1 max 500000" << endl;
            cout << "option name MultiPV type spin default 1 min 1 max 256" << endl;
            cout << "option name UCI_Chess960 type check default false" << endl;
            if (advertise_button) {
                cout << "option name Clear Hash type button" << endl;
            }
            cout << "line0" << endl;
            cout << "line1" << endl;
            cout << "uciok" << endl;
        } else if (cmd == "info") {
            int ms = 0;
            // clang-format off
            vector<string> infos{
                "info depth 1 seldepth 0 score cp 0 tbhits 0 nodes 20 nps 20000 hashfull 0 time 0 pv c2c4",
                "info depth 2 seldepth 1 score cp 36 tbhits 0 nodes 76 nps 76000 hashfull 0 time 0 pv c2c4 c7c5",
                "info depth 3 seldepth 2 score cp 10 tbhits 0 nodes 179 nps 179000 hashfull 0 time 0 pv c2c4 c7c5 g1f3",
                "info depth 4 seldepth 3 score cp 28 tbhits 0 nodes 363 nps 363000 hashfull 0 time 0 pv c2c4 c7c5 g1f3 g8f6",
                "info depth 5 seldepth 4 score cp 5 tbhits 0 nodes 616 nps 616000 hashfull 0 time 0 pv c2c4 c7c5 g1f3 g8f6 b1c3",
                "info depth 6 seldepth 5 score cp 20 tbhits 0 nodes 1539 nps 769000 hashfull 0 time 1 pv c2c4 g7g6 b1c3 c7c5 g1f3 f8g7",
                "info depth 7 seldepth 6 score cp 22 tbhits 0 nodes 3056 nps 1528000 hashfull 0 time 1 pv c2c4 g7g6 g1f3 f8g7 d2d4 g8f6 b1c3",
                "info depth 8 seldepth 7 score cp 21 tbhits 0 nodes 11016 nps 2203000 hashfull 2 time 4 pv g1f3 g8f6 g2g3 g7g6 f1g2 f8g7 e1g1 e8g8",
                "info depth 9 seldepth 8 score cp 24 tbhits 0 nodes 17258 nps 2465000 hashfull 2 time 6 pv g1f3 g8f6 c2c4 g7g6 b1c3 f8g7 d2d4 e8g8 e2e4",
                "info depth 10 seldepth 9 score cp 35 tbhits 0 nodes 35077 nps 2923000 hashfull 5 time 11 pv e2e4 c7c5 g1f3 g7g6 b1c3 f8g7 d2d4 c5d4 f3d4 g8f6",
                "info depth 11 seldepth 12 score cp 27 tbhits 0 nodes 48611 nps 2859000 hashfull 7 time 16 pv e2e4 c7c5 g1f3 g7g6 b1c3 b8c6 d2d4 c5d4 f3d4 f8g7 d4b5",
                "info depth 12 seldepth 12 score cp 24 tbhits 0 nodes 75709 nps 3028000 hashfull 9 time 24 pv e2e4 c7c5 g1f3 b8c6 b1c3 g8f6 d2d4 c5d4 f3d4 g7g6 c1e3 f8g7",
                "info depth 13 seldepth 13 score cp 30 tbhits 0 nodes 114590 nps 3183000 hashfull 14 time 35 pv e2e4 c7c5 g1f3 b8c6 f1b5 g8f6 e4e5 f6d5 e1g1 d5c7 b5c6 b7c6 c2c4",
                "info depth 14 seldepth 13 score cp 30 tbhits 0 nodes 166040 nps 3193000 hashfull 21 time 51 pv e2e4 c7c5 g1f3 e7e6 b1c3 b8c6 d2d4 c5d4 f3d4 g8f6 d4b5 d7d5 e4d5 e6d5",
                "info depth 15 seldepth 18 score cp 17 tbhits 0 nodes 406337 nps 3224000 hashfull 59 time 125 pv e2e4 e7e6 d2d4 d7d5 b1c3 g8f6 f1d3 c7c5 e4d5 f6d5 c3d5 d8d5 g1f3 c5d4 e1g1",
                "info depth 16 seldepth 14 score cp 17 tbhits 0 nodes 532606 nps 3247000 hashfull 73 time 163 pv e2e4 e7e6 d2d4 d7d5 b1c3 g8f6 f1d3 c7c5 e4d5 f6d5 c3d5 d8d5 g1f3 c5d4",
                "info depth 17 seldepth 21 score cp 16 tbhits 0 nodes 932682 nps 3216000 hashfull 142 time 289 pv e2e4 e7e6 d2d4 d7d5 e4e5 c7c5 c2c3 c5d4 c3d4 b8c6 g1f3 g8e7 f1e2 c8d7 e1g1 e7f5 b1c3",
                "info depth 18 seldepth 16 score cp 16 tbhits 0 nodes 1249667 nps 3220000 hashfull 186 time 387 pv e2e4 e7e6 d2d4 d7d5 e4e5 c7c5 c2c3 c5d4 c3d4 b8c6 g1f3 g8e7 f1e2 c8d7 e1g1 e7f5 b1c3",
                "info depth 19 seldepth 20 score cp 28 tbhits 0 nodes 1731549 nps 3206000 hashfull 265 time 539 pv e2e4 e7e6 d2d4 d7d5 b1d2 f8e7 g1f3 g8f6 e4e5 f6d7 c2c3 c7c5 f1d3 a7a6 e1g1 e8g8 f1e1 c5d4 c3d4",
                "info depth 20 seldepth 22 score cp 28 tbhits 0 nodes 2311898 nps 3202000 hashfull 330 time 721 pv e2e4 e7e6 d2d4 d7d5 b1d2 c7c5 e4d5 d8d5 g1f3 c5d4 f1c4 d5d8 e1g1 g8f6 f1e1 f8e7 c4b5 b8c6 d2b3",
                "info depth 21 seldepth 24 score cp 25 tbhits 0 nodes 7506213 nps 3169000 hashfull 745 time 2367 pv d2d4 g8f6 c2c4 e7e6 g1f3 d7d5 g2g3 f8b4 c1d2 b4e7 f1g2 e8g8 e1g1 c7c6 d1c2 f8e8 b2b3 b7b6 f1c1 c8b7",
                "info depth 22 seldepth 24 score cp 17 tbhits 0 nodes 9051658 nps 3166000 hashfull 799 time 2858 pv d2d4 g8f6 c2c4 e7e6 g1f3 d7d5 g2g3 a7a6 b1d2 f8e7 f1g2 e8g8 e1g1 b7b6 d1c2 c8b7 f1d1 f8e8 f3e5 b8d7",
                "info depth 23 seldepth 24 score cp 20 tbhits 0 nodes 11116018 nps 3164000 hashfull 868 time 3512 pv d2d4 g8f6 c2c4 e7e6 g1f3 d7d5 g2g3 a7a6 b1d2 f8e7 f1g2 e8g8 e1g1 b7b6 d1c2 c8b7 f1d1 d5c4 d2c4 b7e4 c2b3"};
            // clang-format on

            for (const auto& info : infos) {
                cout << info << endl;
                this_thread::sleep_for(chrono::milliseconds(ms++));
            }
#ifdef _WIN64
        } else if (cmd == "start_child") {
            // start another instance that sleeps, it does not inherit our handles
            char exe[MAX_PATH];
            GetModuleFileNameA(nullptr, exe, MAX_PATH);
            std::string cmdline = std::string("\"") + exe + "\" --sleep";

            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};

            if (CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                cout << "child " << pi.dwProcessId << endl;
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            } else {
                cout << "child failed" << endl;
            }
        } else if (cmd == "exit_unread") {
            // exit without reading the input that follows
            Sleep(500);
            return 0;
        } else if (cmd == "exit_still_active") {
            return STILL_ACTIVE;
        } else if (cmd == "error_mode") {
            cout << "error_mode " << GetErrorMode() << endl;
        } else if (cmd == "overlapped_read") {
            // reads the next line as Zig's runtime does: an OVERLAPPED structure with an offset and no event
            cout << "reading" << endl;

            char buffer[64];
            DWORD bytes = 0;
            OVERLAPPED overlapped{};

            if (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buffer, sizeof(buffer), &bytes, &overlapped)) {
                cout << "read " << std::string(buffer, bytes) << flush;
            } else {
                cout << "read failed " << GetLastError() << endl;
                return 1;
            }
#endif
        } else if (cmd == "stderr_within_line") {
            cout << "bestmove " << flush;
            cerr << "error output" << endl;
            cout << "e2e4" << endl;
        } else if (cmd == "flood") {
            // write until nobody can read it anymore
            while (cout << "info string flood" << endl) {
            }
            return 1;
        } else if (cmd == "exit_with_output") {
            // exit right after writing, the last line without a newline
            cerr << "error output before exit" << endl;
            cout << "info string before exit\nlast line without newline" << flush;
            return 1;
        } else if (cmd == "bestmove_and_more") {
            // several lines in a single write, the first one being the bestmove
            cout << "bestmove e2e4\ninfo string after bestmove\nreadyok\n" << flush;
        } else if (cmd == "multipv_info") {
            for (int i = 1; i <= 10; i++) {
                cout << "info depth 5 multipv " << i << " score cp " << 100 - i << " nodes 10 time 1 pv e2e4" << endl;
            }
            cout << "multipv done" << endl;
        } else if (cmd == "sleep") {
            this_thread::sleep_for(chrono::milliseconds(1000));

            cout << "done" << endl;
        } else if (contains(cmd, "position")) {
            for (int i = moves.size() - 1; i >= 0; i--) {
                if (contains(cmd, moves[i])) {
                    moveIndex = i + 1;
                    break;
                }
            }
        } else if (contains(cmd, "go")) {
            if (crash_on_go_nodes && contains(cmd, " nodes ")) {
                int ms = 0;
                // Keep the engine alive briefly so callers can observe an in-flight search
                // before it terminates with the platform's segmentation-fault signal.
                // clang-format off
                vector<string> infos{
                    "info depth 1 seldepth 0 score cp 0 tbhits 0 nodes 20 nps 20000 hashfull 0 time 0 pv c2c4",
                    "info depth 2 seldepth 1 score cp 36 tbhits 0 nodes 76 nps 76000 hashfull 0 time 0 pv c2c4 c7c5",
                    "info depth 3 seldepth 2 score cp 10 tbhits 0 nodes 179 nps 179000 hashfull 0 time 0 pv c2c4 c7c5 g1f3",
                    "info depth 4 seldepth 3 score cp 28 tbhits 0 nodes 363 nps 363000 hashfull 0 time 0 pv c2c4 c7c5 g1f3 g8f6",
                    "info depth 5 seldepth 4 score cp 5 tbhits 0 nodes 616 nps 616000 hashfull 0 time 0 pv c2c4 c7c5 g1f3 g8f6 b1c3",
                    "info depth 6 seldepth 5 score cp 20 tbhits 0 nodes 1539 nps 769000 hashfull 0 time 1 pv c2c4 g7g6 b1c3 c7c5 g1f3 f8g7",
                    "info depth 7 seldepth 6 score cp 22 tbhits 0 nodes 3056 nps 1528000 hashfull 0 time 1 pv c2c4 g7g6 g1f3 f8g7 d2d4 g8f6 b1c3",
                    "info depth 8 seldepth 7 score cp 21 tbhits 0 nodes 11016 nps 2203000 hashfull 2 time 4 pv g1f3 g8f6 g2g3 g7g6 f1g2 f8g7 e1g1 e8g8",
                    "info depth 9 seldepth 8 score cp 24 tbhits 0 nodes 17258 nps 2465000 hashfull 2 time 6 pv g1f3 g8f6 c2c4 g7g6 b1c3 f8g7 d2d4 e8g8 e2e4",
                    "info depth 10 seldepth 9 score cp 35 tbhits 0 nodes 35077 nps 2923000 hashfull 5 time 11 pv e2e4 c7c5 g1f3 g7g6 b1c3 f8g7 d2d4 c5d4 f3d4 g8f6",
                    "info depth 11 seldepth 12 score cp 27 tbhits 0 nodes 48611 nps 2859000 hashfull 7 time 16 pv e2e4 c7c5 g1f3 g7g6 b1c3 b8c6 d2d4 c5d4 f3d4 f8g7 d4b5",
                    "info depth 12 seldepth 12 score cp 24 tbhits 0 nodes 75709 nps 3028000 hashfull 9 time 24 pv e2e4 c7c5 g1f3 b8c6 b1c3 g8f6 d2d4 c5d4 f3d4 g7g6 c1e3 f8g7",
                    "info depth 13 seldepth 13 score cp 30 tbhits 0 nodes 114590 nps 3183000 hashfull 14 time 35 pv e2e4 c7c5 g1f3 b8c6 f1b5 g8f6 e4e5 f6d5 e1g1 d5c7 b5c6 b7c6 c2c4",
                    "info depth 14 seldepth 13 score cp 30 tbhits 0 nodes 166040 nps 3193000 hashfull 21 time 51 pv e2e4 c7c5 g1f3 e7e6 b1c3 b8c6 d2d4 c5d4 f3d4 g8f6 d4b5 d7d5 e4d5 e6d5",
                    "info depth 15 seldepth 18 score cp 17 tbhits 0 nodes 406337 nps 3224000 hashfull 59 time 125 pv e2e4 e7e6 d2d4 d7d5 b1c3 g8f6 f1d3 c7c5 e4d5 f6d5 c3d5 d8d5 g1f3 c5d4 e1g1",
                };
                // clang-format on

                for (const auto& info : infos) {
                    cout << info << endl;
                    this_thread::sleep_for(chrono::milliseconds(ms++));
                }
                this_thread::sleep_for(chrono::milliseconds(500));
                raise(SIGSEGV);
                return 1;
            }

            std::cout << "bestmove " << moves[moveIndex] << std::endl;
        } else if (contains(cmd, "setoption")) {
            // Simulate setting an option
            std::cout << "option set: " << cmd << std::endl;
        }
    }

    return 0;
}
