"""Generate a research-only seat-specific model substitution.

One new process per arm. No runtime change in the normal build.
Invoke with the verified 239 monitor folder and a private 141 export.
Do not include either compiled substitution or private weights in a kit.
"""
from hashlib import sha256
from pathlib import Path
import sys

source, monitor, refit, out = map(Path, sys.argv[1:])


def check(name, expected):
    data = name.read_bytes().replace(b"\r\n", b"\n")
    if sha256(data).hexdigest() != expected:
        raise ValueError(name)
    return data.decode("utf8")


def edit(s, before, after):
    if s.count(before) != 1:
        raise ValueError(before)
    return s.replace(before, after)


def save(name, txt):
    with (out/name).open("x", encoding="utf8", newline="\n") as f:
        f.write(txt)


src = source/"src/rules"
old = check(src/"calibrated_combat_model.cpp", "c50ab950979507044d44dd90b4de38badc8ddfd23ddc86c8a336d0d892f0dd12")
check(src/"calibrated_combat_weights.inl", "3addc430e3217b5f875cc95c56a1988b7664a71e422981fcbfac1bcdc2ef35bb")
new = check(refit, "0ae1b9a587fa0eef51af6132401d0b40b8fd59748ebd50cf308b8bdf9f1d0e59")
play = check(monitor/"play.cpp", "e0d9f4ce4a91221e438c460174ddcb480a15561ebd92bf31a0c755ef76d43660")
out.mkdir()
save("alternative.inl", new)
save("arm.hpp", r'''#pragma once
#include "rules/ai_candidate.hpp"
namespace alternative {
inline int first = -1, second = -1, mode = 0;
inline long long billed[3][2]{};
inline int observer() noexcept {
    using ew4::rules::CandidateDecision;
    return CandidateDecision::active(first) ? 1 : CandidateDecision::active(second) ? 2 : 0;
}
} // namespace alternative
''')
model = edit(old, "    return kModel;", r'''    static const CalibratedCombatModel other = []() {
        CalibratedCombatModel model{};
#include "alternative.inl"
        return model;
    }();
    const int observer = alternative::observer();
    const bool selected = (alternative::mode & observer) != 0;
    ++alternative::billed[observer][int(selected)];
    return selected ? other : kModel;''')
save("model.cpp", '#include "arm.hpp"\n'+model)
play = edit(play, "int main(int argc, char **argv) {", "int run240(int argc, char **argv) {")
if not play.rstrip().endswith("}"):
    raise ValueError("entry")
play = play.rstrip()[:-1] + "    return 0;\n}\n"
save("play.cpp", '#include "arm.hpp"\n'+play+r'''
int main(int argc, char** argv) {
    using namespace alternative;
    if (argc < 5) return 2;
    first = std::stoi(argv[argc-3]);
    second = std::stoi(argv[argc-2]);
    mode = std::stoi(argv[argc-1]);
    if (first < 0 || second < 0 || first == second || mode < 1 || mode > 3) return 2;
    argv[argc-3] = nullptr;
    const int rc = run240(argc-3, argv);
    for (int i = 0; i <= 2; ++i) {
        const int expected = (mode & i) != 0;
        if (billed[i][1-expected] || (i != 0 && !billed[i][expected])) return 3;
        std::cerr << "M\t" << i << '\t' << billed[i][0] << '\t' << billed[i][1] << '\n';
    }
    return rc;
}
''')
