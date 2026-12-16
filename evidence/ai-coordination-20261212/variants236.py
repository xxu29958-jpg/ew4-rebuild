"""Recreate rejected research variants in a new, separate directory.

Use sources at the revision introducing this script. The public evidence
changes only the named files. No in-place updates or game execution.
"""
from hashlib import sha256
from pathlib import Path
import sys

pieces = [
    (2, 2, r"""#include "rules/ai_food_renewal.hpp"
"""),
    (70, 70, r"""    if (market && CandidateDecision::active(country) && board.city_industry) {
        // Keep the decision to buy, but obtain the first charge of a
        // jointly affordable basket. Recheck the rest on the next call.
        const FoodRenewal available(board, country, {}, upkeep);
        if (const auto first = available.first_purchase(deficit)) {
            const auto [id, offer] = *first;
            return AiPlan{offer, id, id, id, AiPlanKind::trade};
        }
    }
"""),
    (229, 231, r"""    const auto income = country_income(board, defs, country);
    const int food_inc = income.food;
    const int next_food = CandidateDecision::active(country)
        ? adjust_resource_balance(nation.resources.food, food_inc) : nation.resources.food + food_inc;
"""),
    (235, 235, r"""    std::optional<FoodRenewal> renewal;
"""),
    (421, 422, r"""                if (!CandidateDecision::active(country)) continue;
                if (!renewal) renewal.emplace(board, country, income, upkeep);
                if (!renewal->assess(sec, offer->price.money, u_cons).funded()) continue;
"""),
    (1, 1, r"""#include "rules/ai_candidate.hpp"
"""),
    (13, 13, r"""        if (position.city_industry && CandidateDecision::active(country) &&
            !commands_site(position, country, id)) continue;
"""),
    (4, 4, r"""#include "rules/ai_food_renewal.hpp"
"""),
    (271, 272, r"""    struct FoodGate {
        std::optional<int> food_limit;
        bool ordinary = true;
        const FoodRenewal* funded = nullptr;

        bool allows(int sector, int price, int upkeep, bool subject_to_move = false) const {
            if (ordinary && (!food_limit || upkeep <= *food_limit)) return true;
            // Do not reuse the old quote or the old commander's contribution
            // across an unexecuted relocation in the separate step-aside trial.
            return funded && !subject_to_move && funded->assess(sector, price, upkeep).funded();
        }
    };
    bool deferred_recruit_available(int target, int card, const FoodGate& gate) const {
"""),
    (282, 283, r"""        if (!gate.food_limit) return true;
"""),
    (285, 286, r"""        return profile && gate.allows(site_sector(position, target), price->money,
                                      definitions.armies.at(profile->definition_index).consumption, tile.unit.has_value());
"""),
    (287, 288, r"""    std::vector<RecruitOption> recruit_options(int target, bool navy, const FoodGate& gate,
"""),
    (303, 305, r"""                    if (!offer || !gate.allows(site_sector(position, target), offer->price.money, offer->upkeep)) continue;
                } else if (!deferred_recruit_available(target, *card, gate)) continue;
"""),
    (377, 378, r"""        FoodGate gate;
"""),
    (384, 385, r"""            group.offers = planner.recruit_options(group.target, navy, gate, true);
"""),
    (388, 389, r"""            if (!immediate) group.offers = planner.recruit_options(group.target, navy, gate, false);
"""),
    (403, 405, r"""        const auto income = country_income(position, definitions, country_id);
        const int balance = income.food - consumption;
"""),
    (406, 407, r"""        const int stock = country().resources.food;
        FoodGate gate{};
        std::optional<FoodRenewal> renewal;
"""),
    (410, 413, r"""            if (!imports && income.food == 0) {
                if (stock < 3 * std::max(1, consumption)) return {};
"""),
    (415, 423, r"""                const auto fits = [room](const ArmyDefinition& army) {
                    return army.category != ArmyCategory::fort && army.consumption <= room;
                };
                gate.ordinary = room >= legacy_estimate || (exact && room >= 0 &&
                    std::any_of(definitions.armies.begin(), definitions.armies.end(), fits));
                if (exact) gate.food_limit = room;
                if (exact && imports && (balance < 0 ||
                    std::any_of(definitions.armies.begin(), definitions.armies.end(), [room](const auto& a) {
                        return a.category != ArmyCategory::fort && a.consumption > room;
                    }))) {
                    renewal.emplace(position, country_id, income, consumption);
                    // A necessary check before site screening. Actual prices,
                    // payer and incremental upkeep are checked per option.
                    if (balance >= 0 || renewal->assess(-1, 0, 0).funded()) gate.funded = &*renewal;
"""),
    (424, 425, r"""                if (!gate.ordinary && !gate.funded) return {};
"""),
    (428, 432, r"""        // The same draw covers both scenarios. Imported food is never
        // added to the stock. Only a verified replacement case can use
        // the break-even balance, with no surplus credited for rounding.
        // If the original screen would have stopped, an unsuccessful
        // extra comparison must leave exactly its planning stream.
        auto fallback = random;
        const int roll = random.draw(100);
        if (gate.ordinary) fallback = random;
        gate.ordinary = gate.ordinary && policy.admit(policy.score(balance, stock, consumption), roll);
        if (gate.funded && !policy.admit(policy.score(0, stock, consumption), roll)) gate.funded = nullptr;
        Recruitment offers{*this, navy, gate, exact && !step_aside()};
        std::optional<AiPlan> plan;
        if (gate.ordinary || gate.funded) plan = search::select_group(offers, random);
        if (!plan && !gate.ordinary) random = fallback;
        return plan;
"""),
]

variants = {
    "buy": {
        "ai_front_economy.cpp": [
            "b301fd1173b6f885bd869baee67bfccd10841bc687a729196d0feb2d6b7c01f9",
            "7a83b51eafb1c8adde77332ab41b0da363952a9964627fadeccabc9761e3548e",
            [
                0,
                1
            ]
        ],
        "ai_production.cpp": [
            "a4ae5df9bfb0329455a6ba873c6df1bb75bb34710a52495f239dd7b890ecd951",
            "a4ae5df9bfb0329455a6ba873c6df1bb75bb34710a52495f239dd7b890ecd951",
            []
        ],
        "ai_production_plan.cpp": [
            "737e7466ecf1921e38b2e541a8d2562ae240a610916521fd37d10e64152750d6",
            "737e7466ecf1921e38b2e541a8d2562ae240a610916521fd37d10e64152750d6",
            []
        ]
    },
    "admit": {
        "ai_front_economy.cpp": [
            "b301fd1173b6f885bd869baee67bfccd10841bc687a729196d0feb2d6b7c01f9",
            "26fc2e4db1418c2aed941d24bf4b053e94f1ee3e2ab1964ef48b68577b5dd06b",
            [
                0,
                2,
                3,
                4
            ]
        ],
        "ai_production.cpp": [
            "a4ae5df9bfb0329455a6ba873c6df1bb75bb34710a52495f239dd7b890ecd951",
            "ef22c7a5946d255e30cbcd24921be9d2128a6045d6619ca55e8e83612aa4fff7",
            [
                5,
                6
            ]
        ],
        "ai_production_plan.cpp": [
            "737e7466ecf1921e38b2e541a8d2562ae240a610916521fd37d10e64152750d6",
            "70c81e4072de8544204776dfad8f63c1226c2a11c978953a7957dc1aa6df81b3",
            [
                7,
                8,
                9,
                10,
                11,
                12,
                13,
                14,
                15,
                16,
                17,
                18,
                19,
                20,
                21
            ]
        ]
    },
    "full": {
        "ai_front_economy.cpp": [
            "b301fd1173b6f885bd869baee67bfccd10841bc687a729196d0feb2d6b7c01f9",
            "8c66c62a17caedec72353cff3c136284763653f561ac41b57126ac7976d2666c",
            [
                0,
                1,
                2,
                3,
                4
            ]
        ],
        "ai_production.cpp": [
            "a4ae5df9bfb0329455a6ba873c6df1bb75bb34710a52495f239dd7b890ecd951",
            "ef22c7a5946d255e30cbcd24921be9d2128a6045d6619ca55e8e83612aa4fff7",
            [
                5,
                6
            ]
        ],
        "ai_production_plan.cpp": [
            "737e7466ecf1921e38b2e541a8d2562ae240a610916521fd37d10e64152750d6",
            "70c81e4072de8544204776dfad8f63c1226c2a11c978953a7957dc1aa6df81b3",
            [
                7,
                8,
                9,
                10,
                11,
                12,
                13,
                14,
                15,
                16,
                17,
                18,
                19,
                20,
                21
            ]
        ]
    }
}


def main(source, destination):
    destination.mkdir(exist_ok=False)
    for tag, files in variants.items():
        sub = destination/tag
        sub.mkdir()
        for name, (before, after, which) in files.items():
            data = (source/"src"/"rules"/name).read_text("utf8")
            if sha256(data.encode()).hexdigest() != before:
                raise ValueError(name)
            lines = data.splitlines(True)
            for i in reversed(which):
                first, last, replacement = pieces[i]
                lines[first:last] = replacement.splitlines(True)
            data = "".join(lines)
            if sha256(data.encode()).hexdigest() != after:
                raise ValueError(tag)
            (sub/name).write_text(data, encoding="utf8", newline="\n")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
