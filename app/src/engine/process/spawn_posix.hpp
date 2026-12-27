#pragma once

#ifndef _WIN64

#    include <errno.h>
#    include <signal.h>
#    include <spawn.h>
#    include <string.h>

#    include <string>

#    include <types/exception.hpp>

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

namespace fastchess::engine::process {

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

}  // namespace fastchess::engine::process

#endif
