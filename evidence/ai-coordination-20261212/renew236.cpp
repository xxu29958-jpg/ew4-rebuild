// Isolated diagnostics. Modes: joint = settle each recruit AND its
// replacement basket on separate copies. scan = locate live starts, no
// action or scheduler call. Neither advances a terminal state.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_food_renewal.hpp"
#include "rules/ai_plan.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
std::string read_text(const fs::path& p) {
    const auto bytes = tools::read_file(p);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
void check(bool b, const char* why) {
    if (!b) throw std::runtime_error(why);
}
template<class... T> void row(const std::string& kind, T... args) {
    std::cout << kind;
    ((std::cout << '\t' << args), ...);
    std::cout << '\n';
}

void diagnose(const runtime::GameState& g, const CombatDefinitions& defs,
              const std::string& name, int seat, bool joint) {
    const auto& b = g.position;
    const auto& n = b.countries.at(seat);
    if (n.territory_order.empty() || !n.ai_controlled) return;
    const CandidateDecision scope(seat, true);
    check(scope.active(seat) && defs.ai_ablation.operator_trial.effective(seat) == 3, "G/U");
    const auto inc = country_income(b, defs, seat);
    const int use = country_food_consumption(b, defs, seat);
    const auto stock = n.resources;
    const int estimate = ai_food_markets(b, seat).import_capacity();
    if (!joint && (!estimate || use <= inc.food)) return;
    const FoodRenewal available(b, seat, inc, use);
    const auto base = available.assess(-1, 0, 0);
    int legal = 0, expanded = 0, replaced = 0;
    std::uint64_t work = base.bill.comparisons;
    for (int cell : n.territory_order) {
        if (!has_recruitment_space(b.tiles.at(cell))) continue;
        const int sec = site_sector(b, cell);
        for (auto& [id, card] : defs.cards) {
            if (card.kind != CardKind::recruit) continue;
            const auto q = quote_recruit(b, defs, seat, id, cell);
            if (!q) continue;
            const auto now = available.assess(sec, q->price.money, q->upkeep);
            work += now.bill.comparisons;
            ++legal;
            if (now.funded()) {
                ++replaced;
                expanded += now.closed.replacement > estimate;
            }
            if (!joint) continue;
            int charges = 0, cost = 0, first = -1, first_card = -1, delivered = 0;
            const int need = now.closed.replacement;
            const bool headroom = need <= resource_cap - stock.food;
            if (now.funded() && headroom) {
                auto trial = b;
                const auto r = execute_card_purchase(trial, defs, seat, id, cell);
                check(r.purchased && r.recruited && r.cost == q->price, "recruit");
                const int draw = country_food_consumption(trial, defs, seat);
                const auto rate = country_income(trial, defs, seat);
                check(draw == use + q->upkeep && rate == inc, "projection");
                while (delivered < need) {
                    auto next = FoodRenewal(trial, seat, rate, draw).first_purchase(need - delivered);
                    check(next.has_value(), "missing basket");
                    const auto [market, offer] = *next;
                    if (!charges) { first = market; first_card = offer; }
                    int sector = site_sector(trial, market);
                    auto before = sector_funds(trial, seat, sector);
                    auto price = quote_trade(trial, seat, market, offer);
                    check(execute_trade(trial, seat, market, g.battle.game_mode, offer), "failed exchange");
                    auto after = sector_funds(trial, seat, sector);
                    check(before.money - after.money == price.cost.money && after.food > before.food, "settlement");
                    ++charges;
                    cost += price.cost.money;
                    delivered += after.food - before.food;
                }
                check(cost == now.bill.cost && charges == now.bill.operations &&
                      stock.money - trial.countries.at(seat).resources.money == q->price.money + cost, "ledger");
            }
            row("Q", name, seat, cell, id, sec, q->price.money, q->price.industry, q->upkeep,
                need, now.closed.paid, now.funded(), now.bill.cost, now.bill.operations, headroom,
                first, first_card, charges, cost, delivered, now.bill.comparisons);
        }
    }
    row("C", name, seat, n.name, g.battle.round, g.battle.player_won.has_value(),
        inc.money, inc.food, use, stock.money, stock.food, estimate, legal, replaced, expanded, work);
    if (joint) {
        const auto front = front_recruitment(b, defs, seat, n.front);
        row("P", name, seat, "front", front ? front->source : -1, front ? front->card : -1);
        const auto avail = ai_production_availability(b, defs, seat);
        for (auto k : {AiProductionCategory::land, AiProductionCategory::navy}) {
            auto dice = g.platform_random;
            const auto p = plan_ai_production_category(b, defs, seat, g.bounds, avail, k, dice);
            row("P", name, seat, k == AiProductionCategory::land ? "land" : "navy",
                p ? p->source : -1, p ? p->card : -1);
        }
    }
}
} // namespace
int main(int argc, char** argv) try {
    check(argc == 4, "assets list scan|joint");
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(assets/"content-id.txt");
    std::ifstream files(argv[2]);
    std::string mode = argv[3], name, path;
    int seat;
    check(mode == "scan" || mode == "joint", "mode");
    while (files >> name >> seat) {
        check(bool(std::getline(files >> std::ws, path)), "save name");
        const auto bytes = tools::read_file(path);
        const auto saved = persistence::decode_game_save(bytes, id, defs);
        const auto& g = saved.state;
        const auto& b = g.position;
        const bool active = candidate_theater_policy(b, g.battle, AiPolicy::enhanced);
        const auto normalized = persistence::encode_game_save(g, saved.generation, defs, saved.viewport);
        if (normalized != bytes) {
            check(mode == "scan" && persistence::decode_game_save(normalized, id, defs).state == g,
                  "noncanonical or unstable save");
            row("X", name, saved.format_version, g.battle.round, g.battle.player_won.has_value(),
                bytes.size(), normalized.size(), bytes == tools::read_file(path));
            continue;
        }
        row("I", name, saved.format_version, g.battle.round, g.turn.current_country, active,
            g.battle.player_won.has_value(), g.turn.prompt == TurnPrompt::round_notice,
            !!g.ai.submitted, !!g.ai.followup, b.delegated_turn);
        if (mode == "joint") {
            check(active && seat >= 0, "wrong sample");
            diagnose(g, defs, name, seat, true);
        } else if (active && !g.battle.player_won) {
            for (const auto& [c, n] : b.countries) diagnose(g, defs, name, c, false);
        }
        check(persistence::encode_game_save(g, saved.generation, defs, saved.viewport) == bytes, "source changed");
    }
    check(files.eof(), "list");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
