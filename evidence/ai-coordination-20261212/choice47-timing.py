"""Generate the Windows timing harness for either unmodified release library.

At the bea5a25 root pass a new path ending in .cpp. Link this same source
with each ON or OFF rule library, using the matching compile definition.
"""
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
u = Path('tests/oep_tactics_test.cpp').read_text(encoding='utf8')
common = u[:u.index('#ifdef _WIN32')].replace('#include "rules/ai_oep_internal.hpp"', '#include "rules/ai_candidate.hpp"')
common += r'''
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
namespace {
using namespace ew4::rules;
'''
common += u[u.index('void check('):u.index('void set_unit_territory_order')]
common += r'''
using Clock = std::chrono::steady_clock;
void print_result(const char* group, int seq, const std::optional<AiPlan>& result,
                  const OepClusterDiagnostics& d, Clock::duration duration) {
    const auto plan = result.value_or(AiPlan{});
    check(d.ran_oep && result && CandidateDecision::active(0)==CandidateDecision::built,
          "real call or configuration mismatch");
    std::cout << group << '\t' << seq << '\t' << CandidateDecision::built
              << '\t' << d.seed_hash << '\t' << d.surge_seeds << '\t' << d.total_ply1_evals
              << '\t' << d.ply1_replays << '\t' << d.total_ply2_evals << '\t' << d.total_ply3_evals
              << '\t' << d.reused_ply1 << '\t' << d.reused_horizons << '\t' << d.selected_rank
              << '\t' << plan.source << '\t' << plan.intermediate << '\t' << plan.destination
              << '\t' << int(plan.kind) << '\t' << std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count()
              << '\n';
}
'''
src = (here / 'choice47-boards.cpp').read_text(encoding='utf8')
for group in ('standard', 'adjacent', 'boundaries'):
    start = src.index('int ' + group + '() try {')
    unit = src[start:src.index('    return 0;', start)]
    unit = unit.replace('int ' + group + '() try {', 'void ' + group + '() {\n    int sequence = 0;')
    unit = unit[:unit.index('        std::cerr << "CASE')] + '''
        const auto copy = b;
        const auto start = Clock::now();
''' + unit[unit.index('        const auto plan = '):unit.index('        if (!stats.ran_oep')]
    unit += f'''        const auto stop = Clock::now();
        print_result("{group}", ++sequence, plan, stats, stop - start);
        check(copy == b, "mutation");
    }}
}}
'''
    common += unit
common += r'''
} // namespace
int main(int argc, char** argv) try {
    check(argc == 2 && SetThreadAffinityMask(GetCurrentThread(), 1), "use CPU zero");
    const std::string command = argv[1];
    check(command == "timing" || command == "limits", "bad command");
    std::cout << "stage\tseq\tlive\tseed\tsurge\tply1\treplay\tply2\tply3\thit1\thitdeep"
                 "\trank\tfirst\tstep\tdst\tkind\tns\n";
    if (command == "limits") boundaries();
    else {
        standard();
        adjacent();
    }
    PROCESS_MEMORY_COUNTERS mem{};
    check(GetProcessMemoryInfo(GetCurrentProcess(), &mem, sizeof(mem)), "memory sample");
    std::cerr << mem.PeakWorkingSetSize << '\n';
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
'''
with Path(sys.argv[1]).open('x', encoding='utf8', newline='\n') as dest:
    dest.write(common)
