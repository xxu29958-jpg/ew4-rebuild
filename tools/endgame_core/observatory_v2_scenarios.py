"""Independent deterministic scenarios for corridor lags, surge arrivals and warning exposure."""

from pathlib import Path

from .observatory_v2_sources import Run, file_ref
from .observatory_v2_witness import witness


def exercise(root):
    from .observatory_v2_selftest import PLAN, fixture, write_rows

    folder = Path(root) / "corridor"
    cfg, _ = fixture(folder)

    def rows(name):
        return [{k: v for k, v in r.items() if k != "_ref"} for r in Run(folder, cfg).table(name).rows]

    def put(name, values, header=None):
        path = folder / (name + ".tsv")
        write_rows(path, values, header)
        cfg["ledger_sha256"][name + ".tsv"] = file_ref(path)["sha256"]

    def evaluate(m, **domain):
        return witness(m, domain, Run(folder, cfg), PLAN)

    snaps = rows("rounds")
    for r in snaps:
        if int(r["round"]) >= 3:
            r["cities"] = "6" if r["seat"] == "0" else "4"
        if r["round"] == "3":
            r["city_gains" if r["seat"] == "0" else "city_losses"] = "1"
    put("rounds", snaps)
    put("cities", [dict(round=2, step=18, tile=6797, previous_seat=1, new_seat=0)])
    post = rows("probe/settlements")
    post[1]["city_durability_after"] = "20"
    put("probe/settlements", post)
    rs = [evaluate("breach_capture_xcorr", corridor="Ulm", tau=t) for t in range(4)]
    assert abs(rs[0]["value"] + 0.2) < 1e-12 and abs(rs[1]["value"] - 1) < 1e-12 and rs[2]["value"] is None
    assert [x["support"]["round_pairs"] for x in rs] == [6, 5, 4, 3]
    conv = evaluate("capture_conversion", corridor="Ulm")
    assert (conv["numerator"], conv["denominator"]) == (1, 1)
    # The same accepted wait may be a legal hold or a breach execution gap.
    from .observatory_v2_probe import probe

    p = probe(Run(folder, cfg))
    wait = dict(p.q.rows[3], disposition="ai_wait_applied", wait="1", committed="1", unit_cat="art")
    idle, read, _ = p.opportunity(wait, None, PLAN)
    assert idle["action_executed"]["legal_pre_rng"] and read["action_executed"] == "command_execution_gap"
    guard = dict(wait, intent="defend", wait_allowed="1", target_tile=wait["chosen_lead_tile"])
    assert p.opportunity(guard, None, PLAN)[1]["action_executed"] == "compliant_other"
    # The only changed field is the contact's post snapshot: the explicit reason alone cannot prove R.
    contacts = rows("probe/contacts")
    contacts[-1]["contact_ids"] = contacts[0]["contact_ids"]
    put("probe/contacts", contacts)
    assert evaluate("tactical_retarget_on_new_contact")["value"] is None
    q = rows("probe/opportunities")
    q.append(
        dict(
            q[2],
            step="6",
            lead_unit_id="6",
            chosen_lead_tile="6600",
            planner_owner="second_echelon_surge",
            order_source="sector_surge",
            legal_action_count="2",
            move_tiles="6797",
            attack_tiles="",
            intent="advance",
        )
    )
    put("probe/opportunities", q)
    c = rows("commands")
    c.insert(5, dict(c[2], step="6", source="6600", target="6797", kind="move", unit_cat="inf"))
    put("commands", c)
    a = rows("probe/actions")
    a.append(
        dict(
            a[2],
            step="6",
            command_id="6.0",
            plan_step="6",
            actor_unit_id="6",
            kind="move",
            from_tile="6600",
            to_tile="6797",
        )
    )
    put("probe/actions", a)
    post.append(dict(post[2], step="6", command_id="6.0"))
    put("probe/settlements", post)
    put(
        "national-decisions",
        [
            dict(
                record_kind="online_prediction",
                event="actual_review",
                round=1,
                country=0,
                candidate_id=4,
                label="second_echelon_surge",
                chosen=1,
                reserves="6<-u6",
            )
        ],
    )
    put(
        "probe/reviews",
        [dict(step=1, round=1, seat=0, candidate=4, sector=6, chosen_target=6797, reserves="99,6")],
    )
    put(
        "probe/operators",
        [
            dict(step=s, round=1, seat=0, event=e, value=1)
            for s, e in ((1, "u_considered"), (1, "u_forecast"), (2, "u_considered"), (6, "u_verified"))
        ],
    )
    for metric, den in (("u_arrived_per_chosen", 1), ("u_arrived_per_opportunity", 2)):
        result = evaluate(metric)
        assert (result["numerator"], result["denominator"]) == (1, den), result
    put("probe/settlements", post[:-1])
    assert evaluate("u_arrived_per_chosen")["value"] is None
    # Positive and suppressed warnings are independent from the III/IV treatment result.
    put("commands", [r for r in c if r["kind"] == "end"])
    put("probe/actions", [], list(a[0]))
    put("probe/settlements", [], list(post[0]))
    put("probe/opportunities", [dict(q[0], step=i * 10 + 1, round=i + 1) for i in range(6)])
    w = evaluate("no_global_combat")
    assert w["support"]["warnings"] == [dict(round_window=[1, 6], exposures=6)], w
    qrows = rows("probe/opportunities")
    qrows[1]["attack_tiles"] = ""
    put("probe/opportunities", qrows)
    assert evaluate("no_global_combat")["value"] == 0
    put("probe/reviews", [], "seat round chosen_target".split())
    put(
        "directive-exposures",
        [
            dict(
                round=i,
                seat=0,
                eligible_sectors=1,
                legal_candidates=2,
                commandable_units=1,
                enabled=1,
                budget_fallback=0,
            )
            for i in (1, 2, 3)
        ],
    )
    assert evaluate("empty_directives")["support"]["warnings"] == [dict(round_window=[1, 3], exposures=3)]
    ref = dict(load_id="fixture", p99_ms_by_round={str(i): 2 for i in range(1, 7)})
    w = witness("round_time_spike", {}, Run(folder, cfg), dict(timing_reference=ref))
    assert w["support"]["warnings"] == [dict(round_window=[3, 3], exposures=1)]
