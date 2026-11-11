#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/commander_progression.hpp"
#include "runtime/new_game.hpp"
#include <bit>
#include <fstream>
#include <iostream>
using namespace ew4;
using namespace ew4::rules;
void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void reference_cases(const char *path) {
    std::ifstream in(path);
    std::string token;
    int version;
    in >> token >> version;
    require(token == "EW4-COMMANDER-GROWTH" && version == 1, "Growth observation header");
    int count = 0;
    while (in >> token && token == "CASE") {
        int kind, rank, xp, amount, s1, s2, i1, i2, f1, v1, f2, v2, changed, after, remainder;
        in >> kind >> rank >> xp >> amount >> s1 >> s2 >> i1 >> i2 >> f1 >> v1 >> f2 >> v2 >> changed >> after >>
            remainder;
        require(bool(in), "Truncated growth observation");
        CombatDefinitions d;
        d.commanders[42] = {{s1, s2, -1, -1}};
        d.items[0] = {f1, v1, -1};
        d.items[1] = {f2, v2, -1};
        CommanderSnapshot c{
            42, {}, s2 >= 0 ? 2 : s1 >= 0 ? 1 : 0, {i1, i2}, kind == 0 ? rank : 2, kind == 1 ? rank : 0, true};
        (kind == 0 ? c.rank_experience : c.nobility_experience) = xp;
        const bool result =
            kind == 0 ? award_commander_rank(c, d, amount) : award_commander_nobility(c, d, amount);
        require(result == (changed != 0) && (kind == 0 ? c.rank : c.nobility_rank) == after &&
                    (kind == 0 ? c.rank_experience : c.nobility_experience) == remainder,
                "Original growth output differs");
        ++count;
    }
    require(token == "RESCALE", "Missing original HP observation");
    int hp, max;
    in >> hp >> max;
    require(hp == 60 && max == 120, "Unexpected original rank HP conversion");
    in >> token;
    int retained, detached;
    in >> retained >> detached;
    require(token == "RELEASE" && retained == 1 && detached == 1, "Original HQ release changed progression");
    in >> token;
    require(token == "END" && count == 16, "Incomplete original cases");
    std::cout << count << " selected original progression cases, HP conversion and HQ release matched\n";
}
CombatDefinitions definitions() {
    CombatDefinitions d;
    d.armies = {{0, ArmyCategory::infantry, 0, 40, 40, 0, 1, 1, 100, 6, 0}};
    d.commanders[42] = {{-1, -1, -1, -1}};
    d.commander_profiles[42] = {0, 0, 0, {}, {-1, -1}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 1;
    d.construction_avoid[0] = {0};
    d.construction_avoid[4] = {0};
    return d;
}
runtime::GameState state(const CombatDefinitions &d) {
    runtime::GameState s;
    s.content_id = "hq-lifecycle-test/v1";
    s.position.grid = {4, 1};
    s.position.tiles.resize(4);
    s.position.countries[0] = {1, false, 0};
    s.position.countries[1] = {2, true, 0};
    s.position.countries[0].territory_order = {0};
    s.position.countries[1].territory_order = {1, 2, 3};
    for (int i = 0; i < 4; ++i) {
        auto &t = s.position.tiles[i];
        t.active = true;
        t.country = i == 0 ? 0 : 1;
        t.movement_cost = 1;
    }
    for (int id : {0, 3}) {
        auto &u = s.position.tiles[id].unit;
        u = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
        u->movement = 6;
        u->identity = allocate_unit_identity(s.position);
    }
    s.battle = {1, 1, 100, 0, {}};
    s.bounds = {0, 0, 4, 1};
    s.turn.current_country = 0;
    s.headquarters.commander_roster = {42};
    s.headquarters.reserve_commanders[42] = make_headquarters_commander(d, 42);
    require(attach_headquarters_commander(*s.position.tiles[0].unit, d, s.headquarters, 42),
            "HQ attachment failed");
    validate_commander_ownership(s.position, s.headquarters);
    return s;
}
void embedded() {
    auto d = definitions();
    auto s = state(d);
    auto &u = *s.position.tiles[0].unit;
    require(u.maximum_strength == 105 && u.strength == 105 && s.headquarters.reserve_commanders.empty(),
            "Attachment did not transfer sole ownership");
    u.commander->rank = 2;
    u.commander->rank_experience = 1198;
    u.maximum_strength = 125;
    u.strength = 63;
    require(credit_commander_attack(u, d, 1, 1) && u.commander->rank == 3 && u.commander->rank_experience == 0 &&
                u.maximum_strength == 120 && u.strength == 60,
            "Rank promotion did not preserve original decreasing HP tier/truncation");
    auto before = u;
    require(!credit_commander_attack(u, d, 100, 3) && u == before, "Multiplayer awarded HQ experience");
    u.commander->nobility_experience = 98;
    s.position.tiles[1].construction = ConstructionSnapshot{4, 1};
    s.position.tiles[2].construction = ConstructionSnapshot{0, 1};
    auto move = execute_movement(s.position, d, 0, 0, 2, s.battle, s.battle_random, s.platform_random, false, &s.headquarters);
    require(move.status == MovementStatus::applied && s.position.tiles[2].unit->commander->nobility_rank == 1 &&
                s.position.tiles[2].unit->commander->nobility_experience == 0,
            "Route plus destination capture experience differs");
    auto &general = *s.position.tiles[2].unit->commander;
    general.rank_experience = 31;
    s.position.tiles[3].unit->strength = 1;
    auto attack = execute_attack(s.position, d, {0, 2, 3, true}, s.battle, s.headquarters, s.battle_random,
                                 s.platform_random);
    require(attack.status == AttackStatus::applied && !s.position.tiles[3].unit, "HQ attack did not settle");
    const auto &survivor = *s.position.tiles[2].unit->commander;
    require(survivor.rank_experience == 31 + 2 * attack.main_damage.damage_to_defender &&
                survivor.nobility_experience == 1,
            "Attack/kill progression ordering differs");
    auto restored = persistence::decode_game_save(persistence::encode_game_save(s, 1, d), s.content_id, d).state;
    require(restored == s, "Deployed HQ save lost state");
    const auto saved_commander = survivor;
    auto death = apply_tile_damage(restored.position, d, {2, 10000, 1, -1, 1, true}, restored.battle,
                                   restored.battle_random, restored.platform_random, &restored.headquarters);
    require(death.died && !restored.position.tiles[2].unit &&
                restored.headquarters.reserve_commanders.at(42) == saved_commander,
            "Dead HQ commander lost progression or stayed attached");
    validate_commander_ownership(restored.position, restored.headquarters);
    require(persistence::decode_game_save(persistence::encode_game_save(restored, 2, d), s.content_id, d).state ==
                restored,
            "Reserve HQ save lost state");
    s = state(d);
    s.position.countries[0].survival_mode = 0;
    s.position.tiles[1].construction = ConstructionSnapshot{0, 1};
    // Eliminate country 0 through its last building, leaving the general alive elsewhere.
    s.position.tiles[1].country = 0;
    s.position.countries[0].territory_order.push_back(1);
    s.position.countries[1].territory_order = {2, 3};
    s.position.tiles[1].unit = s.position.tiles[3].unit;
    s.position.tiles[1].unit->identity = allocate_unit_identity(s.position);
    auto eliminated = apply_tile_damage(s.position, d, {1, 10000, 1, -1, 1, true}, s.battle, s.battle_random,
                                        s.platform_random, &s.headquarters);
    // A surviving building prevents elimination; remove it and explicitly use a unit-only victim.
    require(eliminated.died && s.position.tiles[0].unit, "Building survival changed");
    s.position.tiles[1].construction.reset();
    s.position.tiles[1].unit = s.position.tiles[3].unit;
    s.position.tiles[1].unit->identity = allocate_unit_identity(s.position);
    eliminated = apply_tile_damage(s.position, d, {1, 10000, 1, -1, 1, true}, s.battle, s.battle_random,
                                   s.platform_random, &s.headquarters);
    require(eliminated.died && !s.position.tiles[0].unit && s.headquarters.reserve_commanders.contains(42),
            "Country removal lost HQ reserve");
    validate_commander_ownership(s.position, s.headquarters);
    auto duplicate = state(d);
    duplicate.headquarters.reserve_commanders[42] = *duplicate.position.tiles[0].unit->commander;
    bool rejected = false;
    try {
        persistence::encode_game_save(duplicate, 1, d);
    } catch (const persistence::SaveError &) {
        rejected = true;
    }
    require(rejected, "Duplicate HQ state serialized");
    std::cout << "HQ deployment, promotion, route capture, attack, kill, death, country removal and save recovery "
                 "passed\n";
}
void scenario(const char *assets_path, const char *hq_path, const char *store_path) {
    namespace fs = std::filesystem;
    fs::path assets(assets_path);
    std::ifstream input(assets / "combat-catalog.txt");
    const auto catalog = content::read_combat_catalog(input);
    const auto &d = catalog.definitions;
    std::ifstream manifest(assets / "content-id.txt");
    std::string content;
    std::getline(manifest, content);
    auto s = runtime::new_game(reference::read_battle_data(tools::read_file(assets / "campaign1_01.btl"),
                                                           reference::PayloadKind::scenario),
                               reference::read_world_map(tools::read_file(assets / "europe.bin")), catalog,
                               content, 1, 0, 1729);
    const auto raw = tools::read_file(hq_path);
    require(raw.size() == 4976, "Frozen HQ sample size changed");
    const auto word = [&](std::size_t offset) {
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i)
            value |= std::to_integer<std::uint32_t>(raw.at(offset + i)) << (8 * i);
        return std::bit_cast<std::int32_t>(value);
    };
    require(word(0) == 0x45415359 && word(4) == 2, "Frozen HQ sample version changed");
    for (int slot = 0; slot < 12; ++slot) {
        const auto base = 3412 + slot * 60;
        const int id = word(base);
        if (id < 0)
            continue;
        auto c = make_headquarters_commander(d, id);
        c.rank = word(base + 4);
        c.nobility_rank = word(base + 8);
        c.rank_experience = word(base + 12);
        c.nobility_experience = word(base + 16);
        for (int i = 0; i < 7; ++i)
            c.abilities[i] = word(base + 20 + i * 4);
        c.training = word(base + 48);
        c.items = {word(base + 52), word(base + 56)};
        s.headquarters.commander_roster.push_back(id);
        s.headquarters.reserve_commanders[id] = c;
    }
    require(s.headquarters.commander_roster == std::vector<int>({118, 8, 183, 123, 130}),
            "Frozen five-general roster differs");
    while (s.turn.prompt != TurnPrompt::none)
        acknowledge_turn_prompt(s.position, d, s.battle, s.turn, s.battle_random);
    const int player = s.turn.current_country;
    int attacker = -1, target = -1;
    const auto original = s;
    for (int id : original.position.countries.at(player).territory_order) {
        const auto &unit = original.position.tiles[id].unit;
        if (!unit || unit->commander)
            continue;
        auto assigned = original;
        require(attach_headquarters_commander(*assigned.position.tiles[id].unit, d, assigned.headquarters, 118),
                "Hull deployment failed");
        auto targets = attack_targets(assigned.position, d, id);
        if (!targets.empty()) {
            s = std::move(assigned);
            attacker = id;
            target = targets.front();
            break;
        }
        if (assigned.position.tiles[id].unit->movement <= 0 || assigned.position.tiles[id].unit->morale == -3)
            continue;
        for (int destination : query_movement(assigned.position, d, id, {player, true, -1}).destinations) {
            if (destination == id || assigned.position.tiles[destination].unit)
                continue;
            auto candidate = assigned;
            auto move = execute_movement(candidate.position, d, player, id, destination, candidate.battle,
                                         candidate.battle_random, candidate.platform_random, false, &candidate.headquarters);
            require(move.status == MovementStatus::applied, "Legal real-scenario move rejected");
            targets = attack_targets(candidate.position, d, destination);
            if (!targets.empty()) {
                s = std::move(candidate);
                attacker = destination;
                target = targets.front();
                break;
            }
        }
        if (attacker >= 0)
            break;
    }
    require(attacker >= 0, "No legal opening attack for a free HQ unit");
    bool second = false;
    for (int id : s.position.countries.at(player).territory_order) {
        auto &unit = s.position.tiles[id].unit;
        if (unit && !unit->commander) {
            second = attach_headquarters_commander(*unit, d, s.headquarters, 8);
            break;
        }
    }
    require(second, "Blucher deployment failed");
    auto attack = execute_attack(s.position, d, {player, attacker, target, false}, s.battle, s.headquarters,
                                 s.battle_random, s.platform_random);
    require(attack.status == AttackStatus::applied && s.position.tiles[attacker].unit &&
                s.position.tiles[attacker].unit->commander->rank_experience > 0,
            "Toulon HQ attack did not grow");
    std::cout << "Toulon HQ attack " << attacker << " -> " << target << ", damage "
              << attack.main_damage.damage_to_defender << ", rank XP "
              << s.position.tiles[attacker].unit->commander->rank_experience << '\n';
    require(fs::create_directories(store_path), "Scenario store must be fresh");
    persistence::save_game(store_path, s, d, 0);
    auto resumed = persistence::load_game(store_path, content, d).saved->state;
    require(s == resumed, "Real scenario HQ save mismatch");
    for (auto *game : {&s, &resumed}) {
        advance_battle_turn(game->position, d, game->battle, game->turn, game->battle_random);
        int ticks = 0;
        while (!game->battle.player_won && game->position.countries.at(game->turn.current_country).ai_controlled) {
            require(++ticks < 10000, "Scenario AI did not finish");
            if (game->turn.prompt != TurnPrompt::none)
                acknowledge_turn_prompt(game->position, d, game->battle, game->turn, game->battle_random);
            else if (game->ai.submitted)
                settle_ai_command(game->position, d, game->battle, game->turn, game->headquarters, game->ai,
                                  game->battle_random, game->platform_random);
            else
                advance_ai_tick(game->position, d, game->battle, game->turn, game->headquarters, game->ai,
                                game->bounds, game->battle_random, game->platform_random, false);
        }
    }
    require(s == resumed && s.battle.round == 2, "Saved HQ scenario diverged through enemy turns");
    persistence::save_game(store_path, resumed, d, 1);
    std::cout << "Frozen five-general records: two deployed, real Toulon move/attack, save/resume and enemy "
                 "turns matched at round 2\n";
}
int main(int argc, char **argv) {
    try {
        if (argc == 1)
            embedded();
        else if (argc == 3 && std::string(argv[1]) == "--reference")
            reference_cases(argv[2]);
        else if (argc == 4)
            scenario(argv[1], argv[2], argv[3]);
        else
            throw std::runtime_error("Arguments");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
