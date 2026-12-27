#pragma once

// The Process of the platform, see IProcess for its interface.
#ifdef _WIN64
#    include <engine/process/process_win.hpp>
#else
#    include <engine/process/process_posix.hpp>
#endif
