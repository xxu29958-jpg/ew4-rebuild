"""Create a private, disposable copy of the specified production source with draw logging.
Run from the checkout. The actual planner still consumes its original draws once each.
"""
from pathlib import Path
import subprocess
import sys

base = Path(sys.argv[1])
for arm, commit in (("before", "5444a3bcf0a2f3a40ee541cfbcfa3592e546a457"),
                    ("after", "2cd995ae2316976ad10c5515a06770ffdd760124")):
    src = subprocess.check_output(["git", "show", commit + ":src/rules/ai_production_plan.cpp"]).decode()
    changes = [
        ("                if (!ok) continue;", r"""
                if (!ok) continue;
                const auto& probe = definitions.cards.at(*card);
                const auto* army = find_army(definitions, country().army_country_name, probe.army_type, probe.grade);
                if (!army) throw std::runtime_error("no profile");
                std::cerr<<"PRICE\t"<<target<<'\t'<<*card<<'\t'
                         <<definitions.armies.at(army->definition_index).consumption<<'\n';"""),
        ("                ++affordable;", """                const auto count = candidates.size();
                ++affordable;"""),
        ("candidates.push_back(*card);", r"""candidates.push_back(*card);
                std::cerr<<"KEEP\t"<<*card<<'\t'<<affordable<<'\t'<<(candidates.size()>count)<<'\n';"""),
        ("        const int card = candidates.at(random.draw(static_cast<int>(candidates.size()) * 20) / 20);",
         r"""        const auto index = random.draw(static_cast<int>(candidates.size()) * 20) / 20;
        const int card = candidates.at(index);
        std::cerr<<"PICK\t"<<target<<'\t'<<candidates.size()<<'\t'<<index<<'\t'<<card<<'\n';"""),
    ]
    for a, b in changes:
        assert src.count(a) == 1, a
        src = src.replace(a, b)
    with (base / ("draw-" + arm + ".cpp")).open("x", encoding="utf8", newline="\n") as f:
        f.write("#include <iostream>\n" + src)
