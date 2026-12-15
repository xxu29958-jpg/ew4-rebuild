"""Offline single-factor probes. Build each with the same 96-node observer as the candidate."""
from pathlib import Path
import sys
if not __debug__:
    raise RuntimeError("use assertions")
repo, q = map(Path, sys.argv[1:])
original = (repo / 'src/rules/theater_forward_state.cpp').read_text(encoding='utf-8')
before = """        if (!active)
            apply_support(*dst, pri_ssf.state, dir.budget_floor.money, dir.budget_floor.industry);
    }

    // The order retains its full request for a future allocation. Credit
    // current support only to a force left on the line after all transfers.
    if (active) {
        for (const auto& dir : cand.directives) {
            auto* dst = world.find(dir.sector);
            if (!dst || dst->player_owned) continue;
            const int idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
            auto& line = dst->sim_subfronts[static_cast<std::size_t>(idx)].state;
            if (line.own_strength <= 0) continue;
            const auto support = algorithms::covered_request<2>(
                {dir.budget_floor.money, dir.budget_floor.industry}, dst->local_funds);
            apply_support(*dst, line, support[0], support[1]);
        }
    }"""
cash = """        if (active) {
            const auto support = algorithms::covered_request<2>(
                {dir.budget_floor.money, dir.budget_floor.industry}, dst->local_funds);
            apply_support(*dst, pri_ssf.state, support[0], support[1]);
        } else {
            apply_support(*dst, pri_ssf.state, dir.budget_floor.money, dir.budget_floor.industry);
        }
    }"""
force = """        if (!active)
            apply_support(*dst, pri_ssf.state, dir.budget_floor.money, dir.budget_floor.industry);
    }

    // The order retains its full request for a future allocation. Credit
    // current support only to a force left on the line after all transfers.
    if (active) {
        for (const auto& dir : cand.directives) {
            auto* dst = world.find(dir.sector);
            if (!dst || dst->player_owned) continue;
            const int idx = std::clamp(dst->primary_subfront, 0, std::clamp(dst->subfront_count, 1, 2) - 1);
            auto& line = dst->sim_subfronts[static_cast<std::size_t>(idx)].state;
            if (line.own_strength <= 0) continue;
            apply_support(*dst, line, dir.budget_floor.money, dir.budget_floor.industry);
        }
    }"""
assert original.count(before) == 1
for arm, change in (("cash", cash), ("force", force)):
    path = q / arm / 'build'
    path.mkdir(parents=True, exist_ok=True)
    with (path / (arm + ".cpp")).open('x', encoding='utf-8', newline='\n') as f:
        f.write(original.replace(before, change))
