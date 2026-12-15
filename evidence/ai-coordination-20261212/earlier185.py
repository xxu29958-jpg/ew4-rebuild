"""Rebuild just the four files of the pre-admission comparison, in an empty research directory.
Use the exact same commit as the report. The overrides never enter the game build.
"""
from pathlib import Path
import sys
repo,out=map(Path,sys.argv[1:])
changes = {
    "src/rules/theater_forward_model.hpp": [
        ("const EnemySelections *inherited = nullptr, ResponseFailures *failures = nullptr,\n                                          int *avoided = nullptr);",
         "const EnemySelections *inherited = nullptr, ResponseFailures *failures = nullptr);"),
    ],
    "src/rules/theater_forward_model.cpp": [
        ("const EnemySelections* inherited, ResponseFailures* failures, int* avoided) {\n    if (avoided) *avoided = 0;",
         "const EnemySelections* inherited, ResponseFailures* failures) {"),
        ("    const bool share = active && post_action.sampled && calibrated && failures &&\n                       &failures->routes == &reach_cache && failures->country == country;\n    const auto failed_routes = [&](std::size_t source, int target, EnemySelections::Scan& scan, bool record_miss) {\n        if (!share) return false;\n        const auto& sector = post_action.sectors[source];\n        const std::array group{sector.sector, target, config.reserve_reach_turns};\n        const auto describe = [&](auto& out) {\n            DescribeRoutes trace{out};\n            pick_reachable_enemy(board, trace, sector, target, calibrated, config.reserve_reach_turns, nullptr, &scan);\n        };\n        if (!record_miss) return failures->paid.excludes(group, describe);\n        failures->paid.record_empty(group, describe);\n        return false;\n    };\n    const auto mark_empty = [&](unsigned need, std::size_t source, int target, const auto&... filters) {\n        absent.record_empty(source, target, filters...);\n        EnemySelections::Scan scan(need);\n        failed_routes(source, target, scan, true);\n    };\n    const auto excludes = [&](std::size_t source, int target, unsigned need) {\n        return absent.excludes(source, target, need) || (active && inherited && inherited->excludes(source, target, need));\n    };\n    // Recover the exact local predicate evidence a paid miss would have\n    // left. Otherwise a later reaction can claim the same saving twice.\n    const auto proven = [&](std::size_t source, int target, unsigned need) {\n        if (excludes(source, target, need)) return true;\n        EnemySelections::Scan scan(need);\n        if (!failed_routes(source, target, scan, false)) return false;\n        absent.record_empty(source, target, scan);\n        return true;\n    };\n    // A single reaction can try several sources. Count one avoided probe\n    // only when the whole charged request was answered by prior evidence.\n    const auto skip = [&](const auto& exhausted) {\n        if (exhausted(excludes)) return true;\n        if (!share || !exhausted(proven)) return false;\n        if (avoided) ++*avoided;\n        return true;\n    };\n    const auto skip_single = [&](std::size_t source, int target) {\n        return skip([&](const auto& empty) { return empty(source, target, 0u); });\n    };\n",
         "    const bool share = active && post_action.sampled && calibrated && failures &&\n                       &failures->routes == &reach_cache && failures->country == country;\n    const auto failed_routes = [&](std::size_t source, int target, unsigned need, bool record_miss) {\n        if (!share) return false;\n        const auto& sector = post_action.sectors[source];\n        const std::array group{sector.sector, target, config.reserve_reach_turns};\n        const auto describe = [&](auto& out) {\n            DescribeRoutes trace{out};\n            EnemySelections::Scan scan(need);\n            pick_reachable_enemy(board, trace, sector, target, calibrated, config.reserve_reach_turns, nullptr, &scan);\n        };\n        if (!record_miss) return failures->paid.excludes(group, describe);\n        failures->paid.record_empty(group, describe);\n        return false;\n    };\n    const auto mark_empty = [&](unsigned need, std::size_t source, int target, const auto&... filters) {\n        absent.record_empty(source, target, filters...);\n        failed_routes(source, target, need, true);\n    };\n    auto excludes = [&](std::size_t source, int target, unsigned need = 0u) {\n        return absent.excludes(source, target, need) || (active && inherited && inherited->excludes(source, target, need)) ||\n               failed_routes(source, target, need, false);\n    };\n"),
        ("        // Stop at the first unknown source, in the same order as selection.\n        // A witness there can prevent later sources from ever being queried.\n        const auto sources_exhausted = [&](const auto& empty) {\n            for (std::size_t j = 0; j < post_action.sectors.size(); ++j)\n                if (can_supply(post_action.sectors[j]) && !empty(j, s.target_tile, donor_filters)) return false;\n            return empty(si, s.target_tile, local_filters);\n        };\n        if (s.enemy_strength > 0 && s.mission == FrontMission::advance && threatened_objective && !skip(sources_exhausted)) {",
         "        const auto sources_exhausted = [&] {\n            if (!excludes(si, s.target_tile, local_filters)) return false;\n            for (std::size_t j = 0; j < post_action.sectors.size(); ++j)\n                if (can_supply(post_action.sectors[j]) && !excludes(j, s.target_tile, donor_filters)) return false;\n            return true;\n        };\n        if (s.enemy_strength > 0 && s.mission == FrontMission::advance && threatened_objective && !sources_exhausted()) {"),
        ("skip_single(si, home)",
         "excludes(si, home)"),
        ("skip_single(si, link_tile)",
         "excludes(si, link_tile)"),
        ("skip_single(si, dst_tile)",
         "excludes(si, dst_tile)"),
    ],
    "src/rules/theater_ismcts.cpp": [
        ("        EnemySelections misses{false};\n        int avoided = 0;\n        int avoided_probes() const { return avoided; }",
         "        EnemySelections misses{false};"),
        ("cursor, cut, &misses, nullptr, &m.failures, &avoided);",
         "cursor, cut, &misses, nullptr, &m.failures);"),
    ],
    "src/search/panel_search.hpp": [
        ("// Admission compares the original workload. The actual cursor only pays\n// for fresh work. A path may certify complete, deterministic requests\n// answered by another path. Partial subqueries do not count.\ntemplate<class Path>\nint avoided_probes(const Path& path) {\n    if constexpr (requires { path.avoided_probes(); }) return std::max(0, path.avoided_probes());\n    return 0;\n}\n\n// A draw is shared across the pool.",
         "// A draw is shared across the pool."),
        ("    int stage2_draws = 0;\n    int ordinary_avoided = 0, probe_avoided = 0;\n    const auto admission_left = [&] {\n        return budget - trace.nodes_evaluated - ordinary_avoided - probe_avoided;\n    };",
         "    int stage2_draws = 0;"),
        ("                auto& avoided = i == config.probe_index ? probe_avoided : ordinary_avoided;\n                avoided += std::min(limit - avoided, avoided_probes(ce.path));\n                rep_cnt = static_cast<int>(rxs.size());",
         "                rep_cnt = static_cast<int>(rxs.size());"),
        ("if (admission_left() >= distinct * 10 + 40)",
         "if ((budget - trace.nodes_evaluated) >= distinct * 10 + 40)"),
        ("        // Route reuse can buy more common draws below. Letting it change\n        // admission too can instead take draws away from the original pool.\n        const int remaining = admission_left();",
         "        const int remaining = budget - trace.nodes_evaluated;"),
        ("const int extra = candidates[config.probe_index].nodes_evaluated - 1 + probe_avoided;",
         "const int extra = candidates[config.probe_index].nodes_evaluated - 1;"),
    ],
}
for name in (*changes,'src/search/adversary.hpp','src/search/bounded_search.hpp',
             'src/rules/theater_joint_tree.cpp','src/rules/theater_joint_surge.cpp'):
    data=(repo/name).read_text(encoding='utf8')
    for src,dst in changes.get(name,[]):
        if data.count(src)!=1:raise ValueError(name+" changed")
        data=data.replace(src,dst)
    path=out/name
    path.parent.mkdir(parents=True,exist_ok=True)
    with path.open("x",encoding="utf8",newline="\n")as f:f.write(data)
