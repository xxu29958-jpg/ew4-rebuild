"""Instrument disposable copies of the normal entry, retaining decision-local ranks, identities, draws and work."""
from hashlib import sha256
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
repo, driver, out = map(Path, sys.argv[1:])
assert sha256(driver.read_bytes()).hexdigest() == "fdc68d8470476bb123284c6db32bc9012203f10f87c8ec5fa396d374a9527cca"
s = driver.read_text(encoding="utf8")


def put(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)


def write(name):
    with (out / name).open("x", encoding="utf8", newline="\n") as f:
        f.write(s)


put("int main(int argc", "std::string case69;\nint main(int argc")
put("        Record52 record;", "        case69 = key;\n        Record52 record;")
write("entry69.cpp")
s = (repo / "src/rules/ai_oep_tactics.cpp").read_text(encoding="utf8")
put("namespace ew4::rules {", '#include <iostream>\nextern std::string case69;\nnamespace ew4::rules {')
put("    const auto trial =", r"""
    std::ostringstream log69;
    const auto item69 = [&](const OepGenome& g) {
        log69 << g.signature << '/' << g.ply1_score << '/' << g.ply2_delta << '/' << g.ply3_gain << '/'
              << g.total_score << '/' << g.rank_key << '/' << g.has_ply2 << g.has_ply3 << '/';
        for (int j=0;j<n_units;++j)
            log69 << int(g.order[j]) << ':' << int(g.action_idx[j]) << ':' << int(g.blitz_idx[j]) << ',';
        log69 << '|';
    };
    int generation69 = 0;
    log69 << "begin\t" << case69 << '\t' << seed << '\t' << lead_request.source << '\t' << n_units
          << '\t' << pop_size << '\t' << complete_population << '\n';
    const auto trial =""")
put("#include <iostream>", "#include <iostream>\n#include <sstream>")
put("        const auto m = simulate_ply1_genome(ctx, g, scratch_s1);", r"""        log69 << "first\t" << rng.state << '\t';
        item69(g);
        log69 << '\n';
        const auto m = simulate_ply1_genome(ctx, g, scratch_s1);""")
put("        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);", r"""        evaluate_flexible_horizon(ctx, g, scratch_s1, true, diagnostics);
        log69 << "deep\t" << rng.state << '\t';
        item69(g);
        log69 << '\n';""")
put("        rank_oep_parents(ctx,", "        observe_parents69(ctx,")
put("    const bool coord_oep_relief_on =", r"""    const auto observe_parents69 = [&](const ClusterContext& cluster, std::span<const OepGenome> current,
                                      const OepEvaluationCache* cache, OepIdentity id,
                                      std::span<OepParent> ranked, int copied, int pool) {
        rank_oep_parents(cluster, current, cache, id, ranked, copied, pool);
        log69 << "parents\t" << generation69++ << '\t' << rng.state << '\t' << copied << '\t' << pool << '\t';
        for (std::size_t k = 0; k < current.size(); ++k) {
            item69(current[k]);
            log69 << (ranked[k].genome - current.data()) << '@' << ranked[k].rank << ';';
        }
        log69 << '\n';
    };
    const bool coord_oep_relief_on =""")
put("        if (diverse_final) {", r"""        log69 << "admission\t" << fin_count << '\t' << ordinary_finalists << '\t' << saved_mid << '\t';
        for (int i=0;i<fin_count;++i) item69(finalists[i]);
        log69 << '\n';
        if (diverse_final) {""")
put("        if (deferred) {", r"""        log69 << "final\t" << fin_count << '\t' << saved_mid << '\t';
        for (int i=0;i<fin_count;++i) item69(finalists[i]);
        log69 << '\n';
        if (deferred) {""")
put("    const auto& surge = ctx.surge;", r"""    log69 << "end\t" << case69 << '\t' << rng.state << '\t' << original_calls << '\t'
          << (scores ? scores->count : -1) << '\t' << shared_blocked_reply << '\t';
    item69(best);
    log69 << '\n';
    std::cerr << log69.str();
    const auto& surge = ctx.surge;""")
write("policy69.cpp")
