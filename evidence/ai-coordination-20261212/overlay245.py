"""Reconstruct the rejected ordinary-pass counterfactual only in a fresh directory.

Use the tree containing this experiment, or the preceding signals244 revision.
No command, game save, content file or training record is embedded.
"""
from hashlib import sha256
from pathlib import Path
import sys

edits = {
    "src/rules/ai_plan.cpp": (
        "9c4bb5f0393edf75996bc8333f02234757441d38068c4bf2e94cdb8fa789c77e",
        "8efdb6b505c9e406a449ebfd6a6bb13589e28c4df759024388185e32d9fc5dc1", [
        (587, 587, r"""    // Apply the ordinary purchasing checks even if a valid quote
    // becomes relevant only after all other planners have declined.
    const auto reserved = [&](const AiPlan& proposed, const FrontOrder& mandate, bool local) {
        if (!world_command || mandate.target < 0) return false;
        const int site = purchase_site(proposed);
        const int sector = local || position.city_industry ? purchase_sector(proposed, site) : -1;
        int distance = position.grid.distance(site, mandate.target);
        auto mission = mandate.mission;
        if (!local && position.city_industry) {
            const auto it = nation.theater_directives.find(sector);
            if (it != nation.theater_directives.end() && it->second.target >= 0) {
                distance = position.grid.distance(site,it->second.target);
                mission = it->second.mission;
            }
        }
        const auto funds = local || position.city_industry
            ? sector_funds(position,country,sector) : nation.resources;
        const bool abundant = (local || position.city_industry) && funds.money >= 420 && funds.industry >= 110;
        const int limit = local || position.city_industry ? 14 : 12;
        return !abundant && (mission == FrontMission::regroup || (distance > limit && proposed.card < 44));
    };
    std::optional<SupplyReview> pending;
    const auto finish_turn = [&](const FrontOrder& mandate, bool local) -> std::optional<AiPlan> {
        if (!world_command) return {};
        if (auto recovery = recover_field_army(position,definitions,battle,country,bounds,vis)) return recovery;
        if (!pending) return {};
        note_operator(country,"replacement_attempt",pending->navy);
        auto p = review_production_on_pass(position,definitions,country,bounds,vis,*pending);
        if (!p || p->kind != AiPlanKind::card || !commands_site(position,country,p->intermediate) ||
            (!position.delegated_turn && reserved(*p,mandate,local)) ||
            !can_play_card(position,definitions,country,p->card,p->intermediate)) return {};
        note_operator(country,"replacement_pass",p->intermediate);
        return p;
    };

"""),
        (702, 703, r"""            if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis, &pending)) {
"""),
        (714, 718, r"""            return finish_turn(order,false);
"""),
        (762, 772, r"""            if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis, &pending)) {
                const bool protect_psec_budget = reserved(*plan,psec_order,true);
"""),
        (798, 800, r"""            if (position.city_industry && world_command) return finish_turn(psec_order,true);
"""),
        (921, 922, r"""    if (auto plan = plan_ai_production(position, definitions, country, bounds, plan_random, vis, &pending)) {
"""),
        (923, 946, r"""        const bool protect_budget = reserved(*plan,order,false);
"""),
        (996, 998, r"""            return finish_turn(order,false);
"""),
    ]),
    "src/rules/ai_production_plan.cpp": (
        "737e7466ecf1921e38b2e541a8d2562ae240a610916521fd37d10e64152750d6",
        "951f36b7c4a450664321dc34835dd6858f288272a48d1686af87a1c10fb05cf4", [
        (4, 4, r"""#include "rules/ai_food_renewal.hpp"
"""),
        (288, 289, r"""                                               bool require_playable, const FoodRenewal* funding = nullptr) const {
"""),
        (304, 304, r"""                    if (funding) {
                        const int sector = site_sector(position, target);
                        const auto funds = sector_funds(position, country_id, sector);
                        const auto directive = country().theater_directives.find(sector);
                        const auto floor = directive == country().theater_directives.end()
                            ? ResourceAmounts{} : directive->second.budget_floor;
                        if (offer->price.food || funds.money - offer->price.money < floor.money ||
                            funds.industry - offer->price.industry < floor.industry) continue;
                        if (!funding->assess(sector,offer->price.money,offer->upkeep).funded()) continue;
                    }
"""),
        (379, 379, r"""        const FoodRenewal* funding = nullptr;
"""),
        (384, 385, r"""            group.offers = planner.recruit_options(group.target, navy, food_limit, true, funding);
"""),
        (401, 402, r"""    static constexpr algorithms::StockPolicy policy{40, 4, 30, 20};
    std::optional<AiPlan> replenished(bool navy) {
        if (!position.city_industry || !CandidateDecision::active(country_id) || country().morale_pressure > 0 ||
            step_aside() || vis.size()!=position.tiles.size()) return {};
        const int consumption = country_food_consumption(position, definitions, country_id);
        const auto income = country_income(position, definitions, country_id);
        if (income.food >= consumption) return {};
        // Conditional case: exact replacement of normal use. No surplus
        // credited from the size of a lot. Use the same admission draw.
        if (!policy.admit(policy.score(0, country().resources.food, consumption), random.draw(100))) return {};
        const FoodRenewal funding(position, country_id, income, consumption);
        if (!funding.assess(-1,0,0).funded()) return {};
        Recruitment offers{*this,navy,std::nullopt,true,&funding};
        return search::select_group(offers, random);
    }
    std::optional<AiPlan> recruitment(bool navy, std::optional<SupplyReview>* pending) {
"""),
        (410, 410, r"""            if (pending && exact && imports && balance < 0 && !step_aside()) {
                const int room = balance + imports;
                const auto fits = [room](const ArmyDefinition& army) {
                    return army.category != ArmyCategory::fort && army.consumption <= room;
                };
                // Record only a structural rejection. A failed ordinary
                // draw or a rejected site cannot produce a second chance.
                if (policy.score(balance, country().resources.food, consumption) < 0 || room < 0 ||
                    (room < legacy_estimate &&
                     std::none_of(definitions.armies.begin(), definitions.armies.end(), fits)))
                    pending->emplace(SupplyReview{navy,random});
            }
"""),
        (427, 428, r""""""),
        (439, 440, r"""    std::span<const std::uint8_t> visible, std::optional<SupplyReview>* pending) {
    if (pending) pending->reset();
"""),
        (450, 452, r"""    case AiProductionCategory::land: return planner.recruitment(false, pending);
    case AiProductionCategory::navy: return planner.recruitment(true, pending);
"""),
        (462, 463, r"""    std::span<const std::uint8_t> visible, std::optional<SupplyReview>* pending) {
    if (pending) pending->reset();
"""),
        (486, 487, r"""        if (roll < boundary) return plan_ai_production_category(position, definitions, country, bounds, availability, categories[index], random, visible, pending);
"""),
        (488, 489, r"""    return plan_ai_production_category(position, definitions, country, bounds, availability, AiProductionCategory::transport, random, visible, pending);
}

std::optional<AiPlan> review_production_on_pass(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    std::span<const std::uint8_t> visible, SupplyReview opportunity) {
    if (!position.city_industry || !CandidateDecision::active(country)) return {};
    const auto availability = ai_production_availability(position, definitions, country);
    ProductionPlanner planner{position, definitions, country, bounds, availability, opportunity.admission, visible};
    return planner.replenished(opportunity.navy);
"""),
    ]),
    "src/rules/ai_production_plan.hpp": (
        "e93143b875dc16ab4c1f4c6b460dc47faff60cf9e34a82b71361784fa72e9ba9",
        "bf7efeb3c5a2be31271ecd699ff28159dae655490b737bf43495be7c965412bc", [
        (9, 9, r"""// Valid only inside one call of the planner, on the same immutable
// position and authority. This is neither an order nor a withdrawal.
// The category has already been sampled. Retry no failed lottery.
struct SupplyReview {
    bool navy;
    PlatformRandom admission;
};

std::optional<AiPlan> review_production_on_pass(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    std::span<const std::uint8_t> visible, SupplyReview opportunity);

"""),
        (15, 16, r"""    PlatformRandom& random, std::span<const std::uint8_t> visible = {},
    std::optional<SupplyReview>* pending = nullptr);
"""),
        (22, 23, r"""    PlatformRandom& random, std::span<const std::uint8_t> visible = {},
    std::optional<SupplyReview>* pending = nullptr);
"""),
    ]),
    "tests/dynamic_ai_tactics_test.cpp": (
        "a7abb22984f80c957c57a787b0a3a3bef57925bc2c439f71b868825518784cc8",
        "9078c9f98289cc9fd23668865714ff79162bb3ced537c920441b857d3b2aaf0d", [
        (507, 507, r"""    // Same pre-admission draw for the conditional comparison, never
    // replacement of an ordinary option. No advancement of its caller.
    const auto seen = compute_theater_visibility(b, cfg, 1);
    std::optional<SupplyReview> ticket;
    int granted = 0, declined = 0;
    for (unsigned seed = 1; seed < 81; ++seed) {
        PlatformRandom dice(seed);
        const auto state = dice.state();
        auto issued = plan_ai_production_category(b, cfg, 1, game.bounds, ai_production_availability(b, cfg, 1),
                                                  AiProductionCategory::land, dice, seen, &ticket);
        check(!issued && ticket && !ticket->navy && dice.state() == state, "Premature or rerolled purchase");
        auto quote = review_production_on_pass(b, cfg, 1, game.bounds, seen, *ticket);
        auto original = PlatformRandom(seed);
        const bool admit = original.draw(100) <= 50;
        if (quote) {
            check(admit && quote->kind == AiPlanKind::card && quote->intermediate == 10 && quote->card == 0,
                  "Did not preserve the cart or its admission draw");
            ++granted;
        } else if (!admit) ++declined;
        check(dice.state() == state && b == before, "Conditional review mutated the original");
    }
    check(granted && declined, "Both buy and pass must remain possible");
    const auto approved = [&] {
        for (unsigned seed = 1; seed < 81; ++seed) {
            auto p = review_production_on_pass(b, cfg, 1, game.bounds, seen, SupplyReview{false,PlatformRandom(seed)});
            if (p) return true;
        }
        return false;
    };
    owner.sector_budgets[1].money = 159;
    check(!approved(), "Cannot pay for both hire and purchases");
    owner.sector_budgets[1].money = 160;
    owner.theater_directives[1].budget_floor.industry = 41;
    check(!approved(), "Would spend protected materials");
    owner.theater_directives.clear();
    owner.resources.food = 187;
    check(!approved(), "Market closure invalidates the plan");
    owner.resources.food = 250;
    cfg.armies[1].consumption = 4;
    for (unsigned seed = 1; seed < 41; ++seed) {
        PlatformRandom dice(seed);
        const auto normal = regular(seed);
        const auto plan = plan_ai_production_category(b, cfg, 1, game.bounds, ai_production_availability(b, cfg, 1),
                                                      AiProductionCategory::land, dice, seen, &ticket);
        check(!ticket && normal == std::pair{plan,dice.state()}, "Ordinary lottery got a second chance");
    }
    cfg.armies[1].consumption = 184;
"""),
    ]),
}


def write_overlay(source, target):
    target.mkdir(exist_ok=False)
    for name, (before,after,changes) in edits.items():
        text = (source/name).read_text("utf8")
        if sha256(text.encode()).hexdigest() != before:
            raise ValueError(name)
        lines = text.splitlines(True)
        for start,end,insert in reversed(changes):
            lines[start:end] = insert.splitlines(True)
        text = "".join(lines)
        if sha256(text.encode()).hexdigest() != after:
            raise ValueError("result "+name)
        dst = target/name
        dst.parent.mkdir(parents=True,exist_ok=True)
        dst.write_text(text,"utf8",newline="\n")


if __name__ == "__main__":
    write_overlay(*map(Path,sys.argv[1:]))
