"""Generate a temporary, observation-only translation unit for 14f8d3a or the response comparison."""
from pathlib import Path
import argparse

HERE = Path(__file__).resolve().parent


def instrument(text):
    def once(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError("unexpected source, expected " + old)
        text = text.replace(old, new)

    prefix = "namespace ew4::rules {"
    once(prefix, (HERE / "response110.inc").read_text(encoding="utf-8") + "\n" + prefix)
    start = "    const std::uint64_t seed = compute_oep_seed(ctx, battle.round);"
    once(start, "    SlotWitness proof(ctx);\n" + start)
    trial = "    auto eval_ply1 = [&](OepGenome& g) {"
    once(trial, trial + "\n        proof.log('s',g);")
    memo = ", response_cache" if "OepContinuation previous;" in text else ""
    for proposal, state in (("pop[0]", "scratch_s1" if memo else "baseline_s1"), ("g", "scratch_s1")):
        review = f"        evaluate_flexible_horizon(ctx, {proposal}, {state}, true, diagnostics{memo});"
        once(review, review + f"\n        proof.log('d',{proposal},&{state});")
    limit = "        if (deferred)\n            original_calls +="
    once(limit, "        proof.original=original_calls+static_cast<int>(std::count_if("
         "finalists.begin(), finalists.begin()+fin_count, needs_reply));\n" + limit)
    end = "    const auto& surge = ctx.surge;"
    once(end, "    proof.log('w',best);\n"
         '    std::cerr<<"end\\t"<<proof.original<<"\\t"<<proof.paid.size()<<"\\n";\n' + end)
    return text


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("input", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    source = instrument(args.input.read_text(encoding="utf-8"))
    with args.output.open("x", encoding="utf-8", newline="\n") as f:
        f.write(source)
