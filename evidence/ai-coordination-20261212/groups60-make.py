"""Create temporary instrumentation in an empty directory. Run at the repository root."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1])
baseline = "0be77764f45b521eb0100ed61af5fe021a177314"
current = sys.argv[2]


def load(path, ref):
    if ref == "work":
        return Path(path).read_text(encoding="utf8")
    return subprocess.check_output(["git", "show", ref + ":" + path]).decode()


def inject(text, mark, insertion):
    assert text.count(mark) == 1, mark
    return text.replace(mark, insertion + mark)


def write(name, text):
    with (out / name).open("x", encoding="utf8", newline="\n") as dst:
        dst.write(text)


production = r'''
        std::cerr << "site\t" << navy << '\t' << target << '\t' << tile.unit.has_value()
                  << '\t' << food_limit.value_or(-1);
        for (const auto& item : options) std::cerr << '\t' << item.card << ':' << item.rank;
        std::cerr << '\n';
'''

scored = r'''
            std::cerr << "rank\t" << tile << '\t' << card << '\t' << score << '\t' << PRICE.money
                      << '\t' << PRICE.industry << '\t' << UPKEEP << '\n';
'''

sector = r'''
        const auto front = front_recruitment(b, d, seat, c.front);
        std::cerr << "front";
        if (front) {
            const int site = front->intermediate;
            auto trial = b;
            const auto result = execute_card_purchase(trial, d, seat, front->card, site);
            require(front->kind == AiPlanKind::card && can_play_card(b, d, seat, front->card, site)
                    && result.recruited && result.purchased, "invalid front offer");
            std::cerr << '\t' << site << '\t' << front->card << '\t' << result.cost.money
                      << '\t' << result.cost.industry << '\t' << (country_food_consumption(trial, d, seat) - x.upkeep);
        }
        std::cerr << '\n';
'''

for tag, ref in (("before", baseline), ("after", current)):
    planner = load("src/rules/ai_production_plan.cpp", ref)
    economy = load("src/rules/ai_front_economy.cpp", ref)
    write(tag + "-sites.cpp", "#include <iostream>\n" + inject(planner, "        return options;", production))
    fields = ("price", "defs.armies.at(profile->definition_index).consumption") if tag == "before" else ("offer->price", "offer->upkeep")
    observe = scored.replace("PRICE", fields[0]).replace("UPKEEP", fields[1])
    key = "            if (score > best) {\n                best = score;\n                plan = AiPlan{card, tile, tile, tile, AiPlanKind::card};"
    write(tag + "-front.cpp", "#include <iostream>\n" + inject(economy, key, observe))

driver = load("evidence/ai-coordination-20261212/rations58.cpp", baseline)
write("groups.cpp", inject(driver, '        require(streams(w)==pre && w==original.state,', sector))
