"""Validate the published Draft 2020-12 contract and render the same typed object."""

import json
import math
from pathlib import Path
import re

from .observatory_v2_sources import canonical

SCHEMA_PATH = Path(__file__).with_name("observatory_v2.schema.json")
SCHEMA = json.loads(SCHEMA_PATH.read_bytes())
TYPES = {
    "object": dict,
    "array": list,
    "string": str,
    "null": type(None),
    "boolean": bool,
    "integer": int,
    "number": (int, float),
}


def equal(a, b):
    return (not isinstance(a, bool) and not isinstance(b, bool) or type(a) is type(b)) and a == b


def problem(rule, x, path="$"):
    """The closed keyword vocabulary of the shipped schema; no network resolver or dependencies."""
    if isinstance(rule, bool):
        return None if rule else path
    if "$ref" in rule:
        failure = problem(SCHEMA["$defs"][rule["$ref"].split("/")[-1]], x, path)
        if failure:
            return failure
    kinds = rule.get("type")
    if kinds:
        if isinstance(kinds, str):
            kinds = [kinds]
        if not any(
            isinstance(x, TYPES[k]) and (k not in ("integer", "number") or not isinstance(x, bool))
            for k in kinds
        ):
            return path + ".type"
    if (
        "const" in rule
        and not equal(x, rule["const"])
        or "enum" in rule
        and not any(equal(x, y) for y in rule["enum"])
    ):
        return path + ".enum"
    if "anyOf" in rule and all(problem(r, x, path) for r in rule["anyOf"]):
        return path + ".anyOf"
    for r in rule.get("allOf", []):
        err = problem(r, x, path)
        if err:
            return err
    if "if" in rule:
        branch = "else" if problem(rule["if"], x, path) else "then"
        err = problem(rule.get(branch, {}), x, path)
        if err:
            return err
    if isinstance(x, dict):
        missing = set(rule.get("required", ())) - x.keys()
        if missing:
            return path + ".required=" + str(sorted(missing))
        props = rule.get("properties", {})
        if rule.get("additionalProperties") is False and not x.keys() <= props.keys():
            return path + ".additionalProperties"
        for k in props.keys() & x.keys():
            err = problem(props[k], x[k], path + "." + k)
            if err:
                return err
    if isinstance(x, list):
        if not rule.get("minItems", 0) <= len(x) <= rule.get("maxItems", math.inf):
            return path + ".length"
        if rule.get("uniqueItems") and len({canonical(v) for v in x}) != len(x):
            return path + ".uniqueItems"
        if "contains" in rule and not any(problem(rule["contains"], v) is None for v in x):
            return path + ".contains"
        prefix = rule.get("prefixItems", [])
        if prefix or "items" in rule:
            for i, v in enumerate(x):
                err = problem(prefix[i] if i < len(prefix) else rule.get("items", True), v, f"{path}[{i}]")
                if err:
                    return err
    if isinstance(x, str) and (
        len(x) < rule.get("minLength", 0) or "pattern" in rule and not re.search(rule["pattern"], x)
    ):
        return path + ".string"
    if type(x) in (float, int) and not rule.get("minimum", -math.inf) <= x <= rule.get("maximum", math.inf):
        return path + ".range"
    return None


def validate(report):
    json.dumps(report, allow_nan=False)
    err = problem(SCHEMA, report)
    if err:
        raise ValueError("Observatory v2 schema violation at " + err)
    c = report["coverage"]
    if c["planned_pairs"] != sum(
        c[k] for k in ("identity_pairs", "baseline_only", "candidate_only", "neither", "invalid_pairs")
    ):
        raise ValueError("pair coverage does not reconcile")
    for row in report["rows"]:
        s = row["support"]
        if not (
            0 <= s["usable_pairs"] <= s["matched"] <= s["expected"] <= c["planned_pairs"]
            and s["seed_clusters"] <= s["usable_pairs"]
        ):
            raise ValueError("inconsistent pair support for " + row["metric"])
        if row["ci95"] is not None and (row["ci95"][0] > row["ci95"][1] or s["seed_clusters"] < 2):
            raise ValueError("invalid bootstrap interval")
        for name in ("baseline", "candidate", "paired_delta", "paired_distance"):
            q = row[name]
            if (
                q
                and "n" in q
                and (
                    (q["n"] == 1) != (q["stdev"] is None)
                    or not q["min"] <= q["p10"] <= q["p50"] <= q["p90"] <= q["max"]
                )
            ):
                raise ValueError("invalid distribution in " + name)
        samples, reads = row.get("opportunity_samples", []), row.get("readouts", [])
        if samples and len(samples) != len(reads):
            raise ValueError("opportunity and readout lengths differ")
        for unit, read in zip(samples, reads):
            a, o = unit["action_executed"], unit["settlement_outcome"]
            if o and (not a or not a["committed"] or a["command_id"] != o["command_id"]):
                raise ValueError("unbound settlement outcome")
            if a and a["execution_bucket"] != read["action_executed"]:
                raise ValueError("readout action differs from its opportunity")
    return report


def fmt(val):
    if val is None:
        return "—"
    if isinstance(val, dict):
        if "estimate" in val:
            return fmt(val["estimate"])
        return " / ".join(fmt(val[k]) for k in ("p10", "p50", "p90"))
    if isinstance(val, list):
        return " / ".join(fmt(v) for v in val)
    if isinstance(val, float):
        return format(val, ".6g")
    return str(val).replace("|", r"\|").replace("\n", " ")


def markdown(report):
    c = report["coverage"]
    lines = [
        "# 《1805》双层观测台",
        "",
        f"{report['baseline']['id']} → {report['candidate']['id']}　"
        f"{c['identity_pairs']} / {c['planned_pairs']} 个配对，{c['seed_clusters']} 个独立种子。",
        "",
        "|面板 / 指标|范围 / 阶段|有效配对 / 种子|基线 p10 / p50 / p90|候选 p10 / p50 / p90|配对差 / 距离 / 队列差|95% 区间|W1 / JSD (bit)|成功 / 机会（基线 · 候选）及缺测来源|",
        "|---|---|---:|---|---|---|---|---|---|",
    ]
    provenance = c["ledger"]["path"]
    if provenance.startswith("data:"):
        provenance = "JSON coverage.ledger（内嵌完整见证）"
    lines[4:4] = [f"逐局见证 {provenance}", ""]
    samples = []
    for r in report["rows"]:
        s = r["support"]
        cut = " ".join(f"{k}={v}" for k, v in r["slice"].items() if v is not None and k != "scenario")
        reasons = [
            f"{x['side']} {x['code']} {x.get('field', '')} {x.get('detail', '')} ×{x['n']}"
            for x in s["reasons"]
        ]
        diff = next(
            (r[k] for k in ("paired_delta", "paired_distance", "cohort_delta") if r[k] is not None), None
        )
        counts = " · ".join(
            fmt(s[n]["successes"]) + "/" + fmt(s[n]["opportunities"]) for n in ("baseline", "candidate")
        )
        cells = [
            f"{r['panel']} · {r['metric']} ({r['unit']})",
            f"{cut} / {r['population']} / {r['method']}",
            f"{s['usable_pairs']} / {s['seed_clusters']}",
            fmt(r["baseline"]),
            fmt(r["candidate"]),
            fmt(diff),
            fmt(r["ci95"]),
            fmt([r["w1"], r["jsd_bits"]]),
            " ".join([counts, *reasons, *r["notes"]]),
        ]
        lines.append("|" + "|".join(fmt(x) for x in cells) + "|")
        samples.extend(zip(r.get("opportunity_samples", []), r.get("readouts", [])))
    if samples:
        lines.extend(
            [
                "",
                "## 单位机会 I–IV",
                "",
                "|run / 席 / 轮 / 步.序 / 单位|I 收令|II 选手 / 合法数 / 原因|III 提交|IV 结算|依据|",
                "|---|---|---|---|---|---|",
            ]
        )
        for u, v in samples:
            order, sel, a, o = (
                u.get(k) or {}
                for k in ("order_received", "selection_rationale", "action_executed", "settlement_outcome")
            )
            cells = [
                f"{u['run_id']} / {u['country']} / R{u['round']} / {u['step']}.{u['ordinal']} / u{u['unit_identity']}",
                f"{fmt(order.get('source'))} {fmt(order.get('intent'))}@{fmt(order.get('target_tile'))} {fmt(order.get('corridor'))}",
                f"{fmt(sel.get('planner_owner'))} / {fmt(sel.get('legal_action_count'))} / {v['selection_rationale']}",
                f"{fmt(a.get('raw_kind'))} {fmt(a.get('from_tile'))}→{fmt(a.get('to_tile'))} {v['action_executed']}",
                f"HP Δ {fmt(o.get('hp_delta'))}, fort Δ {fmt(o.get('fort_durability_delta'))}, effect {fmt((v['settlement_outcome'] or {}).get('breach_effect'))}",
                " ".join(
                    str(n)
                    for n in [order.get("receipt_ref"), a.get("commit_ref"), o.get("after_ref"), *v["notes"]]
                    if n
                ),
            ]
            lines.append("|" + "|".join(fmt(x) for x in cells) + "|")
    if report["warnings"]:
        lines.extend(["", "## 非阻断告警", "", "|代码|run|回合|机会|依据|", "|---|---|---|---:|---|"])
        for w in report["warnings"]:
            lines.append(
                "|"
                + "|".join(
                    fmt(x)
                    for x in (
                        w["code"],
                        w["run_id"],
                        w["round_window"],
                        w["exposures"],
                        ", ".join(a["path"] for a in w["evidence"]),
                    )
                )
                + "|"
            )
    return "\n".join(lines) + "\n"
