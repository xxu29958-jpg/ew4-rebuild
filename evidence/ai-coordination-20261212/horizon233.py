"""Observe projection, local actions and raw gain in an offline copy of the third ply."""
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
source, dest = map(Path, sys.argv[1:])
fixed = dest / "fresh"
reply = dest / "observed"
for name, paths in [("counter226", (source, fixed)), ("reply230", (source, fixed, reply))]:
    subprocess.run([sys.executable, "-B", "-I", "-X", "utf8", str(here / (name + ".py")), *paths], check=True)
s = (reply / "reply.cpp").read_text("utf8")
i = s.index("int simulate_ply3_friendly_continuation(")
j = s.index("void evaluate_flexible_horizon(", i)
b = s[i:j]


def instrument(marker, text):
    global b
    if b.count(marker) != 1:
        raise ValueError(marker)
    b = b.replace(marker, text + "\n" + marker)


instrument("    if (active_f == 0) {", r"""    if (shadow230::slot>=0) {
        std::cerr<<"SUPPORT\t"<<shadow230::slot<<'\t'<<active_f<<'\t'<<int(s3.friendly_count)
                 <<'\t'<<int(s3.enemy_count)<<'\t'<<int(s3.friendlies[0].strength)
                 <<'\t'<<s3.friendlies[0].alive<<'\n';
    }""")
instrument("        LandingPreview preview", "        int attempts233=0, possible233=0, positive233=0, cities233=0;")
instrument("            const auto exchange = preview.forecast", "            ++attempts233;")
instrument("            if (sc > best_sc) {", "            ++possible233; positive233 += sc>0;")
instrument("                mb += lt.city_value + 40;", "                ++cities233;")
instrument("        if (best_kind == OepActionKind::move_only) {", r"""        if (shadow230::slot>=0) {
            auto tile=[&](int k){return k>=0?s3.tiles[k].world_tile:-1;};
            std::cerr<<"MENU\t"<<shadow230::slot<<'\t'<<int(fslot)<<'\t'<<tile(orig_idx)<<'\t'
                     <<int(fu.strength)<<'\t'<<int(fu.movement)<<'\t'<<fu.is_garrison_reserved<<'\t'
                     <<attempts233<<'\t'<<possible233<<'\t'<<positive233<<'\t'<<cities233<<'\t'
                     <<int(best_kind)<<'\t'<<tile(best_land)<<'\t'<<tile(best_tgt)<<'\t'<<best_sc
                     <<'\t'<<reach_count;
            for (int k=0;k<reach_count;++k) std::cerr<<'\t'<<tile(reach_buf[k]);
            std::cerr<<'\n';
        }""")
instrument("    return std::max(0, static_cast<int>(std::lround(gain)));",
           r"""    if (shadow230::slot>=0) std::cerr<<"RAW\t"<<shadow230::slot<<'\t'<<gain<<'\n';""")
with (reply / "third.cpp").open("x", encoding="utf8", newline="\n") as out:
    out.write(s[:i]+b+s[j:])
