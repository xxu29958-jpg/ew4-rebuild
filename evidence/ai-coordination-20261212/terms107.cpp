// Build with /Itests against each matching version. No game assets or live turns.
#define main unused_oep_suite
#include "oep_tactics_test.cpp"
#undef main
#include "rules/damage_formula.hpp"
#include <bit>
#include <fstream>

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    using namespace oep_detail;
    std::ofstream out(argv[1], std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    const auto word = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof v); };
    std::uint32_t state = 863907U;
    const auto pick = [&](int n) {
        state = state * 1664525U + 1013904223U;
        return static_cast<int>((state >> 8) % static_cast<unsigned>(n));
    };
    auto defs = make_defs();
    defs.construction_avoid[4] = {4};
    defs.items[1] = {11, 3, -1};
    defs.items[2] = {10, 2, 1};
    defs.items[3] = {4, 0, -1};
    defs.items[4] = {12, 0, -1};
    auto tb = make_board(4, 3, true);
    auto& b = tb.pos;
    ClusterContext ctx{};
    ctx.grid = b.grid;
    ctx.country = 0;
    ctx.defs = &defs;
    const CandidateDecision active(0, true);
    ctx.theater_rollout = CandidateDecision::active(0);
    auto& local = ctx.initial_state;
    local.tile_count = 2;
    local.friendly_count = local.enemy_count = 1;
    int counters = 0, covered = 0;
    for (int k = 0; k < 65536; ++k) {
        ctx.dynamic_battlefield = b.dynamic_battlefield = (k % 3) != 0;
        for (int i : {0, 1}) {
            const int id = i + 5;
            auto& a = defs.armies[i];
            a.category = static_cast<ArmyCategory>(pick(5));
            a.type = std::array{0, 6, 10, 12, 13, 14, 21}[pick(7)];
            a.grade = pick(3);
            a.weapon = pick(6);
            a.minimum_attack = pick(14);
            a.maximum_attack = pick(22);
            auto& t = b.tiles[id];
            t.construction.reset();
            if (pick(3)) t.construction = ConstructionSnapshot{std::array{0,3,4}[pick(3)],1,-1,false,0,0,100,100};
            t.terrain_id = pick(3);
            t.vegetation = pick(3);
            t.installation.reset();
            if (!t.construction && pick(2)) t.installation = pick(3);
            t.installation_durability = pick(101);
            t.unit = make_unit(b, defs, i, 1 + pick(160));
            auto& u = *t.unit;
            u.veteran_level = pick(8);
            u.morale = pick(5) - 3;
            u.equipment = static_cast<OrdnanceId>(pick(8));
            if (pick(4)) {
                auto& c = u.commander.emplace();
                c.definition_id = i;
                c.abilities.fill(pick(7));
                c.items = {1+pick(4), 1+pick(4)};
                c.active_skill_count = 4;
                auto& skills = defs.commanders[i].skills;
                for (int& s : skills) s = std::array{4,5,7,8,9,10,11,12,13,14,15,16,17,29,31,32}[pick(16)];
            }
            auto& tile = local.tiles[i];
            tile.world_tile = id;
            tile.terrain_id = static_cast<std::int8_t>(t.terrain_id);
            tile.vegetation = static_cast<std::int8_t>(t.vegetation);
            tile.construction_type = static_cast<std::int8_t>(t.construction ? t.construction->type : -1);
            tile.construction_level = t.construction ? 1 : 0;
            tile.installation = static_cast<std::int8_t>(t.installation.value_or(-1));
            tile.installation_durability = static_cast<std::int8_t>(t.installation_durability);
            tile.owner_side = tile.occupant_side = static_cast<std::int8_t>(1 + i);
            tile.occupant_slot = 0;
            auto& actor = i ? local.enemies[0] : local.friendlies[0];
            actor = make_sim_unit(b, defs, id, static_cast<std::int8_t>(i), u, i, !i, false);
            for (int x : {int(actor.min_attack), int(actor.max_attack), int(actor.ignores_terrain),
                          int(actor.has_steady_skill), sim_damage_roll_count(actor)}) word(x);
        }
        // Compare each path to itself across revisions. Predictions are not sampled damage.
        const auto& a = local.friendlies[0];
        const auto& z = local.enemies[0];
        word(sim_expected_one_way_damage(ctx, local, 0, 1, a, z, 1, 2, false));
        word(sim_expected_one_way_damage(ctx, local, 1, 0, z, a, 2, 1, true));
        const auto v = resolve_damage_exchange(b, defs, 5, 6);
        counters += v.counterattack_eligible;
        covered += v.attack.target_defense_reduction > 0;
        for (const auto& piece : {v.attacker, v.defender}) {
            const int n = damage_roll_count(piece);
            const auto flat = flat_modifiers(piece, n);
            word(n); word(flat.attack); word(flat.defense); word(piece.minimum_attack); word(piece.maximum_attack);
        }
        for (const auto& dir : {v.attack, v.counterattack}) {
            word(std::bit_cast<std::uint32_t>(dir.multiplier));
            word(std::bit_cast<std::uint32_t>(dir.target_defense_reduction));
        }
        BattleRandom random(static_cast<std::uint32_t>(k));
        const auto result = calculate_damage(v, random);
        word(v.counterattack_eligible);
        word(result.damage_to_defender); word(result.damage_to_attacker); word(static_cast<std::uint32_t>(random.state()));
        word(static_cast<std::uint32_t>(random.state() >> 32));
    }
    std::cout << counters << " " << covered << "\n";
    return 0;
} catch (const std::exception& exc) { std::cerr << exc.what() << '\n'; return 1; }
