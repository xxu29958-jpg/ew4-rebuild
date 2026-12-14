"""Generate an explanatory build for ordinary recruitment without consuming any additional draws."""
from pathlib import Path
import subprocess
import sys

dest = Path(sys.argv[1])
probe = r'''
            if (accepted && !navy && budget - strength >= 0) {
                const auto& place = *tile.construction;
                const auto funds = sector_funds(position, country_id, site_sector(position, id));
                auto catalog = definitions.construction_recruits.at(place.type).at(place.level - 1);
                if (city_remounts(country(),tile)) catalog.push_back({6,0});
                int placed=0, payable=0, fits=0, price=-1, min_upkeep=-1;
                for (auto listing:catalog) {
                    if (country().army_technology.at(listing.army_type)<0) continue;
                    for(int grade=listing.grade; grade>=0; --grade) {
                        const auto item=army_card(definitions,listing.army_type,grade);
                        if (!item||!can_place_card(position,definitions,country_id,*item,id)) continue;
                        ++placed;
                        const auto cost=card_cost(definitions,*item,&tile);
                        if(price<0||cost.money<price)price=cost.money;
                        if (!can_play_card(position,definitions,country_id,*item,id)) continue;
                        ++payable;
                        const auto& spec=definitions.cards.at(*item);
                        const auto* army=find_army(definitions,country().army_country_name,spec.army_type,spec.grade);
                        if(!army)throw std::logic_error("profile");
                        const int extra=definitions.armies.at(army->definition_index).consumption;
                        if(min_upkeep<0||extra<min_upkeep)min_upkeep=extra;
                        if(!food_limit || extra<=*food_limit) ++fits;
                    }
                }
                std::cerr<<"SITE\t"<<id<<'\t'<<(budget-strength)<<'\t'<<int(tile.unit.has_value())
                         <<'\t'<<place.type<<'\t'<<place.level<<'\t'<<place.population<<'\t'<<place.durability
                         <<'\t'<<funds.money<<'\t'<<funds.industry<<'\t'<<price<<'\t'<<placed
                         <<'\t'<<payable<<'\t'<<min_upkeep<<'\t'<<food_limit.value_or(-1)<<'\t'<<fits<<'\n';
            }
'''
file = "src/rules/ai_production_plan.cpp"
for arm, ref in (("base", "2cd995ae2316976ad10c5515a06770ffdd760124"), ("change", sys.argv[2])):
    src = (Path(file).read_text(encoding="utf8") if ref == "work" else
           subprocess.check_output(["git", "show", ref + ":" + file]).decode())
    mark = "            if (accepted && budget - strength > best)" if arm == "base" else "            if (!accepted || budget - strength <= best)"
    assert src.count(mark) == 1
    with (dest / ("sites-" + arm + ".cpp")).open("x", encoding="utf8", newline="\n") as out:
        out.write("#include <iostream>\n" + src.replace(mark, probe + mark))
