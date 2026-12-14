"""Adapt the Egypt sampler to read the same pre-action checkpoints on both sides of #102."""
from hashlib import sha256
from pathlib import Path
import sys

base, out = map(Path, sys.argv[1:])


def load(name, expected):
    b = (base / name).read_bytes()
    if sha256(b).hexdigest() != expected:
        raise RuntimeError(f"Unexpected source {name}")
    return b.decode("utf8")


def write(name):
    with (out / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(src)


def put(a, b):
    global src
    if src.count(a) != 1:
        raise RuntimeError(f"Unrecognized boundary {a}")
    src = src.replace(a, b)


src = load("position65.cpp", "65af150113f962e40bb10a5366c7c8c2c9a63ce153ca19b72a8811842d6fdf24")
put("    int tick=418,", '    require(first_cut>=419 && last_cut<=429, "Choose a recorded window");\n    int tick=first_cut-1,')
put('        if (tick==429) {reason="after_wait";break;}', r"""        if (tick>=last_cut && !g.ai.submitted && !g.ai.followup) {reason="settled";break;}
        if (g.turn.current_country!=25) {reason="handover";break;}""")
put("if (tick==first_cut || tick==last_cut || tick==428 || tick==429)",
    "if (first_cut==419 && (tick==428 || tick==429))")
put('            require(prompt==TurnPrompt::none && !g.ai.submitted && !g.ai.followup,"Not an independent decision");', "")
put('    require(!last_cut, "Handover ended before cut");', '    require(!rejected && tick>=first_cut,"Broken window");')
put('    require(argc==3 || argc==4 || argc==6, "assets checkpoint [fresh output | prefix first last]");',
    '    require(argc==6, "assets checkpoint fresh_output first last");')
write("window67.cpp")

src = load("tactics65.cpp", "6f88312547936b69d10ea3e7c8d8fc9b9ef2f10e62d2fc684ffeef6dc0f1c6e0")
marker = '        std::cerr << "UNIT\\t" << watch65'
put(marker, r"""        const auto& site = ctx.initial_state.tiles.at(ctx.initial_state.friendlies[u].start_tile_idx);
#ifdef PRE_PRESSURE_SPLIT
        const int projection = site.initially_threatened_own_site ? 2 : 0;
#else
        const int projection = static_cast<int>(site.initial_site_threat);
#endif
        std::cerr << "SITE67\t" << watch65 << '\t' << u << '\t' << tile << '\t' << site.city_value
                  << '\t' << ctx.w_def << '\t' << projection << '\n';
""" + marker)
write("options67.cpp")
