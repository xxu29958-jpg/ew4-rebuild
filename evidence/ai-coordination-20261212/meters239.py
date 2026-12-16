"""Add passive counts to the same playthrough logger as 236.
Run with current source, a verified play.cpp from meters236.py, and an empty destination.
"""
from hashlib import sha256
from pathlib import Path
import sys

root, playback, out = map(Path, sys.argv[1:])
out.mkdir()


def fetch(name, digest):
    text = name.read_text(encoding="utf8")
    if sha256(text.encode()).hexdigest() != digest:
        raise ValueError(name)
    return text


def write(name, value):
    with (out/name).open("x", encoding="utf8", newline="\n") as f:
        f.write(value)


def edit(txt, marker, prefix):
    if txt.count(marker) != 1:
        raise ValueError(marker)
    return txt.replace(marker, prefix + "\n" + marker)


write("play.cpp", fetch(playback, "e0d9f4ce4a91221e438c460174ddcb480a15561ebd92bf31a0c755ef76d43660"))
rules = root/"src/rules"
tick = fetch(rules/"ai_execution.cpp", "0d57b07efd2720de4ab94c36d0c1811f7060f2d5564b406cacd1c2a4bd287998")
front = fetch(rules/"theater_belief.cpp", "3d3fd6288b2d195d041db77450f5f44d80eeaee7ab0da03a9dd270e012affedd")
local = fetch(rules/"theater_belief_propagation.cpp", "e0ada23068ff26dcf17691f692ad170c87143726c67999f9f68e68a4f89733fb")
write("work.hpp",r'''#pragma once
#include <chrono>
#include <iostream>
namespace meters {
using Time = std::chrono::steady_clock;
inline thread_local long long requests{}, geometry{}, places{}, reuse{}, fits{}, longest{}, cold_ns{};
}
''')
tick = edit(tick, "AiTickResult advance_country(", r'''using Previous239 = decltype(CombatCountrySnapshot::sector_posture_prior);
std::map<int, Previous239> entering, projected, completed;
std::map<int, int> starts;
''')
tick = edit(tick,"                if (decision_observer) decision_observer->national_review(trace,position);",r'''                const int cid = cursor.current_country;
                note_operator(cid, "meter_bits", definitions.ai_ablation.operator_trial.effective(cid));
                note_operator(cid, "meter_nodes", trace.nodes_evaluated);
                auto& incoming = entering[cid];
                incoming = position.countries.at(cid).sector_posture_prior;
                if (starts.contains(cid) || (completed.contains(cid) && completed.at(cid) != incoming))
                    throw std::logic_error("unclosed or incorrect handover");
                std::cerr << "B\t" << battle.round << '\t' << cid << '\t' << completed.contains(cid)
                          << '\t' << incoming.size() << '\t' << trace.chosen_candidate_id << '\n';
                projected[cid] = trace.sector_posture_priors;
                starts[cid] = battle.round;''')
tick = edit(tick, "        const auto sight = compute_theater_visibility(position, definitions, seat);",
            "        const auto t239 = meters::Time::now();")
tick = edit(tick,"    const auto exchange_memory = [&]() {",r'''    if (closing) {
        const auto& n = position.countries.at(seat);
        if (!starts.contains(seat) || starts.at(seat) != battle.round || n.sector_posture_prior != entering.at(seat))
            throw std::logic_error("early prior");
        starts.erase(seat);
        int change = 0, introduced = 0, refreshed = 0, removed = 0;
        for (auto& [i, row] : closing->updated_sector_posture_priors)
            change += projected.at(seat).at(i) != row;
        for (auto& [i, row] : closing->updated_contacts) {
            const auto before = n.observed_contacts.find(i);
            if (before == n.observed_contacts.end()) ++introduced;
            else if (before->second != row) ++refreshed;
        }
        for (auto& [i, row] : n.observed_contacts) removed += !closing->updated_contacts.contains(i);
        completed[seat] = closing->updated_sector_posture_priors;
        std::cerr << "C\t" << battle.round << '\t' << seat << '\t' << position.delegated_turn << '\t'
                  << change << '\t' << introduced << '\t' << refreshed << '\t' << removed << '\t'
                  << meters::cold_ns << '\t' << meters::requests << '\t' << meters::geometry << '\t'
                  << meters::places << '\t' << meters::reuse << '\t' << meters::fits << '\t' << meters::longest << '\n';
    }''')
tick = edit(tick, "    }\n    if (closing) {\n        const auto& n = position.countries.at(seat);",
            "        meters::cold_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(meters::Time::now()-t239).count();")
front = edit(front, "    const bool refit = CandidateDecision::active(country)", "    ++meters::requests;\n    long long count239 = 0;")
front = edit(front, "        auto remaining = std::move(out.updated_contacts);",
             "        ++meters::fits;\n        meters::longest = std::max(meters::longest, ++count239);")
local = edit(local, "        if (expanded.empty()) {", "        if (!expanded.empty()) ++meters::reuse;")
local = edit(local, "            if (refit) vc.reach.assign", "            ++meters::geometry;\n            meters::places += expanded.size();")
for name, text in (("tick.cpp", tick), ("front.cpp", front), ("local.cpp", local)):
    write(name, '#include "work.hpp"\n' + text)
