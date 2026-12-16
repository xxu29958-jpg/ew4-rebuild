#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_service.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
std::string read_text(const fs::path& p) {
    const auto data = tools::read_file(p);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}
void check(bool x) { if (!x) throw std::logic_error("counterfactual invariant"); }

template<class... T> void row(const char* label,T... x) {
    std::cout << label;
    ((std::cout << '\t' << x), ...);
    std::cout << '\n';
}
std::map<std::string_view,std::int64_t> events;
} // namespace

// This is a conditional opportunity check. It cannot say that the regular
// program passed, the authority came up, or the visible situation lasted.
int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(assets/"content-id.txt");
    operator_counter = [](int, std::string_view k, std::int64_t n){ events[k] += n; };
    std::string name,path;
    while (std::cin >> name) {
        check(bool(std::getline(std::cin >> std::ws,path)));
        const auto bytes = tools::read_file(path);
        const auto saved = persistence::decode_game_save(bytes,id,defs);
        const auto& g = saved.state;
        const auto& b = g.position;
        check(candidate_theater_policy(b,g.battle,AiPolicy::enhanced));
        int human = -1;
        for (const auto& [seat,n] : b.countries) if (!n.ai_controlled) {
            check(human < 0);
            human = seat;
        }
        check(human >= 0);
        row("I",name,human,g.battle.round,int(g.battle.player_won.has_value()),g.turn.current_country);
        for (const auto& [seat,n] : b.countries) {
            if (!n.ai_controlled || n.territory_order.empty() ||
                country_food_consumption(b,defs,seat) <= country_income(b,defs,seat).food) continue;
            const CandidateDecision trial(seat,true);
            check(trial.active(seat) && defs.ai_ablation.operator_trial.effective(seat) == 3);
            const auto vis = compute_theater_visibility(b,defs,seat);
            events.clear();
            const auto p = service::evaluate(b,defs,seat,g.battle.round,n.front,vis);
            if (p) {
                check(commands_site(b,seat,p->source) && p->kind == AiPlanKind::card);
                auto copy = b;
                const auto due = quote_recruit(b,defs,seat,p->card,p->source);
                check(due.has_value());
                const auto paid = execute_card_purchase(copy,defs,seat,p->card,p->source);
                check(paid.purchased && paid.recruited && paid.cost == due->price);
                const auto& u = *copy.tiles[p->source].unit;
                check(u.attack_blocked && !u.movement);
                check(country_food_consumption(copy,defs,seat) ==
                      country_food_consumption(b,defs,seat)+due->upkeep);
            }
            row("Q",name,seat,events["replacement_jobs"],events["replacement_payable"],
                events["replacement_service"],p ? p->source : -1,p ? p->card : -1,
                p ? events["meter_service_target"] : -1,events["meter_service_charge"],
                events["meter_service_margin"],events["replacement_graph"]);
        }
        check(persistence::encode_game_save(g,saved.generation,defs,saved.viewport) == bytes);
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
