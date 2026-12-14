// Evaluate local votes and authoritative outcomes on deterministic three-country boards.
#define main original_oep_checks
#include "oep_tactics_test.cpp"
#undef main

int main() {
    using namespace ew4::rules;
    using namespace oep_detail;
    using enum DiplomaticStatus;
    const CandidateDecision active(0, true);
    const auto defs = make_defs();
    constexpr int left = 19, center = 20, right = 21, branch = 12;
    auto project = [&](const TestBoard& tb, bool hide = false) {
        const auto& b = tb.pos;
        auto vis = compute_theater_visibility(b, defs, 0);
        vis[right] = hide ? 0 : 1;
        vis[branch] = 1;
        const auto scan = scan_board_tactically(b, defs, 0, tb.bounds, vis, nullptr);
        const auto tiers = classify_unit_tiers_with_scan(b, defs, 0, tb.bounds, nullptr, vis, scan);
        ClusterContext ctx{};
        check(build_cluster_context(b, defs, 0, tb.bounds, nullptr, vis, scan, tiers, left, true, {}, ctx),
              "Three-country local projection");
        check(ctx.theater_rollout && ctx.passage.theater_diplomacy &&
              ctx.tile_map.find(left) >= 0 && ctx.tile_map.find(center) >= 0 &&
              (ctx.tile_map.find(right) < 0) == (tb.bounds.right == 5), "Local and external neighbor");
        return ctx;
    };
    auto initial = [&]() {
        auto tb = make_board(8, 5, true);
        auto& b = tb.pos;
        b.countries[2].relationship_group = 3;
        b.tiles[left].unit = make_unit(b, defs, 0, 100);
        b.tiles[center].unit = make_unit(b, defs, 0, 100);
        change_territory_owner(b, right, 2);
        return tb;
    };
    std::cout << "ctx " << sizeof(ClusterContext) << " state " << sizeof(LocalClusterState) << '\n';
    auto outcomes = [&](const TestBoard& tb, const ClusterContext& ctx) {
        const auto& s = ctx.initial_state;
        const auto from = ctx.tile_map.find(left), to = ctx.tile_map.find(center);
        const auto& us = s.friendlies[s.tiles[from].occupant_slot];
        const auto& them = s.enemies[s.tiles[to].occupant_slot];
        const auto predicted = std::pair{
            sim_expected_one_way_damage(ctx, s, from, to, us, them, 1, 2, false),
            sim_expected_one_way_damage(ctx, s, to, from, them, us, 2, 1, true)};
        const auto exchange = resolve_damage_exchange(tb.pos, defs, left, center);
        BattleRandom random(11);
        const auto paid = calculate_damage(exchange, random);
        return std::pair{predicted, std::pair{paid.damage_to_defender, paid.damage_to_attacker}};
    };
    int total=0, lines=0, deals=0, morale=0, hidden=0;
    for (int bound : {8,5}) {
        for (auto relation : {war, allied, neutral, military_access, truce}) {
            for (auto pair : {war, allied, neutral, military_access, truce}) {
                auto tb = initial();
                tb.bounds.right = bound;
                auto& b = tb.pos;
                b.diplomacy[{0,2}].status = relation;
                b.diplomacy[{1,2}].status = pair;
                for (int t : {center,branch,right}) {
                    b.tiles[t].installation = 0;
                    b.tiles[t].installation_durability = 100;
                }
                const auto ctx = project(tb);
                const auto tile = ctx.tile_map.find(center);
                const auto line = sim_is_connected_trench(ctx,ctx.initial_state,tile);
                const auto live = is_connected_trench_line(b,center);
                check(live == (pair==allied), "Reference land owners");
                const auto [planned,paid] = outcomes(tb,ctx);
                lines += line == live;
                deals += planned == paid;
                if (relation==war && pair==neutral)
                    std::cout << "bound " << bound << " line " << line << "/" << live << " dealt "
                              << planned.first << "/" << paid.first << '\n';
                if (relation!=allied) {
                    const auto blind=project(tb,true);
                    hidden += !sim_is_connected_trench(blind,blind.initial_state,blind.tile_map.find(center));
                }
                b.tiles[center].installation.reset();
                b.tiles[right].unit = make_unit(b, defs, 0, 100);
                const auto contest = project(tb);
                auto s = contest.initial_state;
                const auto k = contest.tile_map.find(center);
                sim_update_unit_morale_at(contest,s,k);
                const auto actual = has_opposed_enemies(b,center);
                check(actual==(pair==war),"Reference force affiliation");
                morale += s.enemies[s.tiles[k].occupant_slot].morale_situation == static_cast<int>(actual);
                ++total;
            }
        }
    }
    std::cout << "total " << total << " lines " << lines << " exchanges " << deals
              << " morale " << morale << " hidden " << hidden << "/40\n";
    auto tb = initial();
    auto& b = tb.pos;
    b.diplomacy[{0,2}].status = allied;
    b.diplomacy[{1,2}].status = military_access;
    for (int t : {left,center}) {
        change_territory_owner(b,t,2);
        set_guest_country(b,t,t==left?0:1);
        b.tiles[t].installation=0;
        b.tiles[t].installation_durability=100;
    }
    const auto [predicted,real] = outcomes(tb,project(tb));
    std::cout << "guests " << predicted.first << "/" << real.first << ' '
              << predicted.second << "/" << real.second << '\n';
    return 0;
}
