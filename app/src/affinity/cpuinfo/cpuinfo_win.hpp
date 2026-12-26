#pragma once

#include <windows.h>
#include <cassert>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

#include <affinity/cpuinfo/cpu_info.hpp>
#include <core/logger/logger.hpp>

namespace fastchess::affinity::cpu_info {

[[nodiscard]] inline int lsb(uint64_t bits) noexcept {
    assert(bits != 0);
#if defined(__GNUC__)
    return __builtin_ctzll(bits);
#elif defined(_MSC_VER)
    unsigned long idx;
    _BitScanForward64(&idx, bits);
    return static_cast<int>(idx);
#else
#    error "Compiler not supported."
#endif
}

[[nodiscard]] inline int pop(uint64_t& bits) noexcept {
    assert(bits != 0);
    int index = lsb(bits);
    bits &= bits - 1;
    return index;
}

// Reads the records GetLogicalProcessorInformationEx() returns for RelationProcessorCore, one for each core.
[[nodiscard]] inline CpuInfo parseCpuInfo(const char* buffer, DWORD byte_length) {
    /*
     SMT Support = yes
     GroupCount = 1
     Group #0 = 0000000000000000000000000000000000000000000000000000000000000011

     SMT Support = yes
     GroupCount = 1
     Group #0 = 0000000000000000000000000000000000000000000000000000000000001100

     SMT Support = yes
     GroupCount = 1
     Group #1 = 0000000000000000000000000000000000000000000000000000000000000011
     */

    // Multiple sockets are not told apart, their cores are all listed under a single physical cpu.
    constexpr int physical_id = 0;

    CpuInfo cpu_info;
    cpu_info.physical_cpus[physical_id].physical_id = physical_id;

    int idx      = 0;
    DWORD offset = 0;

    while (offset < byte_length) {
        const auto ptr = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer + offset);

        if (ptr->Relationship == RelationProcessorCore) {
            // A core is always in a single group. The group is numbered system wide, affinity.hpp takes the processor
            // ids apart again.
            const auto& group = ptr->Processor.GroupMask[0];
            uint64_t mask     = group.Mask;

            while (mask) {
                const int processor = pop(mask) + group.Group * 64;
                cpu_info.physical_cpus[physical_id].cores[idx].processors.emplace_back(processor);
            }

            idx++;
        }

        offset += ptr->Size;
    }

    return cpu_info;
}

inline CpuInfo getCpuInfo() noexcept(false) {
    LOG_TRACE("Getting CPU info");

    DWORD byte_length = 0;

    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &byte_length);

    auto buffer = std::make_unique<char[]>(byte_length);
    auto ptr    = PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX(buffer.get());

    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, ptr, &byte_length)) {
        std::cerr << "GetLogicalProcessorInformationEx failed." << std::endl;
        return {};
    }

    return parseCpuInfo(buffer.get(), byte_length);
}

}  // namespace fastchess::affinity::cpu_info
