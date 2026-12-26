#ifdef _WIN64

#    include <affinity/cpuinfo/cpuinfo_win.hpp>

#    include <vector>

#    include <doctest/doctest.hpp>

using namespace fastchess;

namespace {

SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX core(WORD group, KAFFINITY mask) {
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX info{};
    info.Relationship                 = RelationProcessorCore;
    info.Size                         = sizeof(info);
    info.Processor.GroupCount         = 1;
    info.Processor.GroupMask[0].Group = group;
    info.Processor.GroupMask[0].Mask  = mask;
    return info;
}

}  // namespace

TEST_SUITE("CPU Info Windows") {
    TEST_CASE("Processors are listed by core and numbered by their group") {
        // a core with and one without SMT in the first group, another one with SMT in the second group
        const std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX> records = {core(0, 0b011), core(0, 0b100),
                                                                              core(1, 0b011)};

        const auto info = affinity::cpu_info::parseCpuInfo(reinterpret_cast<const char*>(records.data()),
                                                           static_cast<DWORD>(records.size() * sizeof(records[0])));

        std::vector<std::vector<int>> cores;
        for (const auto& [_, core] : info.physical_cpus.at(0).cores) {
            cores.emplace_back();
            for (const auto& processor : core.processors) cores.back().push_back(processor.processor_id);
        }

        CHECK(cores == std::vector<std::vector<int>>{{0, 1}, {2}, {64, 65}});
    }
}

#endif
