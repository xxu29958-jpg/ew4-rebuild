"""Join I–III to the accepted command tape before consulting IV."""

from collections import Counter, defaultdict

from .io_and_identity import COMMAND_KIND_NORMALIZE
from .observatory_v2_sources import Gap, integer, mark, missing, number, ratio

UNKNOWN = "原因未知"
RETARGET = "受新敌情触发的合法转火/改道"
MISSIONS = ("advance", "defend", "regroup", "restore_supply")
INTENTS = (*MISSIONS, "breach", "chokepoint", "screen")
CODES = {
    "directive_target_engaged",
    "directive_approach_maneuver",
    "new_contact_retarget",
    "corridor_or_zoc_blocked",
    "out_of_range_or_state_gated",
    "directive_superseded",
    "budget_or_solver_fallback",
    "unknown_reason",
}
DELTAS = {
    "new_enemy_contact",
    "own_city_loss",
    "ally_city_loss",
    "supply_cut",
    "scsa_subfront_shift",
    "other_observed",
    "verified_no_delta",
}
OWNERS = {"oep_tactics", "engagement_fallback", "a3n_routine_skip", "scripted_retreat", "human_manual"}
SOURCES = {"joint_tree", "local_advisor", "delegated_sector", "none"}
F, M, G, R = (
    "compliant_fire",
    "compliant_maneuver",
    "command_execution_gap",
    "tactical_retarget_on_new_contact",
)


def nat(row, name):
    v = integer(row.get(name))
    return v if v is not None and v >= 0 else None


def tiles(text):
    return {int(t) for t in text.split(",") if t} if text is not None else None


def indexed(rows, fields):
    out = {}
    for row in rows:
        k = tuple(row.get(f) for f in fields.split())
        out[k] = None if k in out else row
    return out


def contact_ids(row):
    if "contact_ids" in row:
        return set(filter(None, row["contact_ids"].split(",")))
    text = next((v for k, v in row.items() if k.startswith("contacts_id_owner_tile")), None)
    if text is None:
        return None
    return {c.split(":", 1)[0] for c in text.split(",") if c}


def delta_for(q, refs_by_line):
    kind = q.get("trigger_intel_delta")
    refs = {k: q.get(k) for k in ("learned_at_ref", "before_ref", "after_ref", "decision_branch_ref")}
    if kind not in DELTAS or not all(refs.values()) or q.get("observer") != q["seat"]:
        return None
    before, after, learned = (
        refs_by_line.get(refs[k]) for k in ("before_ref", "after_ref", "learned_at_ref")
    )
    if not all((before, after, learned)) or refs["decision_branch_ref"] != q["_ref"]:
        return None
    if any(
        r.get("seat") != q["seat"] or number(r, "step", 0) > number(q, "step", 0)
        for r in (before, after, learned)
    ):
        return None
    if not number(before, "step") <= number(after, "step") <= number(learned, "step"):
        return None
    if kind == "new_enemy_contact":
        old, new = contact_ids(before), contact_ids(after)
        if old is None or new is None or not new - old:
            return None
    elif kind == "verified_no_delta":
        if not before.get("intel_state_hash") or before["intel_state_hash"] != after.get("intel_state_hash"):
            return None
    elif after.get("delta_kind") != kind:
        return None
    return dict(kind=kind, observer=int(q["seat"]), **refs)


def settled(a, s):
    """Return a command-bound outcome and the effect of the applicable facility/defender."""
    if not s or s.get("applied") != "1" or (a["step"], a["command_id"]) != (s["step"], s["command_id"]):
        return None, None
    # A removed installation resets its storage slot to 100. Compare effective durability.
    inst = a.get("inst_present_before")
    removed = inst == "1" and s.get("inst_present_after") == "0"
    installation = nat(a, "inst_durability_before")
    installation_after = 0 if removed else nat(s, "inst_durability_after")
    city = nat(a, "city_durability_before")
    city_after = nat(s, "city_durability_after")
    level, post = nat(a, "city_level_before"), integer(s.get("city_level_after"))
    if city is not None and s.get("city_durability_after") == "-1" and post == -1:
        city_after = 0
    pairs = [(city, city_after)] if city is not None else []
    if inst == "1":
        pairs.append((installation, installation_after))
    changes = [after - before for before, after in pairs if None not in (before, after)]
    d = min(changes) if changes else None
    drops = [int(before >= 30 and after < 30) for before, after in pairs if None not in (before, after)]
    if None not in (level, post):
        drops.append(max(0, level - max(post, 0)))
    if removed:
        drops.append(1)
    tier = max(drops) if drops else None
    clear = {"0": False, "1": True}.get(s.get("defender_cleared"))
    hp = integer(s.get("hp_delta"))
    if a.get("target_unit_id") == "0":
        clear = False
    elif clear is not None and (
        hp is None
        or nat(a, "defender_hp_before") is None
        or nat(s, "defender_hp_after") != nat(a, "defender_hp_before") + hp
    ):
        clear = None
    changes = (d is not None and d < 0, bool(tier), removed, clear is True)
    facility_known = (
        inst in ("0", "1")
        and a.get("city_durability_before") not in (None, "")
        and all(None not in pair for pair in pairs)
        and (city is None or None not in (level, post))
    )
    effect = True if any(changes) else False if facility_known and clear is not None else None
    outcome = dict(
        command_id=a["command_id"],
        before_ref=a["_ref"],
        after_ref=s["_ref"],
        fort_durability_delta=d,
        fort_tier_drop=tier,
        hp_delta=hp,
        defender_cleared_or_displaced=clear,
        morale_delta=integer(s.get("morale_delta")),
        tile_captured={"1": True, "0": False}.get(s.get("tile_captured")),
        counterattack_hp_loss=nat(s, "counterattack_hp_loss"),
    )
    return outcome, effect


def classify(q, intent, action, cmd, reason, delta, moves, attacks):
    """This function has no settlement argument. A legitimate zero-damage shot is still F."""
    if not action["committed"]:
        return (
            "rejected" if q.get("disposition") in ("rejected", "advisor_wait_ignored") else "unknown_reason"
        )
    if not action["legal_pre_rng"]:
        return "unknown_reason"
    target, to = nat(q, "target_tile"), action["to_tile"]
    if q.get("order_source") == "none":
        return "no_opportunity"
    if target is None or not q.get("order_source"):
        return "unknown_reason"
    if reason == "new_contact_retarget" and delta and delta["kind"] == "new_enemy_contact" and to != target:
        return R
    if reason == "directive_superseded":
        return "superseded"
    if intent != "breach":
        return "compliant_other" if to == target and q["order_source"] != "none" else "unknown_reason"
    if cmd.get("unit_cat") != "art":
        return "no_opportunity" if cmd.get("unit_cat") else "unknown_reason"
    if action["kind"] == "attack" and to == target and cmd.get("_fortified"):
        return F
    if (
        action["kind"] == "move"
        and target not in attacks
        and to in moves
        and (
            to in (tiles(q.get("eligible_firing_positions")) or set())
            or f"{to}/{target}" in (q.get("oep_portfolio") or "").split(",")
            and nat(q, "intermediate") == to
            and nat(q, "destination") == target
        )
    ):
        return M
    if reason in ("corridor_or_zoc_blocked", "out_of_range_or_state_gated"):
        return "other_explained"
    if (
        target in attacks
        and delta
        and delta["kind"] == "verified_no_delta"
        and q.get("exceptions_closed") == "1"
    ):
        return G
    return "unknown_reason"


class Probe:
    def __init__(self, run):
        self.run = run
        self.q = run.table("probe/opportunities")
        self.actions = run.table("probe/actions")
        self.posts = run.table("probe/settlements")
        self.tape = indexed(run.table("commands").rows, "step round seat")
        self.post = indexed(self.posts.rows, "step command_id")
        self.by_plan = defaultdict(list)
        for a in self.actions.rows:
            self.by_plan[a.get("plan_step"), a.get("round"), a.get("seat"), a.get("ordinal")].append(a)
        self.qindex = indexed(self.q.rows, "step round seat ordinal")
        self.commands = indexed(self.actions.rows, "command_id")
        self.reviews = defaultdict(list)
        for row in run.table("probe/reviews").rows:
            self.reviews[row.get("round"), row.get("seat"), row.get("sector")].append(row)
        self.fronts = indexed(run.table("probe/front-intel").rows, "step round seat mission tile")
        self.events = run.table("probe/operators")
        self.intel = {
            r["_ref"]: r
            for kind in ("probe/contacts", "probe/front-intel", "probe/reviews")
            for r in run.table(kind).rows
        }
        self.errors = defaultdict(list)
        self.all = {}

    def accepted(self, a):
        cmd = self.tape.get((a.get("step"), a.get("round"), a.get("seat")))
        if not cmd or self.commands.get((a.get("command_id"),)) is not a:
            return None
        if (cmd.get("source"), cmd.get("target"), COMMAND_KIND_NORMALIZE.get(cmd.get("kind"))) != (
            a.get("from_tile"),
            a.get("to_tile"),
            a.get("kind"),
        ):
            return None
        return cmd

    def opportunity(self, q, a, plan):
        run = self.run
        uid = q.get("lead_unit_id")
        if uid in ("0", "-1"):
            return None
        if not uid or not uid.isdigit():
            raise Gap(f"{q['_ref']}.lead_unit_id lacks a unit identity")
        gaps = []

        def gap(field, detail, code="missing_witness_reason"):
            gaps.append(dict(field=field, code=code, detail=detail))

        country, rnd, step, ordinal = (number(q, f, 0) for f in ("seat", "round", "step", "ordinal"))
        source, target = q.get("order_source"), nat(q, "target_tile")
        mi = nat(q, "mission")
        mission = MISSIONS[mi] if mi is not None and mi < len(MISSIONS) else None
        cmd = self.accepted(a) if a else None
        if cmd and (a.get("actor_unit_id") != uid or number(a, "step") < step):
            cmd = None
        fortified = bool(
            a and (nat(a, "city_durability_before") is not None or a.get("inst_present_before") == "1")
        )
        intent = q.get("intent") or mission
        if not q.get("intent") and mission == "advance" and target in plan.get("breach_targets", []):
            intent = "breach"
        if intent not in INTENTS:
            intent = None
        receipt = q["_ref"]
        reviews = [
            r
            for r in self.reviews[q["round"], q["seat"], q.get("sector")]
            if r.get("chosen_target") == q.get("target_tile") and number(r, "step") <= step
        ]
        front = self.fronts.get((q["step"], q["round"], q["seat"], q.get("mission"), q.get("target_tile")))
        origin = front if source == "local_advisor" else reviews[-1] if reviews else None
        order = dict(
            directive_id=q.get("directive_id") or None,
            directive_revision=nat(q, "directive_revision"),
            source=source if source in SOURCES else None,
            front_mission=mission,
            intent=intent,
            intent_map_ref="observatory_v2_probe.py#opportunity" if intent else None,
            target_tile=target,
            corridor=next((k for k, v in plan.get("corridors", {}).items() if target in v["tiles"]), None),
            sector=nat(q, "sector"),
            constraints_ref=q.get("constraints_ref") or None,
            validity_ref=q.get("validity_ref") or None,
            receipt_ref=receipt,
        )
        if not order["directive_id"]:
            gap(
                "order_received.directive_id/directive_revision",
                f"{receipt} records issued_round and committed_round only",
            )
        if not order["validity_ref"]:
            gap("order_received.validity_ref", f"{receipt} witnesses receipt at this tick only")
        if source and source not in SOURCES:
            gap("order_received.source", f"{receipt} native order_source={source}; outside published enum")
        reason = q.get("selection_reason_code", "unknown_reason")
        if reason not in CODES:
            reason = "unknown_reason"
        delta = delta_for(q, self.intel)
        if not delta:
            gap(
                "selection_rationale.trigger_intel_delta",
                f"{receipt} no decision-bound before/after contact evidence",
                "unknown_reason",
            )
        if reason == "unknown_reason":
            gap(
                "selection_rationale.selection_reason_code",
                f"{receipt} no explicit selection branch",
                "unknown_reason",
            )
        owner = q.get("planner_owner")
        if owner not in OWNERS:
            gap(
                "selection_rationale.planner_owner",
                f"{receipt} native planner_owner={owner}; outside published enum",
            )
        moves, attacks = tiles(q.get("move_tiles")), tiles(q.get("attack_tiles"))
        count = nat(q, "legal_action_count")
        if (
            moves is None
            or attacks is None
            or count is None
            or count != len(moves) + len(attacks) + (q.get("wait") == "1")
        ):
            count, eligible = None, None
            gap("selection_rationale.legal_action_count", f"{receipt} incomplete legal alternatives")
        else:
            eligible = sorted(moves | attacks)
        select = dict(
            legal_action_count=count,
            eligible_target_tiles=eligible,
            candidate_set_ref=receipt if eligible is not None else None,
            planner_owner=owner if owner in OWNERS else None,
            planner_path_ref=receipt,
            chosen_lead_tile=nat(q, "chosen_lead_tile"),
            lead_unit_id=uid,
            selection_reason_code=reason,
            trigger_intel_delta=delta,
        )
        action = outcome = effect = None
        if a:
            kind = "attack" if a["kind"] == "steady_attack" else a["kind"]
            to, start = nat(a, "to_tile"), nat(a, "from_tile")
            direct = start == select["chosen_lead_tile"] and to in (
                (attacks if kind == "attack" else moves) or ()
            )
            follow = (
                kind == "attack"
                and nat(q, "destination") == to
                and nat(q, "intermediate") == start
                and number(a, "step") > step
            )
            action = dict(
                command_id=a["command_id"],
                kind=kind,
                raw_kind=a["kind"],
                from_tile=start,
                to_tile=to,
                target_entity_id=a["target_unit_id"] if a.get("target_unit_id") != "0" else None,
                committed=bool(cmd and q.get("committed") == "1"),
                legal_pre_rng=bool(cmd and (direct or follow)),
                pre_state_ref=a["_ref"],
                commit_ref=cmd["_ref"] if cmd else None,
                execution_bucket="unknown_reason",
            )
            action["execution_bucket"] = classify(
                q,
                intent,
                action,
                dict(cmd or {}, _fortified=fortified),
                reason,
                delta,
                moves or set(),
                attacks or set(),
            )
            if cmd:
                outcome, effect = settled(a, self.post.get((a["step"], a["command_id"])))
            if not cmd:
                gap(
                    "action_executed.commit_ref",
                    f"{a['_ref']} commands.tsv identity/actor/seat/step mismatch",
                )
            if not outcome:
                gap(
                    "settlement_outcome",
                    f"settlements.tsv missing committed post-state for {a['command_id']}",
                )
        elif q.get("disposition") in ("ai_wait_applied", "advisor_wait_ignored"):
            applied = q["disposition"] == "ai_wait_applied"
            action = dict(
                command_id=None,
                kind="wait",
                raw_kind=q["disposition"],
                from_tile=select["chosen_lead_tile"],
                to_tile=select["chosen_lead_tile"],
                target_entity_id=None,
                committed=applied,
                legal_pre_rng=q.get("wait") == "1",
                execution_bucket="unknown_reason" if applied else "rejected",
                pre_state_ref=receipt,
                commit_ref=receipt,
            )
            if applied and action["legal_pre_rng"]:
                if (
                    intent in ("defend", "chokepoint")
                    and target == action["from_tile"]
                    and q.get("wait_allowed") == "1"
                ):
                    action["execution_bucket"] = "compliant_other"
                elif intent == "breach" and q.get("unit_cat") == "art":
                    action["execution_bucket"] = classify(
                        q, intent, action, q, reason, delta, moves or set(), attacks or set()
                    )
        else:
            gap("action_executed", f"{receipt} lacks a bound commit")
        if outcome and outcome["morale_delta"] is None:
            gap(
                "settlement_outcome.morale_delta",
                f"{outcome['after_ref']} has no defender morale after settlement",
            )
        if not order["constraints_ref"]:
            gap("order_received.constraints_ref", f"{receipt} has no complete constraint reference")
        data = dict(
            run_id=run.id,
            round=rnd,
            country=country,
            step=step,
            ordinal=ordinal,
            unit_identity=uid,
            order_received=order,
            selection_rationale=select,
            action_executed=action,
            settlement_outcome=outcome,
            gaps=gaps,
        )
        bucket = action["execution_bucket"] if action else "unknown_reason"
        notes = [UNKNOWN] if reason == "unknown_reason" or bucket == "unknown_reason" or not delta else []
        if bucket == R:
            notes.append(RETARGET)
        if owner not in OWNERS:
            notes.append(f"planner_owner={owner}")
        if source not in SOURCES:
            notes.append(f"order_source={source}")
        if origin:
            notes.append(origin["_ref"])
        readout = dict(
            order_received=intent,
            selection_rationale=reason,
            action_executed=bucket,
            settlement_outcome=None
            if outcome is None
            else dict(
                fort_durability_delta=outcome["fort_durability_delta"],
                hp_delta=outcome["hp_delta"],
                breach_effect=effect if bucket == F else None,
            ),
            notes=notes,
        )
        return data, readout, effect

    def joined(self, key, q, plan):
        for a in self.by_plan.get(key, []) or [None]:
            item = self.opportunity(q, a, plan)
            if item:
                yield item

    def units(self, seat, plan):
        if seat not in self.all:
            result = []
            for key, q in self.qindex.items():
                if not q or q.get("seat") != str(seat):
                    continue
                try:
                    result.extend(self.joined(key, q, plan))
                except (Gap, ValueError, KeyError) as error:
                    self.errors[seat].append(f"{q['_ref']}: {error}")
            self.all[seat] = result
        return self.all[seat]

    def metrics(self, metric, domain, plan):
        seat = domain["seat"]
        units = self.units(seat, plan)
        if self.errors[seat]:
            raise Gap(self.errors[seat][0])
        want = domain.get("tile")
        if want is not None:
            units = [u for u in units if u[0]["order_received"]["target_tile"] == want]
        relevant = [u for u in units if u[1]["order_received"] == "breach"]
        counts = Counter()
        grouped = defaultdict(list)
        for d, read, effect in relevant:
            grouped[d["step"], d["ordinal"], d["unit_identity"]].append(read["action_executed"])
        for buckets in grouped.values():
            counts[next((b for b in (F, R, G, M, "unknown_reason") if b in buckets), buckets[0])] += 1
        fires = {
            u[0]["action_executed"]["command_id"]: u[2] for u in relevant if u[1]["action_executed"] == F
        }
        self.q.require(
            "step round seat ordinal order_source target_tile lead_unit_id legal_action_count committed"
        )
        self.run.require_seal("probe/opportunities", seat)
        if "intent" not in self.q.columns and "breach_targets" not in plan:
            raise Gap("analysis.plan.breach_targets or explicit pre-selection opportunity intent missing")
        self.actions.require("step command_id round seat actor_unit_id plan_step ordinal from_tile to_tile")
        if (
            not self.run.sealed("probe/actions")
            and not self.action_domain_closed(seat)
            or any(v is None for k, v in self.qindex.items() if k[2] == str(seat))
            or any(
                k[2] == str(seat)
                and (
                    not self.qindex.get(k)
                    or any(
                        a["actor_unit_id"] != self.qindex[k]["lead_unit_id"] or not self.accepted(a)
                        for a in aa
                    )
                )
                for k, aa in self.by_plan.items()
            )
        ):
            raise Gap(f"probe/actions.tsv opportunity/commands.tsv binding incomplete for seat={seat}")
        support = dict(buckets=dict(counts))
        if metric == "breach_effect_given_executed_fire":
            for unit, read, _ in relevant:
                act = unit["action_executed"] or {}
                if (
                    act.get("kind") == "attack"
                    and act.get("to_tile") == unit["order_received"]["target_tile"]
                    and read["action_executed"] == "unknown_reason"
                ):
                    raise Gap(f"probe/actions.tsv unclassified prospective F at {act.get('command_id')}")
            if None in fires.values():
                raise Gap(
                    f"probe/settlements.tsv missing effective post-state for command(s) {[k for k, v in fires.items() if v is None][:8]}"
                )
            return ratio(sum(fires.values()), len(fires), **support)
        if counts["unknown_reason"]:
            cell = missing(
                f"probe/opportunities.tsv seat={seat}: legal alternatives, exception or retarget branch unclosed"
            )
            cell["reasons"].append(
                dict(
                    code="unknown_reason",
                    detail="selection_rationale.trigger_intel_delta lacks causal binding",
                )
            )
            cell["support"] = support
            return cell
        den = counts[F] + counts[M] + counts[G]
        if metric == "directive_execution_compliance_rate":
            return ratio(counts[F] + counts[M], den, **support)
        if metric == "retarget_count":
            return mark(counts[R], counts[R], den + counts[R], **support)
        return ratio(counts[R], den + counts[R], **support)

    def action_domain_closed(self, seat):
        cmds = [
            r
            for r in self.tape.values()
            if r
            and r.get("seat") == str(seat)
            and COMMAND_KIND_NORMALIZE.get(r["kind"]) in ("attack", "steady_attack", "move")
            and (r["source"] != r["target"] or COMMAND_KIND_NORMALIZE.get(r["kind"]) != "move")
        ]
        actions = [a for a in self.actions.rows if a.get("seat") == str(seat)]
        return (
            self.run.sealed("commands")
            and len(actions) == len(cmds)
            and all(self.accepted(a) for a in actions)
        )


def probe(run):
    if "probe" not in run.cache:
        run.cache["probe"] = Probe(run)
    return run.cache["probe"]
