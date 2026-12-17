#include "content/combat_catalog.hpp"
#include "rules/ai_execution.hpp"
#include "rules/theater_sector_key.hpp"
#include "tactical_sight_fixture.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace ew4::rules;
void require(bool condition, const std::string &label) {
    if (!condition)
        throw std::runtime_error(label);
}
void sector_stream() {
    belief_detail::SectorMapFold account;
    std::vector<std::uint8_t> region(32400, 1);
    const auto verify = [&](std::uint64_t prefix, const auto& values) {
        auto expected = prefix;
        for (std::uint64_t code : values)
            expected ^= code + UINT64_C(0x9e3779b97f4a7c15) + (expected << 6) + (expected >> 2);
        require(account.append(prefix, values) == expected, "Cached geographic input changed the key");
    };
    verify(0, region);
    verify(0, region);
    verify(1, region);
    auto copy = region;
    verify(1, copy);
    for (auto i : {0u, 191u, 16198u, 32399u}) {
        copy[i] = 255;
        verify(1, copy);
        verify(1, region);
    }
    verify(UINT64_MAX, region);
    std::vector<std::uint8_t> cells;
    for (std::uint64_t i = 0; i < 256; ++i) {
        verify(i, cells);
        cells.push_back(static_cast<std::uint8_t>(i));
        verify(i, cells);
        verify(i/2, cells);
    }
    cells.clear();
    verify(127, cells);
    verify(127, region);
}

template <class T> T read(std::istream &in) {
    T value;
    if (!(in >> value))
        throw std::runtime_error("Truncated AI observations");
    return value;
}
int n(std::istream &in) { return read<int>(in); }
void expect(std::istream &in, const char *word) {
    require(read<std::string>(in) == word, std::string("Expected ") + word);
}
template <class A, class B> void eq(A a, B b, const std::string &label) {
    if (a != b)
        throw std::runtime_error(label + ": " + std::to_string(a) + " != " + std::to_string(b));
}
struct Frame {
    CombatSnapshot position{{7, 7}, std::vector<CombatTileSnapshot>(49), {}};
    BattleRulesContext battle{1, 2, 999, 1, {}};
    BattleTurnCursor cursor{0};
    AiExecutionState execution;
    std::uint64_t random = 0;
    struct CountryCommand {
        int kind, card, source, target, offer;
        bool busy;
    };
    std::array<CountryCommand, 2> commands{};
};
Frame frame(std::istream &in, const char *label) {
    expect(in, label);
    Frame out;
    out.random = read<std::uint64_t>(in);
    out.cursor.current_country = n(in);
    out.battle.round = n(in);
    const int ended = n(in), won = n(in);
    if (ended)
        out.battle.player_won = won != 0;
    const int kind = n(in), card = n(in), source = n(in), target = n(in), expected = n(in);
    if (kind)
        out.execution.followup = AiFollowup{static_cast<AiCommandKind>(kind), card, source, target,
                                            static_cast<std::uint64_t>(expected)};
    for (int c = 0; c < 2; ++c) {
        expect(in, "C");
        eq(n(in), c, "country ordinal");
        CombatCountrySnapshot country{};
        country.relationship_group = n(in);
        country.ai_controlled = n(in) != 0;
        country.last_command_instant = n(in) != 0;
        auto &command = out.commands[c];
        command.kind = n(in);
        command.card = n(in);
        command.source = n(in);
        command.target = n(in);
        command.offer = n(in);
        command.busy = n(in) != 0;
        country.turn_started = n(in) != 0;
        country.morale_pressure = n(in);
        country.resources = {n(in), n(in), n(in)};
        country.army_technology.fill(-1);
        expect(in, "ORDER");
        for (int id = n(in); id != -1; id = n(in))
            country.territory_order.push_back(id);
        out.position.countries.emplace(c, country);
        if (command.busy && country.ai_controlled &&
            (command.kind == 1 || command.kind == 3 || command.kind == 4 || command.kind == 9))
            out.execution.submitted = AiCommand{static_cast<AiCommandKind>(command.kind),
                                                c,
                                                command.card,
                                                command.source,
                                                command.target,
                                                command.offer,
                                                false};
    }
    for (int i = 0; i < 49; ++i) {
        expect(in, "T");
        eq(n(in), i, "tile ordinal");
        const int owner = n(in), identity = n(in);
        auto &tile = out.position.tiles[i];
        tile.active = true;
        tile.movement_cost = 2;
        if (owner >= 0)
            tile.country = owner;
        if (identity) {
            CombatUnitSnapshot unit{};
            unit.identity = identity;
            unit.strength = n(in);
            unit.maximum_strength = n(in);
            unit.movement = n(in);
            unit.veteran_level = n(in);
            unit.damage_experience = n(in);
            unit.base_morale = n(in);
            unit.morale_duration = n(in);
            unit.morale = n(in);
            unit.morale_situation = n(in);
            unit.fire = n(in);
            unit.fort_cooldown = n(in);
            unit.behavior = n(in);
            unit.transported = n(in) != 0;
            unit.attack_blocked = n(in) != 0;
            unit.recovery_requested = n(in) != 0;
            unit.attack_available_cached = n(in) != 0;
            tile.unit = unit;
        }
    }
    out.position.next_unit_identity = 50;
    return out;
}
void same(const Frame &expected, const CombatSnapshot &position, const BattleRulesContext &battle,
          const BattleTurnCursor &cursor, const AiExecutionState &execution, const BattleRandom &rng) {
    eq(rng.state(), expected.random, "battle RNG");
    eq(cursor.current_country, expected.cursor.current_country, "current country");
    eq(battle.round, expected.battle.round, "round");
    require(battle.player_won == expected.battle.player_won, "Battle result");
    require(execution.followup.has_value() == expected.execution.followup.has_value(), "Followup presence");
    if (execution.followup) {
        const auto &a = *execution.followup;
        const auto &b = *expected.execution.followup;
        eq(static_cast<int>(a.kind), static_cast<int>(b.kind), "Followup kind");
        if (a.kind == AiCommandKind::card)
            eq(a.card, b.card, "Followup card");
        eq(a.source, b.source, "Followup source");
        eq(a.target, b.target, "Followup target");
        eq(a.expected_unit, b.expected_unit, "Remembered identity");
    }
    require(execution.submitted.has_value() == expected.execution.submitted.has_value(),
            "Submitted command presence");
    if (execution.submitted) {
        const auto &a = *execution.submitted;
        const auto &b = *expected.execution.submitted;
        eq(static_cast<int>(a.kind), static_cast<int>(b.kind), "Command kind");
        eq(a.country, b.country, "Command country");
        eq(a.source, b.source, "Command source");
        eq(a.target, b.target, "Command target");
        if (a.kind == AiCommandKind::card)
            eq(a.card, b.card, "Command card");
    }
    for (int c = 0; c < 2; ++c) {
        const auto &a = position.countries.at(c);
        const auto &b = expected.position.countries.at(c);
        require(a.territory_order == b.territory_order, "Ordered ownership");
        eq(a.relationship_group, b.relationship_group, "Group");
        eq(a.last_command_instant, b.last_command_instant, "Instant flag");
        eq(a.turn_started, b.turn_started, "Country started");
        eq(a.morale_pressure, b.morale_pressure, "Food pressure");
        eq(a.resources.money, b.resources.money, "Money");
        eq(a.resources.industry, b.resources.industry, "Industry");
        eq(a.resources.food, b.resources.food, "Food");
    }
    for (int i = 0; i < 49; ++i) {
        const auto &a = position.tiles[i];
        const auto &b = expected.position.tiles[i];
        require(a.country == b.country, "Tile ownership");
        require(a.unit.has_value() == b.unit.has_value(), "Tile occupant");
        if (!a.unit)
            continue;
        const auto &x = *a.unit;
        const auto &y = *b.unit;
        const auto label = [&](const char *field) {
            return std::string("Tile ") + std::to_string(i) + " " + field;
        };
        eq(x.identity, y.identity, label("identity"));
        eq(x.strength, y.strength, label("HP"));
        eq(x.maximum_strength, y.maximum_strength, label("max"));
        eq(x.movement, y.movement, label("movement"));
        eq(x.veteran_level, y.veteran_level, label("veteran"));
        eq(x.damage_experience, y.damage_experience, label("experience"));
        eq(x.base_morale, y.base_morale, label("base morale"));
        eq(x.morale_duration, y.morale_duration, label("duration"));
        eq(x.morale, y.morale, label("morale"));
        eq(x.morale_situation, y.morale_situation, label("situation"));
        eq(x.fire, y.fire, label("fire"));
        eq(x.fort_cooldown, y.fort_cooldown, label("cooldown"));
        eq(x.behavior, y.behavior, label("behavior"));
        eq(x.transported, y.transported, label("transport"));
        eq(x.attack_blocked, y.attack_blocked, label("attack blocked"));
        eq(x.recovery_requested, y.recovery_requested, label("recovery"));
        eq(x.attack_available_cached, y.attack_available_cached, label("attack cache"));
    }
}
// The original matrix qualifies the normal-mode submission. Continue its
// captured move-attack case through our shared consumers as an integration
// check; this is not a claim of native animation timing equivalence.
void normal_followup(const CombatDefinitions &defs, Frame f, BattleRandom rng, PlatformRandom platform) {
    HeadquartersState hq;
    require(f.execution.submitted && f.execution.followup && f.position.tiles[24].unit &&
                !f.position.tiles[25].unit,
            "Expected captured move-attack submission");
    const auto identity = f.position.tiles[24].unit->identity;
    auto result = settle_ai_command(f.position, defs, f.battle, f.cursor, hq, f.execution, rng, platform);
    require(std::get<MovementResult>(result.action).status == MovementStatus::applied &&
                !f.position.tiles[24].unit && f.position.tiles[25].unit->identity == identity &&
                f.position.tiles[25].unit->attack_available_cached && f.execution.followup &&
                f.execution.followup->expected_unit == identity,
            "Move settlement must preserve followup identity and publish reachable attack");

    auto stale = f;
    auto stale_rng = rng;
    auto stale_platform = platform;
    auto stale_hq = hq;
    auto &replacement = *stale.position.tiles[25].unit;
    replacement.identity = allocate_unit_identity(stale.position);
    replacement.movement = 0;
    replacement.attack_blocked = true;
    auto tick = advance_ai_tick(stale.position, defs, stale.battle, stale.cursor, stale_hq, stale.execution,
                                {0, 0, 7, 7}, stale_rng, stale_platform, false);
    require(!stale.execution.followup && !stale.execution.submitted &&
                stale.position.tiles[26].unit->strength == 1000 && stale.cursor.current_country == 1 &&
                tick.status == AiTickStatus::country_advanced,
            "Replacement unit must not inherit the old unit's continuation");

    const auto random_before = rng.state();
    const auto platform_before = platform.state();
    tick =
        advance_ai_tick(f.position, defs, f.battle, f.cursor, hq, f.execution, {0, 0, 7, 7}, rng, platform, false);
    require(tick.status == AiTickStatus::submitted && !tick.plan && !f.execution.followup &&
                f.execution.submitted->kind == AiCommandKind::attack && f.execution.submitted->source == 25 &&
                f.execution.submitted->target == 26 && f.position.tiles[26].unit->strength == 1000 &&
                rng.state() == random_before && platform.state() == platform_before,
            "Continuation queues the remembered attack without replanning or damaging early");

    auto unsupported = f;
    auto unsupported_rng = rng;
    auto unsupported_platform = platform;
    auto unsupported_hq = hq;
    unsupported.position.tiles[26].unit->commander = CommanderSnapshot{-1, {}, 0, {-1, -1}, 0, 0, true};
    bool rejected = false;
    try {
        settle_ai_command(unsupported.position, defs, unsupported.battle, unsupported.cursor, unsupported_hq,
                          unsupported.execution, unsupported_rng, unsupported_platform);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected && unsupported.execution.submitted && unsupported.position.tiles[25].unit->strength == 1000 &&
                unsupported.position.tiles[26].unit->strength == 1000 &&
                unsupported_rng.state() == random_before && unsupported_platform.state() == platform_before,
            "Unsupported HQ settlement must preserve the queued command, both units and RNG streams");

    result = settle_ai_command(f.position, defs, f.battle, f.cursor, hq, f.execution, rng, platform);
    require(std::get<AttackResult>(result.action).status == AttackStatus::applied &&
                f.position.tiles[25].unit->strength < 1000 && f.position.tiles[26].unit->strength < 1000 &&
                f.position.tiles[25].unit->attack_blocked && !f.execution.submitted,
            "Queued attack must perform shared damage and finish the attacker's action");
    tick =
        advance_ai_tick(f.position, defs, f.battle, f.cursor, hq, f.execution, {0, 0, 7, 7}, rng, platform, false);
    require(tick.status == AiTickStatus::country_advanced && !tick.continue_ai && f.cursor.current_country == 1 &&
                f.position.countries.at(1).turn_started,
            "Spent AI must return control to the human country through country-turn initialization");
    std::cout << "Normal move/attack settlement, replacement guard, HQ refusal and human handoff passed\n";
}

void original(const char *catalog_path, const char *matrix_path) {
    std::ifstream cat(catalog_path);
    auto defs = content::read_combat_catalog(cat).definitions;
    defs.armies = {{0, ArmyCategory::infantry, 0, 10, 20, 0, 1, 1, 1000, 4, 0}};
    std::ifstream input(matrix_path);
    expect(input, "EW4-AI-EXECUTION");
    eq(n(input), 1, "version");
    int steps = 0;
    for (int sample = 0; sample < 56; ++sample) {
        expect(input, "CASE");
        eq(n(input), sample, "sample");
        const bool instant = n(input) != 0;
        PlatformRandom platform(read<unsigned>(input));
        auto f = frame(input, "BEFORE");
        BattleRandom rng;
        rng.restore_state(f.random);
        HeadquartersState hq;
        for (int step = 0; step < (instant ? 4 : 1); ++step) {
            try {
                expect(input, "STEP");
                eq(n(input), step, "step");
                const bool continuation = n(input) != 0, planned = n(input) != 0;
                AiPlan expected;
                expected.card = n(input);
                expected.source = n(input);
                expected.intermediate = n(input);
                expected.destination = n(input);
                expected.kind = static_cast<AiPlanKind>(n(input));
                const int next = n(input);
                const auto result = advance_ai_tick(f.position, defs, f.battle, f.cursor, hq, f.execution,
                                                    {0, 0, 7, 7}, rng, platform, instant);
                eq(result.continue_ai, continuation, "AI continuation");
                eq(result.plan.has_value(), planned, "Planning stage");
                if (planned) {
                    eq(result.plan->card, expected.card, "Plan card");
                    eq(result.plan->source, expected.source, "Plan source");
                    eq(result.plan->intermediate, expected.intermediate, "Plan intermediate");
                    eq(result.plan->destination, expected.destination, "Plan destination");
                    eq(static_cast<int>(result.plan->kind), static_cast<int>(expected.kind), "Plan kind");
                }
                eq(platform.next(), next, "Platform RNG");
                const auto after = frame(input, "AFTER");
                same(after, f.position, f.battle, f.cursor, f.execution, rng);
                ++steps;
            } catch (const std::exception &e) {
                throw std::runtime_error("Case " + std::to_string(sample) + " step " + std::to_string(step) +
                                         ": " + e.what());
            }
        }
        if (sample == 18)
            normal_followup(defs, f, rng, platform);
    }
    expect(input, "END");
    std::string extra;
    require(!(input >> extra), "Trailing observations");
    std::cout
        << "56 original AI scenarios, " << steps
        << " submissions/instant updates with plans, continuation, pending state, board, country, RNG matched\n";
}
void embedded() {
    CombatDefinitions defs;
    defs.armies = {{0, ArmyCategory::infantry, 0, 10, 20, 0, 1, 1, 1000, 4, 0}};
    defs.terrain_type_by_id[0] = 0;
    defs.terrain_movement[0] = 2;
    defs.terrain_penalties[0] = {0, 0, 0};
    defs.cards[46] = {CardKind::special, -1, 0, 40, 0, 0};
    CombatSnapshot p{{3, 1}, std::vector<CombatTileSnapshot>(3), {}};
    p.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
    p.countries.emplace(1, CombatCountrySnapshot{2, false, 0});
    p.countries.at(0).territory_order = {0, 1};
    p.countries.at(1).territory_order = {2};
    p.countries.at(0).resources.money = 40;
    for (int i = 0; i < 3; ++i) {
        p.tiles[i].active = true;
        p.tiles[i].country = i == 2 ? 1 : 0;
        p.tiles[i].movement_cost = 2;
    }
    p.tiles[0].unit = CombatUnitSnapshot{0, 1000, 1000, 0, 0, 0, {}};
    p.tiles[0].unit->identity = allocate_unit_identity(p);
    p.tiles[0].unit->movement = 4;
    BattleRulesContext battle{1, 2, 20, 1, {}};
    BattleTurnCursor cursor{0};
    HeadquartersState hq;
    BattleRandom rng(71);
    PlatformRandom platform(17);
    AiExecutionState state;
    for (int card = 37; card < 46; ++card)
        defs.cards[card] = {CardKind::special, -1, 0, 9999, 9999, 0};
    // The classic queue can contain a nonzero pointer field even for a
    // card. It submits first. An unfunded purchase fails at settlement.
    for (bool instant : {false, true}) {
        auto legacy = p;
        legacy.countries.at(0).resources.money = 0;
        auto context = battle;
        auto turn = cursor;
        auto headquarters = hq;
        auto random = rng;
        auto draws = platform;
        AiExecutionState pending;
        pending.followup = AiFollowup{AiCommandKind::card, 46, 0, 0, legacy.tiles[0].unit->identity};
        const auto tick = advance_ai_tick(legacy, defs, context, turn, headquarters, pending,
                                          {0, 0, 3, 1}, random, draws, instant);
        require(!tick.plan && !pending.followup && tick.continue_ai &&
                    (instant ? tick.status == AiTickStatus::executed && tick.action && !pending.submitted
                             : tick.status == AiTickStatus::submitted && !tick.action && pending.submitted),
                "Classic card continuation must not replan before settlement");
        const auto settled = instant ? *tick.action : settle_ai_command(legacy, defs, context, turn, headquarters,
                                                                        pending, random, draws);
        require(settled.command.kind == AiCommandKind::card && settled.command.card == 46 &&
                    !std::get<CardPurchaseResult>(settled.action).purchased && !pending.submitted &&
                    !legacy.tiles[0].unit->transported && legacy.countries.at(0).resources.money == 0 &&
                    turn == cursor && random.state() == rng.state() && draws.state() == platform.state(),
                "Failed classic purchase changed resources, turn or random streams");
    }
    state.followup = AiFollowup{AiCommandKind::card, 46, 0, 0, 0};
    auto first = advance_ai_tick(p, defs, battle, cursor, hq, state, {0, 0, 3, 1}, rng, platform, false);
    require(first.status == AiTickStatus::submitted && state.submitted && !state.followup &&
                !p.tiles[0].unit->transported && p.countries.at(0).resources.money == 40,
            "Normal command must queue before mutating board");
    const auto random_before = rng.state();
    const auto platform_before = platform.state();
    const auto busy = advance_ai_tick(p, defs, battle, cursor, hq, state, {0, 0, 3, 1}, rng, platform, false);
    require(busy.status == AiTickStatus::awaiting_command && rng.state() == random_before &&
                platform.state() == platform_before,
            "Busy tick cannot plan or draw");
    auto clone = p;
    auto resumed = state;
    auto clone_battle = battle;
    auto clone_hq = hq;
    auto clone_rng = rng;
    auto clone_platform = platform;
    const auto purchased =
        settle_ai_command(clone, defs, clone_battle, cursor, clone_hq, resumed, clone_rng, clone_platform);
    require(std::get<CardPurchaseResult>(purchased.action).purchased && clone.tiles[0].unit->transported &&
                clone.countries.at(0).resources.money == 0 && !resumed.submitted,
            "Copied queued state can settle exactly once");
    require(!p.tiles[0].unit->transported && state.submitted, "Replay clone mutated source state");
    bool rejected = false;
    auto wrong = cursor;
    wrong.current_country = 1;
    try {
        settle_ai_command(p, defs, battle, wrong, hq, state, rng, platform);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected && state.submitted && p.countries.at(0).resources.money == 40,
            "Wrong-country settlement must preserve pending command and funds");
    settle_ai_command(p, defs, battle, cursor, hq, state, rng, platform);
    rejected = false;
    try {
        settle_ai_command(p, defs, battle, cursor, hq, state, rng, platform);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected, "Settled command must not debit twice");
    state.submitted = AiCommand{AiCommandKind::move, 0, -1, 0, 1, 0, false};
    p.tiles[0].unit->attack_available_cached = true;
    const auto identity = p.tiles[0].unit->identity;
    const auto moved = settle_ai_command(p, defs, battle, cursor, hq, state, rng, platform);
    require(std::get<MovementResult>(moved.action).status == MovementStatus::applied &&
                p.tiles[1].unit->identity == identity && !p.tiles[0].unit &&
                !p.tiles[1].unit->attack_available_cached,
            "Movement must preserve authoritative identity and clear unavailable attack feedback");
    auto victory = p;
    auto victory_battle = battle;
    auto victory_rng = rng;
    auto victory_rng_platform = platform;
    victory.tiles[1].unit->movement = 4;
    victory.tiles[1].unit->attack_available_cached = true;
    const auto conquest = execute_movement(victory, defs, 0, 1, 2, victory_battle, victory_rng, victory_rng_platform, true);
    require(conquest.status == MovementStatus::applied && victory.countries.at(1).territory_order.empty() &&
                victory.tiles[2].unit->identity == identity && !victory.tiles[2].unit->attack_available_cached,
            "Elimination may replace board storage: arrival feedback must update the committed unit");
    state.submitted = AiCommand{AiCommandKind::card, 0, 999, 1, 1, 0, false};
    rejected = false;
    try {
        settle_ai_command(p, defs, battle, cursor, hq, state, rng, platform);
    } catch (const std::out_of_range &) {
        rejected = true;
    }
    require(rejected && state.submitted && p.tiles[1].unit->identity == identity,
            "Missing content cannot silently retire a queued command");
    std::cout << "Queue, busy gate, replay clone, one-time settlement, identity movement and failure preservation "
                 "passed\n";
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 1) {
            sector_stream();
            sight_regression::verify();
            embedded();
        } else if (argc == 3) {
            original(argv[1], argv[2]);
        } else {
            throw std::runtime_error("Expected catalog and AI observations");
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
