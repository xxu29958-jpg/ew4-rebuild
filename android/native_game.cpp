#include "rules/theater_joint_tree.hpp"
#include "rules/ai_influence.hpp"
#include "rules/decision_observer.hpp"
#include "runtime/operator_receipt.hpp"
#include "rules/field_supply.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "career_snapshot.hpp"
#include "presentation/battle_motion.hpp"
#include "presentation/battle_budget.hpp"
#include "content/scenario_map.hpp"
#include "display_json.hpp"
#include "persistence/save_store.hpp"
#include "persistence/battle_slots.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/trade.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/new_game.hpp"
#include "runtime/product_grants.hpp"
#include "runtime/tutorial.hpp"
#include "runtime/battle_messages.hpp"
#include "rules/ai_front.hpp"
#include "runtime/achievements.hpp"
#include <algorithm>
#include <array>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <jni.h>
#include <limits>
#include <set>
#include <sstream>

namespace {
using namespace ew4;
using namespace ew4::android_ui;
using namespace rules;
namespace fs = std::filesystem;
AAssetManager *assets = nullptr;
content::CombatCatalog catalog;

#ifdef EW4_1805_CANDIDATE
// Report the first actual use on each runtime path, without positions, plans,
// contact data or extra requests to the planner. Keep the battle thread local.
template<bool Fast> struct OperatorReceipt {
    OperatorEventSink prior = operator_counter;
    OperatorReceipt() {
        if (!prior) operator_counter = [](int country, std::string_view event, std::int64_t) {
            static thread_local runtime::OperatorReceiptEvents events;
            if (!events.first(country, event)) return;
            __android_log_print(ANDROID_LOG_INFO, "EW4Candidate", "mode=%s seat=%d mask=%u event=%.*s",
                                Fast ? "fast" : "normal", country,
                                catalog.definitions.ai_ablation.operator_trial.effective(country),
                                static_cast<int>(event.size()), event.data());
        };
    }
    ~OperatorReceipt() { operator_counter = prior; }
};
#endif
std::map<std::string, std::string> strings;
std::set<std::string> scenarios;
std::string pack_id, profile_id, current_slot;
std::string battle_music;
std::uint64_t music_sequence = 0;
runtime::AcademyCatalog academy;
runtime::CampaignCatalog campaigns;
runtime::CampaignTechnologyCatalog technology;
runtime::ConquestCatalog conquests;
runtime::ItemCatalog items;
std::optional<runtime::CareerState> career;
fs::path career_directory;
std::uint64_t career_generation = 0;
std::optional<persistence::BattleViewport> career_viewport;
fs::path saves;
fs::path battle_slots;
std::optional<runtime::GameState> game;
std::optional<runtime::Tutorial> tutorial;
// Used only when no scene owns the battle stream. It deliberately does not
// survive process death; disk snapshots still keep exact RNG state for replay.
rules::BattleRandom idle_battle_random;
std::uint64_t generation = 0;
std::optional<persistence::BattleViewport> game_viewport;
int selected = -1;
std::optional<MovementUndo> movement_undo;
std::string notice;
// Ephemeral display record: never serialized into the authoritative career or battle.
std::string presentation_event = "null";
std::uint64_t presentation_sequence = 0;

std::string utf(JNIEnv *env, jstring value) {
    const char *text = env->GetStringUTFChars(value, nullptr);
    if (!text)
        throw std::runtime_error("Java string unavailable");
    std::string result(text);
    env->ReleaseStringUTFChars(value, text);
    return result;
}
std::vector<std::byte> read_asset(const std::string &name) {
    AAsset *asset = AAssetManager_open(assets, name.c_str(), AASSET_MODE_BUFFER);
    if (!asset)
        throw std::runtime_error("Missing content: " + name);
    std::vector<std::byte> bytes(static_cast<std::size_t>(AAsset_getLength64(asset)));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const int got = AAsset_read(asset, bytes.data() + offset, bytes.size() - offset);
        if (got <= 0) {
            AAsset_close(asset);
            throw std::runtime_error("Incomplete content: " + name);
        }
        offset += static_cast<std::size_t>(got);
    }
    AAsset_close(asset);
    return bytes;
}
std::string asset_text(const std::string &name) {
    const auto bytes = read_asset(name);
    return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}
using content::world_conquest_file;
reference::WorldMap scenario_world(const reference::BattleData& battle, const std::string& file) {
    return reference::read_world_map(read_asset(content::scenario_map_file(file, battle.header)));
}
bool restore_battle_content(runtime::GameState& state, const std::string& slot) {
    if (state.item_shops && std::none_of(state.position.countries.begin(), state.position.countries.end(),
                     [](const auto& entry) {
                         return !entry.second.initial_commanders || !entry.second.headquarters_deployment_capacity;
                     })) return false;
    const auto suffix = slot.find(".btl");
    if (suffix == std::string::npos || slot.find_first_of("/\\") != std::string::npos)
        throw std::runtime_error("旧进度缺少可核对的初始关卡，原存档已保留");
    const auto initial = reference::read_battle_data(read_asset(slot.substr(0, suffix + 4)), reference::PayloadKind::scenario);
    const auto world = scenario_world(initial, slot.substr(0, suffix + 4));
    return runtime::restore_initial_battle_content(state, initial, world, catalog);
}
std::string label(const std::string &key) {
    const auto found = strings.find(key);
    return found == strings.end() ? key : found->second;
}
const std::string& uniform_nation(const runtime::GameState& s, const CombatCountrySnapshot& country) {
    return s.battle.command_centers.empty() ? country.army_country_name : country.name;
}
// Older campaigns can already have a transported land unit on a lake. Keep its
// location and orders, and use the new chart to distinguish it from an ocean convoy.
bool inland_transport(const runtime::GameState& state, int id, const CombatTileSnapshot& tile) {
    if (state.battle.command_centers.empty() || tile.terrain_id != 1 || !tile.unit || !tile.unit->transported)
        return false;
    static const auto legacy_chart = reference::read_world_map(read_asset("global/world1805.bin"));
    const auto& water_chart = [&]() -> const reference::WorldMap& {
        if (!current_slot.starts_with("world1805-theater.btl-")) return legacy_chart;
        static const auto theater_chart = reference::read_world_map(read_asset("theater/world1805.bin"));
        return theater_chart;
    }();
    return state.position.grid.width == water_chart.width && state.position.grid.height == water_chart.height &&
           water_chart.cells.at(id)[9] == std::byte{63};
}
using VisualTile = std::array<int, 40>;

// Public relations relative to the player's country: own, ally, hostile, or other.
std::map<int,int> displayed_relations(const runtime::GameState& state) {
    std::map<int,int> sides;
    const auto& board = state.position;
    if (!uses_theater_diplomacy(board)) return sides;
    const auto human = std::find_if(board.countries.begin(), board.countries.end(),
        [](const auto& entry) { return !entry.second.ai_controlled; });
    if (human == board.countries.end()) return sides;
    for (const auto& [id, nation] : board.countries)
        sides[id] = id == human->first ? 0 : countries_allied(board, human->first, id) ? 1
            : countries_hostile(board, human->first, id) ? 2 : 3;
    return sides;
}
VisualTile visual_tile_values(const runtime::GameState &s, int id, const std::map<int,int>& sides, int facing = -1) {
    const auto &t = s.position.tiles.at(id);
    const auto *unit = t.unit ? &*t.unit : nullptr;
    const auto markers = battle_objective_markers(t);
    return {id, t.terrain_id, t.country ? *t.country : -1,
        t.country ? s.position.countries.at(*t.country).relationship_group : 5,
        unit ? static_cast<int>(catalog.definitions.armies.at(unit->definition_index).category) : -1,
        unit ? unit->strength : 0, unit ? unit->maximum_strength : 0,
        unit ? unit->movement : 0, unit && unit->attack_blocked ? 1 : 0,
        t.construction ? t.construction->type : -1, t.construction ? t.construction->level : 0,
        unit && unit->commander ? unit->commander->definition_id : -1, markers.area,
        t.vegetation, t.fire, unit ? unit->morale : 0, unit ? unit->morale_duration : 0,
        unit ? catalog.definitions.armies.at(unit->definition_index).type : -1,
        unit ? catalog.definitions.armies.at(unit->definition_index).grade : 0,
        facing >= 0 ? facing : (unit && unit->facing_positive ? 1 : 0),
        unit && unit->transported ? 1 : 0, t.construction ? t.construction->capital_id : -1,
        unit && unit->attack_available_cached ? 1 : 0, unit ? unit->fire : 0,
        unit ? unit->veteran_level : 0, markers.unit, t.installation.value_or(-1), inland_transport(s,id,t) ? 1 : 0,
        t.force_country().value_or(-1), t.force_country() && !sides.empty() ? sides.at(*t.force_country()) : -1,
        t.country && !sides.empty() ? sides.at(*t.country) : -1,
        s.position.dynamic_battlefield && t.construction ? prosperity_tier(t.construction->prosperity) : -1,
        t.construction ? (s.position.dynamic_battlefield ? t.construction->durability : 100) : 100,
        t.installation ? (s.position.dynamic_battlefield ? t.installation_durability : 100) : 100,
        t.installation ? static_cast<int>(compute_trench_bitmask(s.position, id)) : -1,
        static_cast<int>(t.battlefield_scars),
        t.construction ? t.construction->population : 0,
        t.construction ? t.construction->prosperity : 0,
        unit ? unit->turns_isolated : 0,
        unit ? unit->command_sector : -1};
}
void write_visual_tile(std::ostream &out, const VisualTile &values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        out << values[i];
    }
    out << ']';
}
const char* counterattack_message(CounterattackStatus status) {
    switch (status) {
    case CounterattackStatus::available:
        return "守军会反击。双方按交火前的兵力计算，即使这次击灭守军，攻击方也会承受反击。";
    case CounterattackStatus::rocket_exchange:
        return "守军无法反击。本次交火有火箭炮参战。";
    case CounterattackStatus::broken_morale:
        return "守军无法反击。守军士气已经溃散。";
    case CounterattackStatus::fort_cooling:
        return "守军无法反击。炮台还在冷却。";
    case CounterattackStatus::out_of_range:
        return "守军无法反击。攻击方不在射程内。";
    }
    throw std::logic_error("Unknown counterattack status");
}
std::string visual_tile(const runtime::GameState &s, int id, int facing = -1) {
    if (id < 0 || id >= static_cast<int>(s.position.tiles.size()))
        return "null";
    std::ostringstream out;
    write_visual_tile(out, visual_tile_values(s, id, displayed_relations(s), facing));
    return out.str();
}
// A disposable display transport cache; no authoritative state or save fields.
const std::string& active_battle_session() {
    if (tutorial) return tutorial->scenario_file;
    return game ? current_slot : career->battle_slot;
}

struct DisplayTiles {
    std::uint64_t revision = 0;
    std::string session;
    int width = 0;
    std::vector<VisualTile> rows;
} display_tiles;

void write_display_tiles(std::ostream &out, const runtime::GameState &s,
                         std::optional<std::uint64_t> previous_revision) {
    std::vector<VisualTile> rows;
    rows.reserve(s.position.tiles.size());
    const auto sides = displayed_relations(s);
    for (std::size_t id = 0; id < s.position.tiles.size(); ++id)
        if (s.position.tiles[id].active)
            rows.push_back(visual_tile_values(s, static_cast<int>(id), sides));
    const auto &session = active_battle_session();
    const bool full = !previous_revision || *previous_revision == 0 ||
        *previous_revision != display_tiles.revision || session != display_tiles.session ||
        s.position.grid.width != display_tiles.width || rows.size() != display_tiles.rows.size() ||
        !std::equal(rows.begin(), rows.end(), display_tiles.rows.begin(),
                    [](const VisualTile &a, const VisualTile &b) { return a[0] == b[0]; });
    if (previous_revision)
        out << ",\"tileBaseRevision\":" << (full ? 0 : display_tiles.revision)
            << ",\"tileRevision\":" << display_tiles.revision + 1 << ",\"tileCount\":" << rows.size();
    out << (full ? ",\"tiles\":[" : ",\"tileUpdates\":[");
    bool first = true;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!full && rows[i] == display_tiles.rows[i]) continue;
        if (!first) out << ',';
        first = false;
        if (!full) out << '[' << i << ',';
        write_visual_tile(out, rows[i]);
        if (!full) out << ']';
    }
    // The caller closes the array before the next display field.
    if (previous_revision) {
        ++display_tiles.revision;
        display_tiles.session = session;
        display_tiles.width = s.position.grid.width;
        display_tiles.rows = std::move(rows);
    }
}
// The inspection window consumes the same commander fields as HQ details,
// but does not grant ownership, deployment or promotion permission.
std::string inspect_commander(const CommanderSnapshot &commander, int tile) {
    std::ostringstream out;
    CombatUnitSnapshot preview{};
    preview.commander = commander;
    const int strength = commander_strength_bonus(preview);
    const int recovery = commander_nobility_recovery(commander.nobility_rank);
    out << '[' << commander.definition_id << ',' << commander.rank << ',' << commander.nobility_rank
        << ',' << commander.rank_experience << ',' << commander.nobility_experience << ',' << tile
        << ',' << commander.items[0] << ',' << commander.items[1] << ",0,0,0,0,"
        << strength << ',' << strength << ',' << recovery << ',' << recovery << ",[";
    for (std::size_t i = 0; i < commander.abilities.size(); ++i) {
        if (i) out << ',';
        out << commander.abilities[i];
    }
    out << "]," << commander.training << ",[";
    const auto &skills = catalog.definitions.commanders.at(commander.definition_id).skills;
    for (int i = 0; i < commander.active_skill_count; ++i) {
        if (i) out << ',';
        out << skills[i];
    }
    out << "],0]";
    return out.str();
}
struct VisualActors {
    int source, target;
    std::string actor, receiver;
    int round, country, width, hull;
    std::uint64_t actor_id, receiver_id;
    ArmyCategory actor_kind, receiver_kind;
    bool world;
};
namespace field_motion = ew4::presentation;
VisualActors capture_actors(const runtime::GameState &s, int source, int target, bool attacking) {
    const bool facing = source % s.position.grid.width < target % s.position.grid.width ||
                        (source % s.position.grid.width == target % s.position.grid.width &&
                         source / s.position.grid.width >= target / s.position.grid.width);
    const auto& unit = s.position.tiles.at(source).unit.value();
    const auto& receiver = s.position.tiles.at(target).unit;
    const auto& army = catalog.definitions.armies.at(unit.definition_index);
    return {source, target, visual_tile(s, source, attacking ? static_cast<int>(facing) : -1),
            visual_tile(s, target, attacking ? static_cast<int>(!facing) : -1),
            s.battle.round,s.turn.current_country,s.position.grid.width,army.type,unit.identity,
            receiver ? receiver->identity : 0,army.category,
            receiver ? catalog.definitions.armies.at(receiver->definition_index).category : ArmyCategory::infantry,
            !s.battle.command_centers.empty()};
}
std::ostringstream visual_begin(const VisualActors &actors, const char *kind) {
    std::ostringstream out;
    out << "{\"sequence\":" << ++presentation_sequence << ",\"kind\":" << json_quote(kind)
        << ",\"source\":" << actors.source << ",\"target\":" << actors.target << ",\"actor\":" << actors.actor
        << ",\"receiver\":" << actors.receiver
        << ",\"round\":" << actors.round << ",\"country\":" << actors.country
        << ",\"actorId\":" << actors.actor_id << ",\"receiverId\":" << actors.receiver_id;
    return out;
}
void write_track(std::ostream& out,const std::vector<field_motion::MotionSample>& track) {
    out << '[';
    for (std::size_t i=0;i<track.size();++i) {
        const auto& sample = track[i];
        if (i) out << ',';
        out << '[' << sample.at.x << ',' << sample.at.y << ',' << sample.roll << ']';
    }
    out << ']';
}
void present_movement(const VisualActors &actors, const MovementResult &result, const CombatSnapshot& board) {
    if (result.status != MovementStatus::applied)
        return;
    auto out = visual_begin(actors, "move");
    out << ",\"path\":[";
    for (std::size_t i = 0; i < result.path.size(); ++i) {
        if (i)
            out << ',';
        out << result.path[i];
    }
    out << ']';
    if (actors.world) {
        std::vector<field_motion::PathTile> path;
        for (int id : result.path) {
            const auto& tile = board.tiles.at(id);
            const bool port_berth = tile.construction && tile.construction->type == 3;
            const bool clear_water=tile.terrain_id==1 && tile.sea_blocked_edges==0 && !tile.construction;
            const int pass_side=tile.unit && tile.unit->identity!=actors.actor_id && (clear_water || tile.terrain_id!=1)
                ? (actors.actor_id<tile.unit->identity ? -1 : 1) : 0;
            path.push_back({field_motion::map_center(id,actors.width),clear_water,pass_side,port_berth});
        }
        const bool at_sea = board.tiles.at(result.path.front()).terrain_id == 1 ||
                            board.tiles.at(result.path.back()).terrain_id == 1;
        out << ",\"track\":";
        write_track(out,field_motion::movement_track(path,at_sea ? actors.hull : -1));
        out << ",\"captured\":[";
        bool first = true;
        for (const auto& change : result.territory_changes) {
            const auto& tile = board.tiles.at(change.tile);
            if (!tile.construction || (tile.construction->type!=0 && tile.construction->type!=3)) continue;
            if (!first) out << ',';
            out << '[' << change.tile << ',' << change.before.value_or(-1) << ',' << change.after.value_or(-1) << ']';
            first = false;
        }
        out << ']';
    }
    out << '}';
    presentation_event = out.str();
    __android_log_print(ANDROID_LOG_INFO, "EW4Presentation", "%s", presentation_event.c_str());
}
void write_shot(std::ostream& out,int from,int to,int width,ArmyCategory category,int damage) {
    if (category != ArmyCategory::artillery && category != ArmyCategory::navy && category != ArmyCategory::fort) {
        out << "null";
        return;
    }
    const bool broadside = category == ArmyCategory::navy;
    const auto kind = category == ArmyCategory::navy
        ? field_motion::ShotKind::broadside
        : (category == ArmyCategory::fort ? field_motion::ShotKind::fort : field_motion::ShotKind::artillery);
    const auto shot = field_motion::shot_track(field_motion::map_center(from,width),field_motion::map_center(to,width),
                                              damage>0, kind);
    out << "{\"flight\":" << shot.flight_ms << ",\"hit\":" << (damage>0 ? "true" : "false")
        << ",\"broadside\":" << (broadside ? "true" : "false") << ",\"recoil\":" << shot.recoil << ",\"track\":";
    write_track(out,shot.samples);
    out << '}';
}
void present_attack(const VisualActors &actors, const AttackResult &result) {
    if (result.status != AttackStatus::applied)
        return;
    auto out = visual_begin(actors, "attack");
    if (actors.world) {
        out << ",\"shot\":";
        write_shot(out,actors.source,actors.target,actors.width,actors.actor_kind,result.main_damage.damage_to_defender);
        if (result.main_damage.counterattack_rolls.count>0) {
            out << ",\"returnShot\":";
            write_shot(out,actors.target,actors.source,actors.width,actors.receiver_kind,result.main_damage.damage_to_attacker);
        }
    }
    out << ",\"steady\":" << (result.main_damage.steady ? "true" : "false");
    out << ",\"counter\":" << (result.main_damage.counterattack_rolls.count > 0 ? "true" : "false")
        << ",\"damage\":[";
    for (std::size_t i = 0; i < result.damage_steps.size(); ++i) {
        if (i)
            out << ',';
        out << '[' << result.damage_steps[i].tile << ',' << result.damage_steps[i].damage << ']';
    }
    out << "]}";
    presentation_event = out.str();
    __android_log_print(ANDROID_LOG_INFO, "EW4Presentation", "%s", presentation_event.c_str());
}
runtime::GameState &state() {
    if (game)
        return *game; // Historical development or temporary tutorial session.
    if (career && career->battle)
        return *career->battle;
    throw std::runtime_error("请先选择关卡");
}
runtime::GameRandom session_random() {
    if (game)
        return {game->battle_random, game->platform_random, game->strategy_random};
    if (career && career->battle)
        return {career->battle->battle_random, career->battle->platform_random, career->battle->strategy_random};
    runtime::GameRandom result{idle_battle_random, rules::PlatformRandom{}};
    if (career)
        result.platform.restore(career->inventory.idle_random);
    return result;
}
void apply_career_random(runtime::CareerState &target, const runtime::GameRandom &random) {
    if (target.battle) {
        target.battle->battle_random = random.battle;
        target.battle->platform_random = random.platform;
    } else {
        target.inventory.idle_random = random.platform.state();
    }
}
void log_tutorial_state() {
    const auto bytes = persistence::encode_game_save(*game, 1, catalog.definitions);
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto byte : bytes)
        hash = (hash ^ std::to_integer<unsigned char>(byte)) * 1099511628211ULL;
    __android_log_print(ANDROID_LOG_INFO, "EW4Tutorial", "state cursor=%zu selected=%d hash=%016llx",
                        tutorial->cursor, selected, static_cast<unsigned long long>(hash));
}
bool human() {
    const auto &s = state();
    return !computer_turn(s.position, s.turn.current_country);
}
void player_gate() {
    const auto &s = state();
    if (!human() || s.ai.submitted || s.turn.prompt != TurnPrompt::none || s.battle.player_won ||
        runtime::pending_country_elimination(s))
        throw std::runtime_error("当前不能执行玩家行动");
}
void persist() {
    // The original save dispatcher accepts campaign/conquest only (0x67620).
    // A guided tutorial is a temporary game, never the career's current battle.
    if (tutorial)
        return;
    if (game)
        generation = persistence::save_game(saves / current_slot, *game, catalog.definitions, generation, {}, game_viewport);
    else if (career) {
        if (career->battle && career->battle->battle.player_won &&
            ((!career->active_campaign_file.empty() && !career->campaign_result) ||
             (!career->active_conquest_file.empty() && !career->conquest_result))) {
            auto candidate = *career;
            runtime::settle_campaign_battle(candidate, campaigns);
            runtime::settle_conquest_battle(candidate, conquests);
            const auto written =
                persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
            career = std::move(candidate);
            career_generation = written;
        } else
            career_generation =
                persistence::save_career(career_directory, *career, catalog.definitions, career_generation, {}, career_viewport);
    } else
        throw std::runtime_error("总部尚未加载");
    if (!game && !career->battle)
        return;
    __android_log_print(ANDROID_LOG_INFO, "EW4Rebuild", "saved generation=%llu round=%d country=%d",
                        static_cast<unsigned long long>(game ? generation : career_generation),
                        state().battle.round, state().turn.current_country);
}
// Publish a player transaction only after its authoritative save succeeds.
void commit_battle_state(runtime::GameState next) {
    if (tutorial) {
        game = std::move(next);
        return;
    }
    if (game) {
        const auto written = persistence::save_game(saves / current_slot, next, catalog.definitions, generation, {}, game_viewport);
        game = std::move(next);
        generation = written;
    } else {
        auto candidate = *career;
        candidate.battle = std::move(next);
        runtime::settle_campaign_battle(candidate, campaigns);
        runtime::settle_conquest_battle(candidate, conquests);
        const auto written = persistence::save_career(career_directory, candidate, catalog.definitions,
                                                      career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
    }
}
MovementSearch selected_movement() {
    const auto &s = state();
    if (selected < 0 || !human() || s.turn.prompt != TurnPrompt::none || s.battle.player_won)
        return {};
    const auto &tile = s.position.tiles.at(selected);
    if (!commands_unit(s.position,s.turn.current_country,selected) || tile.unit->movement <= 0 ||
        tile.unit->morale == -3)
        return {};
    return query_movement(s.position, catalog.definitions, selected, {s.turn.current_country, true, -1});
}
std::vector<int> targets() {
    const auto &s = state();
    if (selected < 0 || !human() || s.turn.prompt != TurnPrompt::none || s.battle.player_won ||
        !commands_unit(s.position,s.turn.current_country,selected))
        return {};
    return attack_targets(s.position, catalog.definitions, selected);
}
template <class F> jstring guarded(JNIEnv *env, F function) {
    try {
        function();
        return env->NewStringUTF("");
    } catch (const std::exception &error) {
        __android_log_print(ANDROID_LOG_ERROR, "EW4Rebuild", "%s", error.what());
        return env->NewStringUTF(error.what());
    }
}
void log_position(const char *action) {
    const auto &s = state();
    int units = 0;
    long long strength = 0;
    for (const auto &tile : s.position.tiles)
        if (tile.unit) {
            ++units;
            strength += tile.unit->strength;
        }
    __android_log_print(ANDROID_LOG_INFO, "EW4Rebuild",
                        "%s round=%d country=%d units=%d hp=%lld rng=%llu selected=%d", action, s.battle.round,
                        s.turn.current_country, units, strength,
                        static_cast<unsigned long long>(s.battle_random.state()), selected);
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeInitialize(JNIEnv *env, jclass,
                                                                                        jobject manager,
                                                                                        jstring directory) {
    return guarded(env, [&] {
        const auto incoming_random = session_random();
        assets = AAssetManager_fromJava(env, manager);
        saves = fs::path(utf(env, directory)) / "independent-saves";
        battle_slots = fs::path(utf(env, directory)) / "battle-slots";
        fs::create_directories(saves);
        std::istringstream definitions(asset_text("combat-catalog.txt"));
        catalog = content::read_combat_catalog(definitions);
        pack_id = asset_text("content-id.txt");
        profile_id = asset_text("profile-content-id.txt");
        std::istringstream academy_data(asset_text("academy.txt"));
        academy = runtime::read_academy_catalog(academy_data, asset_text("academy-content-id.txt"));
        std::istringstream campaign_data(asset_text("campaigns.txt"));
        campaigns = runtime::read_campaign_catalog(campaign_data, asset_text("campaign-content-id.txt"));
        std::istringstream technology_data(asset_text("technology.txt"));
        technology = runtime::read_campaign_technology(technology_data, asset_text("technology-content-id.txt"));
        std::istringstream conquest_data(asset_text("conquests.txt"));
        conquests = runtime::read_conquest_catalog(conquest_data, asset_text("conquest-content-id.txt"));
        std::istringstream item_data(asset_text("items.txt"));
        items = runtime::read_item_catalog(item_data, asset_text("item-content-id.txt"));
        career_directory = fs::path(utf(env, directory)) / "career";
        fs::create_directories(career_directory);
        auto loaded = persistence::load_career(career_directory, pack_id, profile_id, catalog.definitions);
        if (loaded.saved) {
            career = std::move(loaded.saved->state);
            career_generation = loaded.saved->generation;
            career_viewport = loaded.saved->viewport;
            // Restore progress without rewinding the process streams. On a
            // true cold start these are the initial states, not the saved RNG.
            apply_career_random(*career, incoming_random);
        } else {
            auto fresh = runtime::new_career(pack_id, profile_id);
            apply_career_random(fresh, incoming_random);
            runtime::initialize_campaign_progress(fresh, campaigns);
            runtime::initialize_item_inventory(fresh, items);
            runtime::initialize_conquest_progress(fresh, conquests);
            runtime::initialize_academy(fresh, academy);
            runtime::initialize_campaign_technology(fresh, technology);
            career_generation = persistence::save_career(career_directory, fresh, catalog.definitions, 0);
            career = std::move(fresh);
            career_viewport.reset();
        }
        game.reset();
        tutorial.reset();
        idle_battle_random = career->battle ? rules::BattleRandom{} : incoming_random.battle;
        auto initialized = *career;
        bool changed = runtime::initialize_campaign_progress(initialized, campaigns);
        if (initialized.battle)
            changed |= restore_battle_content(*initialized.battle, initialized.battle_slot);
        changed |= runtime::initialize_item_inventory(initialized, items);
        changed |= runtime::initialize_conquest_progress(initialized, conquests);
        changed |= runtime::initialize_academy(initialized, academy);
        changed |= runtime::initialize_campaign_technology(initialized, technology);
        if (changed) {
            const auto written = persistence::save_career(career_directory, initialized,
                                                          catalog.definitions, career_generation, {}, career_viewport);
            career = std::move(initialized);
            career_generation = written;
        }
        if (career->battle && career->battle->battle.player_won &&
            ((!career->active_campaign_file.empty() && !career->campaign_result) ||
             (!career->active_conquest_file.empty() && !career->conquest_result)))
            persist();
        current_slot = "@career";
        selected = -1;
        movement_undo.reset();
        presentation_event = "null";
        notice = loaded.recovered_from_corruption   ? "已从上一份有效总部记录恢复"
                 : loaded.interrupted_write_present ? "已恢复总部；上次写入未完成"
                                                    : "总部进度已加载";
        battle_music.clear();
        music_sequence = 0;
        scenarios.clear();
        for (const auto file : {world_conquest_file, content::theater_conquest_file}) {
            if (auto* expansion = AAssetManager_open(assets, file, AASSET_MODE_UNKNOWN)) {
                scenarios.insert(file);
                AAsset_close(expansion);
            }
        }
        std::istringstream index(asset_text("scenario-files.txt"));
        for (std::string line; std::getline(index, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (!line.empty())
                scenarios.insert(line);
        }
        std::istringstream text(asset_text("strings.ini")+"\n"+asset_text("nation-names.ini"));
        for (std::string line; std::getline(text, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto equals = line.find('=');
            if (equals != std::string::npos)
                strings[line.substr(0, equals)] = line.substr(equals + 1);
        }
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeCountries(JNIEnv *env, jclass,
                                                                                       jstring filename) {
    try {
        const auto name = utf(env, filename);
        if (!scenarios.contains(name))
            throw std::runtime_error("Unknown scenario");
        const auto battle = reference::read_battle_data(read_asset(name), reference::PayloadKind::scenario);
        std::string json = "[";
        for (std::size_t i = 0; i < battle.countries.size(); ++i) {
            if (i)
                json += ',';
            json += json_quote(label("name_" + battle.countries[i].country_name()));
        }
        return env->NewStringUTF((json + ']').c_str());
    } catch (const std::exception &error) {
        __android_log_print(ANDROID_LOG_ERROR, "EW4Rebuild", "%s", error.what());
        return env->NewStringUTF("[]");
    }
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeStartMode(JNIEnv *env, jclass,
                                                                                   jstring filename, jint player,
                                                                                   jboolean development, jboolean domination) {
    return guarded(env, [&] {
        const auto name = utf(env, filename);
        if (!scenarios.contains(name))
            throw std::runtime_error("Unknown scenario");
        if (name.starts_with("multiplay"))
            throw std::runtime_error("联机模式尚未接入");
        auto battle = content::load_scenario_setup(name,player,[](const auto& file){return read_asset(file);});
        if (domination) content::set_world_domination(battle);
        const auto world = scenario_world(battle, name);
        const bool is_world = content::world_scenario(name);
        const int mode = (is_world || name.starts_with("conquest")) ? 2 : name.starts_with("tutorial") ? 4 : 1;
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const auto incoming_random = session_random();
        const runtime::CampaignTechnologyLevels* levels = nullptr;
        if (!development && mode == 1 && career && career->technology && campaigns.scenarios.contains(name))
            levels = &career->technology->levels.at(campaigns.scenarios.at(name).line);
        auto next = development
            ? runtime::new_game(battle, world, catalog, pack_id, mode, player,
                                 static_cast<std::uint32_t>(stamp), levels)
            : runtime::new_game(battle, world, catalog, pack_id, mode, player, incoming_random, levels);
        const auto slot = name + "-" + std::to_string(stamp);
        if (mode == 4 && !development) {
            std::istringstream script(
                asset_text(name == "tutorials1.btl" ? "tutorial1.txt" : "tutorial2.txt"));
            auto guide = runtime::Tutorial::read(script);
            guide.scenario_file = name;
            int selection = -1;
            runtime::prepare_battle_entry_random(next);
            const auto music = runtime::select_battle_music(next);
            guide.advance(next, selection);
            // Preserve any outgoing historical session as well. The career is
            // already saved by normal actions. Only the process random streams
            // return from the temporary tutorial when it exits.
            if (game || (career && career->battle))
                persist();
            game = std::move(next);
            tutorial = std::move(guide);
            game_viewport.reset();
            current_slot = "@tutorial";
            generation = 0;
            selected = selection;
            movement_undo.reset();
            presentation_event = "null";
            battle_music = music;
            ++music_sequence;
            notice = "";
            __android_log_print(ANDROID_LOG_INFO, "EW4Tutorial", "start file=%s battleRandom=%llu", name.c_str(),
                                static_cast<unsigned long long>(game->battle_random.state()));
            log_tutorial_state();
            log_position("tutorial-start");
            return;
        }
        if (tutorial)
            throw std::runtime_error("请先退出教程");
        if (development || is_world) {
            if (game || career)
                persist();
            fs::create_directories(saves / slot);
            if (is_world) {
                runtime::prepare_world_command(next, asset_text(std::string(content::world_asset_directory(name))+"/command-centers.txt"));
                if (name == content::theater_conquest_file) {
                    if (!development) next.strategy_random.seed(static_cast<std::uint64_t>(stamp));
                    runtime::assign_theater_commands(next, asset_text("theater/command-roster.txt"),catalog.definitions);
                }
                runtime::prepare_battle_entry_random(next);
            }
            const auto music = runtime::select_battle_music(next);
            const auto written = persistence::save_game(saves / slot, next, catalog.definitions, 0);
            game = std::move(next);
            game_viewport.reset();
            battle_music = music;
            ++music_sequence;
            current_slot = slot;
            generation = written;
            selected = -1;
            movement_undo.reset();
            presentation_event = "null";
            notice = "内容试玩 · 单独保存，不计入总部战役成绩";
            if (name == content::theater_conquest_file)
                notice = domination ? "1805 全球征服 · 统一各国领土" : "1805 霸权目标 · 持续控制战略要地";
            else if (is_world) notice = domination ? "1805 世界征服 · 消灭全部敌对国家" : "1805 世界征服 · 占领敌方全部目标旗";
            return;
        }
        if (!career)
            throw std::runtime_error("总部尚未加载");
        auto candidate = *career;
        apply_career_random(candidate, incoming_random);
        runtime::settle_campaign_battle(candidate, campaigns);
        runtime::settle_conquest_battle(candidate, conquests);
        if (mode == 1)
            runtime::start_campaign_battle(candidate, std::move(next), slot, campaigns, name);
        else if (mode == 2)
            runtime::start_conquest_battle(candidate, std::move(next), slot, conquests, name);
        else
            runtime::start_career_battle(candidate, std::move(next), slot);
        runtime::prepare_battle_entry_random(*candidate.battle);
        const auto music = runtime::select_battle_music(*candidate.battle);
        // Preserve the outgoing battle as an explicitly isolated historical session.
        // A failed archive or profile commit leaves the previous career authoritative.
        if (career->battle) {
            const auto archive = saves / (career->battle_slot + "-archive-" + std::to_string(career_generation));
            fs::create_directories(archive);
            auto previous = persistence::load_game(archive, pack_id, catalog.definitions);
            if (previous.saved) restore_battle_content(previous.saved->state, career->battle_slot);
            if (previous.saved && previous.saved->state != *career->battle)
                throw std::runtime_error("历史战斗副本已改变，换关未完成");
            if (!previous.saved)
                persistence::save_game(archive, *career->battle, catalog.definitions, 0, {}, career_viewport);
        }
        if (game)
            persist();
        persistence::preserve_suspended_battle(battle_slots, *career, mode, catalog.definitions, career_viewport);
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation);
        career = std::move(candidate);
        career_generation = written;
        career_viewport.reset();
        game.reset();
        current_slot = "@career";
        selected = -1;
        movement_undo.reset();
        presentation_event = "null";
        battle_music = music;
        ++music_sequence;
        notice = "新开局已保存";
        log_position("new-game");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeCaptureViewport(
    JNIEnv *env, jclass, jlong scene, jfloat x, jfloat y, jfloat scale) {
    return guarded(env, [&] {
        // A queued background callback may describe the outgoing scene. Its
        // camera must never overwrite a battle that has just been loaded.
        if (scene < 0 || static_cast<std::uint64_t>(scene) != music_sequence || tutorial ||
            (!game && (!career || !career->battle)))
            return;
        const persistence::BattleViewport view{x, y, scale};
        persistence::validate_viewport(view);
        if (game) game_viewport = view;
        else career_viewport = view;
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeSavedGames(JNIEnv *env, jclass,
                                                                                     jint mode) {
    try {
        persistence::battle_slot_path(battle_slots, mode, 0);
        std::ostringstream out;
        out << "{\"mode\":" << mode << ",\"slots\":[";
        for (int index = 0; index <= 6; ++index) {
            if (index) out << ',';
            out << "{\"index\":" << index;
            try {
                const auto loaded = index == 0 && career && career->battle &&
                        career->battle->battle.game_mode == mode
                    ? persistence::load_career(career_directory, pack_id, profile_id, catalog.definitions)
                    : persistence::load_battle_slot(battle_slots, mode, index, pack_id, profile_id, catalog.definitions);
                out << ",\"generation\":" << (loaded.saved ? loaded.saved->generation : 0);
                if (loaded.saved) {
                    const auto &saved = loaded.saved->state;
                    const auto &state = *saved.battle;
                    const auto file = saved.battle_slot.substr(0, saved.battle_slot.find(".btl") + 4);
                    const auto human_country = std::find_if(state.position.countries.begin(), state.position.countries.end(),
                        [](const auto &entry) { return !entry.second.ai_controlled; });
                    const auto time = std::chrono::time_point_cast<std::chrono::milliseconds>(
                        loaded.modified - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
                    out << ",\"occupied\":true,\"file\":" << json_quote(file)
                        << ",\"round\":" << state.battle.round
                        << ",\"flag\":" << json_quote(human_country == state.position.countries.end()
                                                       ? "" : human_country->second.army_country_name)
                        << ",\"savedAt\":" << time.time_since_epoch().count();
                } else out << ",\"occupied\":false";
                if (loaded.recovered_from_corruption || loaded.interrupted_write_present)
                    out << ",\"warning\":" << json_quote(loaded.recovered_from_corruption
                        ? "最新记录损坏，将读取上一份有效记录" : "上次写入未完成，将读取已提交记录");
            } catch (const std::exception &error) {
                out << ",\"error\":" << json_quote(error.what());
            }
            out << '}';
        }
        out << "]}";
        return env->NewStringUTF(out.str().c_str());
    } catch (const std::exception &error) {
        return env->NewStringUTF(("{\"error\":" + json_quote(error.what()) + '}').c_str());
    }
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeSaveBattle(JNIEnv *env, jclass,
                                                                                      jint index, jlong expected) {
    return guarded(env, [&] {
        if (index < 1 || index > 6 || expected < 0 || !career || !career->battle || game || tutorial)
            throw std::runtime_error("当前战斗不能写入手动存档槽");
        persistence::save_battle_slot(battle_slots, index, *career, catalog.definitions,
                                      static_cast<std::uint64_t>(expected), career_viewport);
        notice = "已保存到槽 " + std::to_string(index);
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeResume(JNIEnv *env, jclass,
                                                                                    jstring slot) {
    return guarded(env, [&] {
        const auto name = utf(env, slot);
        if (name == "@career" || name.starts_with("@slot:")) {
            const auto incoming_random = session_random();
            if (game || (career && career->battle))
                persist();
            int mode = 0, index = -1;
            if (name != "@career") {
                if (name.size() != 9 || name[7] != ':' || name[6] < '1' || name[6] > '2' ||
                    name[8] < '0' || name[8] > '6')
                    throw std::runtime_error("无效的存档槽");
                mode = name[6] - '0';
                index = name[8] - '0';
            }
            const bool current = name == "@career" ||
                (index == 0 && career && career->battle && career->battle->battle.game_mode == mode);
            auto loaded = current
                ? persistence::load_career(career_directory, pack_id, profile_id, catalog.definitions)
                : persistence::load_battle_slot(battle_slots, mode, index, pack_id, profile_id, catalog.definitions);
            if (!loaded.saved)
                throw std::runtime_error("没有可读取的战斗存档");
            if (!career)
                throw std::runtime_error("总部尚未加载");
            auto candidate = current ? loaded.saved->state
                                     : runtime::restore_career_battle(*career, loaded.saved->state);
            apply_career_random(candidate, incoming_random);
            if (candidate.battle) restore_battle_content(*candidate.battle, candidate.battle_slot);
            runtime::initialize_campaign_progress(candidate, campaigns);
            runtime::initialize_conquest_progress(candidate, conquests);
            runtime::initialize_campaign_technology(candidate, technology);
            runtime::synchronize_campaign_technology(candidate, campaigns);
            runtime::settle_campaign_battle(candidate, campaigns);
            runtime::settle_conquest_battle(candidate, conquests);
            if (candidate.battle) {
                runtime::prepare_battle_entry_random(*candidate.battle);
                runtime::restore_battle_entry_units(*candidate.battle, catalog.definitions);
            }
            const auto music = candidate.battle ? runtime::select_battle_music(*candidate.battle) : "";
            if (candidate.battle)
                persistence::preserve_suspended_battle(battle_slots, *career,
                                                       candidate.battle->battle.game_mode, catalog.definitions, career_viewport);
            auto written = career_generation;
            if (!current || candidate != loaded.saved->state)
                written = persistence::save_career(career_directory, candidate, catalog.definitions, written, {},
                                                   loaded.saved->viewport);
            career = std::move(candidate);
            career_generation = written;
            career_viewport = loaded.saved->viewport;
            game.reset();
            battle_music = music;
            ++music_sequence;
            current_slot = "@career";
            selected = -1;
            movement_undo.reset();
            presentation_event = "null";
            notice = loaded.recovered_from_corruption   ? "已从上一份有效总部记录恢复"
                     : loaded.interrupted_write_present ? "已恢复总部；上次写入未完成"
                                                        : current ? "已恢复当前进度" : "战场已读取；总部进度保留";
            return;
        }
        if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
            name.find("..") != std::string::npos)
            throw std::runtime_error("Invalid save slot");
        if (name.starts_with("world1805-v1.btl-") || name.starts_with("world1805-v2.btl-"))
            throw std::runtime_error("此进度属于旧尺寸世界。请从 1805 全球征服选择国家开启大战场。");
        const auto separator = name.find(".btl-");
        const auto scenario = separator == std::string::npos ? std::string{} : name.substr(0, separator + 4);
        if (content::world_scenario(scenario) && !scenarios.contains(scenario))
            throw std::runtime_error("此进度需要 1805 世界征服扩展");
        // Save before reading: reopening the same historical slot must load
        // the newly published generation, not retain a stale writer token.
        if (game || (career && career->battle))
            persist();
        auto loaded = persistence::load_game(saves / name, pack_id, catalog.definitions);
        if (!loaded.saved)
            throw std::runtime_error(loaded.interrupted_write_present ? "上次写入未完成，没有已提交进度"
                                                                      : "没有可恢复进度");
        auto candidate = std::move(loaded.saved->state);
        if (candidate.position.player_sector >= 0 && scenario != content::theater_conquest_file)
            throw std::runtime_error("战区指挥进度与地图不符");
        restore_battle_content(candidate, name);
        std::string music;
        if (content::world_scenario(scenario)) {
            if (candidate.battle.command_centers.empty())
                runtime::prepare_world_command(candidate,asset_text(std::string(content::world_asset_directory(scenario))+"/command-centers.txt"));
            else if (loaded.saved->format_version < 12)
                runtime::enable_world_markets(candidate);
            music = runtime::resumed_world_music(candidate);
        } else {
            runtime::prepare_battle_entry_random(candidate);
            runtime::restore_battle_entry_units(candidate, catalog.definitions);
            music = runtime::select_battle_music(candidate);
        }
        const auto written = persistence::save_game(saves / name, candidate, catalog.definitions,
                                                    loaded.saved->generation, {}, loaded.saved->viewport);
        game = std::move(candidate);
        game_viewport = loaded.saved->viewport;
        generation = written;
        battle_music = music;
        ++music_sequence;
        current_slot = name;
        selected = -1;
        movement_undo.reset();
        presentation_event = "null";
        notice = loaded.recovered_from_corruption   ? "已从上一份有效记录恢复"
                 : loaded.interrupted_write_present ? "已恢复已提交进度；上次写入未完成"
                                                    : "已恢复进度";
        log_position("resume");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeBattleAction(JNIEnv *env, jclass, jint action, jint value,
        jint left, jint top, jint right, jint bottom, jint focus) {
    return guarded(env, [&] {
        if (action == 0) {
            persist();
            notice = tutorial ? "" : "进度已保存";
            return;
        }
        auto &s = state();
        if (tutorial) {
            const auto &wait = tutorial->waiting();
            const bool allowed =
                (action == 1 && tutorial->accepts("area", "", value)) ||
                (action == 8 && tutorial->accepts("ui", "btn_undo", -1)) ||
                (action == 4 && wait.name == "wait ui" &&
                 (wait.target == "winbtn_ok" || wait.target == "btn_done")) ||
                (action == 9 && tutorial->accepts("ui", "btn_buy_" + std::to_string(value + 1), -1));
            if (!allowed)
                throw std::runtime_error("请按照教程提示操作");
        }
        if (action == 8) {
            player_gate();
            if (!movement_undo || selected != movement_undo->destination)
                throw std::runtime_error("当前没有可撤销的移动");
            auto candidate = s;
            if (!undo_movement(candidate.position, catalog.definitions, candidate.turn.current_country,
                               *movement_undo))
                throw std::runtime_error("局面已改变，无法撤销移动");
            commit_battle_state(std::move(candidate));
            selected = movement_undo->source;
            movement_undo.reset();
            presentation_event = "null";
            notice = "移动已撤销并保存";
            log_position("player-undo");
            return;
        }
        if (action == 9) {
            player_gate();
            auto candidate = s;
            if (!execute_trade(candidate.position, candidate.turn.current_country, selected,
                               candidate.battle.game_mode, value))
                throw std::runtime_error("当前无法交易，请检查市场和资源余额");
            commit_battle_state(std::move(candidate));
            notice = "交易完成并保存";
            log_position("player-trade");
            return;
        }
        if (action == 1 || action == 10) {
            s.position.grid.require_tile(value);
            const auto attacks = targets(), destinations = selected_movement().destinations;
            const bool attacking = std::find(attacks.begin(), attacks.end(), value) != attacks.end();
            if (action == 10 && !attacking) throw std::runtime_error("求稳目标已不可攻击");
            if (attacking) {
                player_gate();
                const auto actors = capture_actors(s, selected, value, true);
                auto candidate = s;
                const auto result = execute_attack(candidate.position, catalog.definitions,
                    {candidate.turn.current_country, selected, value, false, action == 10}, candidate.battle,
                    candidate.headquarters, candidate.battle_random, candidate.platform_random);
                if (result.status != AttackStatus::applied)
                    throw std::runtime_error("此攻击尚无法结算，原局面已保留");
                runtime::present_action_dialogue(candidate, catalog.definitions, result);
                commit_battle_state(std::move(candidate));
                notice = std::string(result.main_damage.steady ? "求稳攻击：造成 " : "攻击：造成 ") + std::to_string(result.main_damage.damage_to_defender) + "，反击 " +
                         std::to_string(result.main_damage.damage_to_attacker);
                movement_undo.reset();
                present_attack(actors, result);
                log_position("player-attack");
            } else if (std::find(destinations.begin(), destinations.end(), value) != destinations.end()) {
                player_gate();
                const auto actors = capture_actors(s, selected, value, false);
                auto candidate = s;
                const auto result = execute_movement(candidate.position, catalog.definitions,
                    candidate.turn.current_country, selected, value, candidate.battle,
                    candidate.battle_random, candidate.platform_random, false, &candidate.headquarters);
                if (result.status != MovementStatus::applied)
                    throw std::runtime_error("此移动尚无法结算，原局面已保留");
                runtime::present_action_dialogue(candidate, catalog.definitions, result);
                commit_battle_state(std::move(candidate));
                movement_undo = result.undo;
                present_movement(actors, result, state().position);
                selected = value;
                notice = "移动完成";
                log_position("player-move");
            } else {
                if (movement_undo && selected == movement_undo->destination)
                    movement_undo.reset();
                selected = value;
            }
        } else if (action == 2) {
            player_gate();
            auto candidate = s;
            advance_battle_turn(candidate.position, catalog.definitions, candidate.battle, candidate.turn,
                               candidate.battle_random, &candidate.strategy_random);
            commit_battle_state(std::move(candidate));
            selected = -1;
            movement_undo.reset();
            presentation_event = "null";
            notice = "回合推进";
            log_position("end-turn");
        } else if (action == 3) {
            auto candidate = s;
            acknowledge_turn_prompt(candidate.position, catalog.definitions, candidate.battle, candidate.turn,
                                    candidate.battle_random);
            commit_battle_state(std::move(candidate));
        } else if (action == 4) {
            player_gate();
            if (selected < 0 ||
                !can_play_card(s.position, catalog.definitions, s.turn.current_country, value, selected))
                throw std::runtime_error("当前不能购买此项");
            auto candidate = s;
            if (!execute_card_purchase(candidate.position, catalog.definitions, candidate.turn.current_country, value, selected)
                     .purchased)
                throw std::runtime_error("购买未成功，资源未扣除");
            commit_battle_state(std::move(candidate));
            movement_undo.reset();
            notice = "购买完成";
            log_position("player-card");
        } else if (action == 14) {
            if (s.battle.command_centers.empty()) throw std::runtime_error("此模式使用逐步行动");
            movement_undo.reset();
            presentation_event = "null";
            auto next = s;
#ifdef EW4_1805_CANDIDATE
            OperatorReceipt<true> receipt;
#endif
            // Fast-forward only. Amortize the full display snapshot across short batches.
            // Time controls when to publish, never the search budget or a scheduled action.
            const auto policy = value == 1 ? AiPolicy::enhanced : AiPolicy::classic;
            constexpr int ticks = 12;
            const auto refresh = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
            for (int batch = 0; batch < 4; ++batch) {
                if (runtime::advance_computer_batch(next, catalog.definitions, policy, ticks) != ticks ||
                    std::chrono::steady_clock::now() >= refresh)
                    break;
            }
            if (next.battle.player_won || next.turn.prompt != TurnPrompt::none ||
                !computer_turn(next.position, next.turn.current_country))
                commit_battle_state(std::move(next));
            else
                s = std::move(next);
            notice = human() ? "你的回合" : "电脑回合快进";
            log_position("ai-fast-forward");
        } else if (action == 15) {
            player_gate();
            if (s.battle.command_centers.empty() || value<0 || value>=static_cast<int>(reform_tracks.size()))
                throw std::runtime_error("请选择世界征服中的国家发展路线");
            auto candidate=s;
            const auto track=static_cast<ReformTrack>(value);
            if (!develop_country(candidate.position,candidate.turn.current_country,selected,track))
                throw std::runtime_error("发展未成交，请检查城市、国库与当前等级");
            commit_battle_state(std::move(candidate));
            movement_undo.reset();
            notice=std::string(reform_track_name_zh(track))+"已生效";
            log_position("national-development");
        } else if (action == 17) {
            player_gate();
            if (!s.position.dynamic_battlefield || selected < 0 ||
                !can_repair_construction(s.position, s.turn.current_country, selected))
                throw std::runtime_error("当前不能修复该设施");
            auto candidate = s;
            if (!execute_repair_construction(candidate.position, candidate.turn.current_country, selected))
                throw std::runtime_error("修复建筑未成功，请检查资源或本回合使用状态");
            commit_battle_state(std::move(candidate));
            movement_undo.reset();
            notice = "已抢修设施（耐久 +35%，人口与繁荣保持独立）";
            log_position("repair-construction");
        } else if (action == 11 || action == 12) {
            player_gate();
            if (s.battle.command_centers.empty() || selected<0 || value<=0 || value>=8)
                throw std::runtime_error("请选择世界征服中的本国据点或部队");
            auto candidate=s;
            const auto item=static_cast<OrdnanceId>(value);
            const bool accepted=action==11
                ? order_manufacture(candidate.position,candidate.turn.current_country,selected,item,candidate.battle.round)
                : dispatch_equipment(candidate.position,catalog.definitions,candidate.turn.current_country,selected,item);
            if (!accepted) throw std::runtime_error("军需订单未成交，请检查库存、资源和运输通路");
            commit_battle_state(std::move(candidate));
            movement_undo.reset();
            notice=action==11 ? "军械已开工" : "已受理配发";
        } else if (action == 5) {
            const bool regional = right >= left && bottom >= top && !s.battle.command_centers.empty();
            const auto& grid = s.position.grid;
            const int sector = regional && focus >= 0 && focus < grid.tile_count()
                ? nearest_sector(grid,s.battle.command_centers,focus) : -1;
            const auto watched = [&](int tile) {
                const auto center = field_motion::map_center(tile,grid.width);
                return (center.x >= left && center.x <= right && center.y >= top && center.y <= bottom) ||
                    (sector >= 0 && nearest_sector(grid,s.battle.command_centers,tile) == sector);
            };
            presentation_event = "null";
            movement_undo.reset();
#ifdef EW4_1805_CANDIDATE
            OperatorReceipt<false> receipt;
#endif
            for (int i=0; i<(regional ? 48 : 1); ++i) {
                if (s.turn.prompt != TurnPrompt::none || s.battle.player_won) break;
                if (runtime::pending_country_elimination(s)) {
                    auto candidate = s;
                    runtime::present_country_elimination(candidate);
                    commit_battle_state(std::move(candidate));
                    log_position("country-eliminated");
                    return;
                }
                if (human()) break;
                std::optional<VisualActors> actors;
                if (s.ai.submitted) {
                    const auto& command = *s.ai.submitted;
                    if (command.kind == AiCommandKind::move || command.kind == AiCommandKind::attack ||
                        command.kind == AiCommandKind::steady_attack)
                        actors = capture_actors(s, command.source, command.target, command.kind != AiCommandKind::move);
                }
                auto tick = runtime::advance_computer_play(s, catalog.definitions,
                    value == 1 ? AiPolicy::enhanced : AiPolicy::classic);
                if (tick.action) {
                    const auto& settled = *tick.action;
                    if (auto move = std::get_if<MovementResult>(&settled.action);
                        move && actors && (!regional || std::any_of(move->path.begin(),move->path.end(),watched)))
                        present_movement(*actors,*move,s.position);
                    if (auto attack = std::get_if<AttackResult>(&settled.action);
                        attack && actors && (!regional || watched(actors->source) || watched(actors->target)))
                        present_attack(*actors,*attack);
                    if (auto purchase = std::get_if<CardPurchaseResult>(&settled.action); purchase && !purchase->purchased) {
                        notice = "敌军购买被规则拒绝，继续行动";
                        __android_log_print(ANDROID_LOG_INFO, "EW4Rebuild",
                            "AI purchase rejected country=%d card=%d target=%d",
                            settled.command.country, settled.command.card, settled.command.target);
                    }
                }
                if (presentation_event != "null") break;
            }
            log_position("ai-step");
            if (human() || s.battle.player_won || s.turn.prompt != TurnPrompt::none) {
                notice = "敌军回合结束";
                persist();
            }
        } else if (action == 6) {
            player_gate();
            auto candidate = s;
            if (selected < 0 || s.position.tiles.at(selected).country != s.turn.current_country ||
                !execute_tavern_purchase(candidate.position, catalog.definitions, candidate.battle,
                                         candidate.headquarters, selected, value))
                throw std::runtime_error("当前不能招募此将领");
            commit_battle_state(std::move(candidate));
            movement_undo.reset();
            notice = "将领已上阵";
        } else if (action == 16) {
            if (tutorial) throw std::runtime_error("教程模式不支持此操作");
            auto candidate = s;
            if (!rules::continue_after_hegemony_victory(candidate.position, candidate.battle))
                throw std::runtime_error("当前无法在霸权胜利后继续游玩");
            if (!candidate.position.countries.at(candidate.turn.current_country).turn_started) {
                begin_battle_turn(candidate.position, catalog.definitions, candidate.battle, candidate.turn,
                                  candidate.battle_random, &candidate.strategy_random);
            }
            commit_battle_state(std::move(candidate));
            selected = -1;
            movement_undo.reset();
            presentation_event = "null";
            notice = "已保留战果，继续向全球征服推进";
            log_position("continue-hegemony");
        } else if (action == 7) {
            player_gate();
            if (game || !career)
                throw std::runtime_error("历史战斗不写入当前总部，请返回当前进度");
            auto candidate = *career;
            if (!runtime::deploy_commander(candidate, catalog.definitions, selected, value))
                throw std::runtime_error("请选择尚无将领的己方部队；将领必须在总部待命");
            const auto written =
                persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
            career = std::move(candidate);
            career_generation = written;
            movement_undo.reset();
            notice = "总部将领已上阵并保存";
        } else
            throw std::runtime_error("Unknown action");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeGrantProduct(JNIEnv *env, jclass,
                                                                                       jint product) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        auto candidate = *career;
        if (!runtime::grant_product(candidate, product))
            throw std::runtime_error("无法发放：商品无效或余额/栏位已达上限");
        const auto written = persistence::save_career(career_directory, candidate, catalog.definitions,
                                                      career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = "发放结果已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeAcademy(JNIEnv *env, jclass,
                          jint group, jint slot, jint id, jint currency) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        auto candidate = *career;
        const bool changed = currency == -1
            ? runtime::refresh_academy(candidate, academy, group)
            : runtime::buy_academy_commander(candidate, catalog.definitions, academy, group, slot, id,
                                             static_cast<runtime::AcademyCurrency>(currency));
        if (!changed)
            throw std::runtime_error("军校操作未完成：请检查候选、货币、空余栏位和刷新次数");
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = currency == -1 ? "军校已刷新，进度已保存" : "招募完成，总部已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativePromotion(JNIEnv *env, jclass,
                                                                                       jint id, jint kind) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        if (kind < 0 || kind > 2)
            throw std::runtime_error("未知晋升操作");
        auto candidate = *career;
        if (!runtime::promote_commander(candidate, id, static_cast<CommanderPromotion>(kind)))
            throw std::runtime_error("无法晋升：请检查勋章、当前等级及将领是否可操作");
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = "晋升完成，进度已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeTechnology(
    JNIEnv* env, jclass, jint line, jint type) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请从总部战役选择进入升级");
        auto candidate = *career;
        if (!runtime::upgrade_campaign_technology(candidate, campaigns, technology, line, type))
            throw std::runtime_error("无法升级：星章不足、战役未解锁或已达上限");
        const auto written = persistence::save_career(career_directory, candidate, catalog.definitions,
                                                     career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = "战役科技升级已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeRegroup(JNIEnv *env, jclass,
                                                                                  jint id, jint donor,
                                                                                  jboolean at_home) {
    return guarded(env, [&] {
        if (!career || game || !at_home)
            throw std::runtime_error("请从主菜单进入总部整编");
        auto candidate = *career;
        if (!runtime::regroup_commander(candidate, catalog.definitions, id, donor))
            throw std::runtime_error("无法整编：请选择两名不同的总部将领");
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = "整编完成，进度已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeItem(JNIEnv *env, jclass, jint action,
                                                                                  jint a, jint b) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        auto candidate = *career;
        bool changed = false;
        switch (action) {
        case 0: {
            const auto now = std::time(nullptr);
            const auto *date = std::localtime(&now);
            if (!date)
                throw std::runtime_error("无法读取商店日期");
            changed = runtime::refresh_item_shop(candidate, items,
                                                 date->tm_year * 10000 + date->tm_mon * 100 + date->tm_mday);
            break;
        }
        case 1:
            if (a < 0 || a >= 14 || candidate.inventory.shop[a].item != b)
                throw std::runtime_error("商品已变更，请重新打开商店");
            changed = runtime::buy_item(candidate, items, a);
            break;
        case 2:
            changed = runtime::sell_item(candidate, items, a);
            break;
        case 3:
            changed = runtime::equip_item(candidate, catalog.definitions, items, a, b);
            break;
        case 4:
            changed = runtime::unequip_item(candidate, catalog.definitions, items, a, b);
            break;
        case 5:
            changed = runtime::use_inventory_item(candidate, catalog.definitions, a, b);
            break;
        default:
            throw std::runtime_error("未知物品操作");
        }
        if (!changed && action != 0)
            throw std::runtime_error(action == 5 ? "此部队当前无法使用该物品，请检查库存、兵力、士气及剩余行动"
                                                 : "无法完成：请检查勋章、库存、背包空位、装备条件及当前行动方");
        if (changed) {
            const auto written =
                persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
            career = std::move(candidate);
            career_generation = written;
        }
        if (changed && action == 5)
            movement_undo.reset();
        notice = action == 0 ? "物品库已加载" : "物品操作完成，进度已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeCampaignComplete(JNIEnv *env, jclass) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        auto candidate = *career;
        if (!runtime::complete_campaign_line(candidate, campaigns))
            throw std::runtime_error("当前战役线尚未完成或完成画面已经打开");
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = "战役线完成奖励已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeBattleShop(
    JNIEnv *env, jclass, jint tile, jint offer, jint item, jboolean selling) {
    return guarded(env, [&] {
        if (!career || game || selected != tile)
            throw std::runtime_error("战场商店已变更，请重新打开");
        player_gate();
        auto candidate = *career;
        bool changed;
        if (selling) {
            changed = runtime::sell_battle_shop_item(candidate, items, tile, item);
        } else {
            const auto &stock = runtime::battle_shop_offers(candidate, tile);
            if (offer < 0 || offer >= 14 || stock[offer].item != item)
                throw std::runtime_error("商品已变更，请重新选择");
            changed = runtime::buy_battle_shop_item(candidate, items, tile, offer);
        }
        if (!changed)
            throw std::runtime_error("无法成交，请检查货架、勋章、物品容量和商店所属方");
        std::uint64_t written;
        try {
            written = persistence::save_career(career_directory, candidate, catalog.definitions,
                                                career_generation, {}, career_viewport);
        } catch (const persistence::SaveError &error) {
            __android_log_print(ANDROID_LOG_ERROR, "EW4Rebuild", "Battle shop save: %s", error.what());
            throw std::runtime_error("交易保存遇到问题。请重试；若仍失败，请重新载入当前进度。");
        }
        career = std::move(candidate);
        career_generation = written;
        notice = "交易完成，物品与战场库存已保存";
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeConquest(JNIEnv *env, jclass,
                                                                                      jint action, jint value) {
    return guarded(env, [&] {
        if (!career || game)
            throw std::runtime_error("请先返回当前总部进度");
        auto candidate = *career;
        bool changed = false;
        if (action == 0 && (value == 0 || value == 1))
            changed = runtime::choose_conquest_result(candidate, conquests, value == 1);
        else if (action == 1)
            changed = runtime::claim_princess(candidate, catalog.definitions, conquests, value);
        else
            throw std::runtime_error("未知征服操作");
        if (!changed)
            throw std::runtime_error(action == 1 ? "无法领取：请检查解锁条件、将领空位及是否已领取"
                                                 : "征服已经结算或尚未结束");
        const auto written =
            persistence::save_career(career_directory, candidate, catalog.definitions, career_generation, {}, career_viewport);
        career = std::move(candidate);
        career_generation = written;
        notice = action == 1 ? "公主已加入总部并保存" : "征服结果已保存";
    });
}
static jstring display_snapshot(JNIEnv *env, std::optional<std::uint64_t> previous_revision) {
    try {
        const auto headquarters = headquarters_json(career, game.has_value(), selected, career_generation, catalog.definitions, academy, items, campaigns, technology);
        if (!game && (!career || !career->battle))
            return env->NewStringUTF(("{\"headquarters\":" + headquarters + ",\"campaigns\":" + campaigns_json(career, campaigns, label) +
                                      ",\"conquest\":" + conquest_json(career, conquests, game.has_value(), label) + ",\"notice\":" + json_quote(notice) +
                                      "}")
                                         .c_str());
        const auto &s = state();
        const auto &country = s.position.countries.at(s.turn.current_country);
        std::ostringstream out;
        int player_country = -1, player_group = -1;
        for (const auto &[id, candidate] : s.position.countries)
            if (!candidate.ai_controlled) {
                player_country = id;
                player_group = candidate.relationship_group;
            }
        const auto budget = presentation::battle_budget(s.position, s.turn.current_country, player_country);
        const auto& funds = budget.funds;
        const auto &viewport = game ? game_viewport : career_viewport;
        out << "{\"viewport\":";
        if (viewport) {
            out.precision(std::numeric_limits<float>::max_digits10);
            out << "{\"x\":" << viewport->x << ",\"y\":" << viewport->y
                << ",\"scale\":" << viewport->scale << '}';
        } else out << "null";
        out << ",\"music\":" << json_quote(battle_music) << ",\"musicSequence\":" << music_sequence
            << ",\"headquarters\":" << headquarters << ",\"campaigns\":" << campaigns_json(career, campaigns, label)
            << ",\"conquest\":" << conquest_json(career, conquests, game.has_value(), label)
            << ",\"session\":" << json_quote(active_battle_session())
            << ",\"slot\":" << json_quote(current_slot) << ",\"round\":" << s.battle.round
            << ",\"country\":" << json_quote(label("name_" + country.name))
            << ",\"gameMode\":" << s.battle.game_mode
            << ",\"cityIndustry\":" << (s.position.city_industry ? "true" : "false")
            << ",\"dynamicBattlefield\":" << (s.position.dynamic_battlefield ? "true" : "false")
            << ",\"countryId\":" << s.turn.current_country << ",\"money\":" << funds.money
            << ",\"industry\":" << funds.industry << ",\"food\":" << funds.food
            << ",\"delegatedTurn\":" << (s.position.delegated_turn ? "true" : "false")
            << ",\"playerSector\":" << s.position.player_sector
            << ",\"selectedUnitSector\":" << (selected >= 0 && s.position.tiles.at(selected).unit
                    ? s.position.tiles.at(selected).unit->command_sector : -1)
            << ",\"ai\":" << (computer_turn(s.position, s.turn.current_country) ? "true" : "false")
            << ",\"eliminationPending\":" << (runtime::pending_country_elimination(s) ? "true" : "false")
            << ",\"undo\":" << (movement_undo && selected == movement_undo->destination && human() &&
                                  s.turn.prompt == TurnPrompt::none && !s.battle.player_won ? "true" : "false")
            << ",\"prompt\":" << static_cast<int>(s.turn.prompt) << ",\"selected\":" << selected
            << ",\"generation\":" << (game ? generation : career_generation)
            << ",\"presentation\":" << presentation_event << ",\"notice\":" << json_quote(notice)
            << ",\"width\":" << s.position.grid.width << ",\"bounds\":[" << s.bounds.left << ',' << s.bounds.top
            << ',' << s.bounds.right << ',' << s.bounds.bottom << ']'
            << ",\"ended\":" << (s.battle.player_won ? (*s.battle.player_won ? "1" : "0") : "-1");
        if (budget.sector)
            out << ",\"sectorCountry\":" << json_quote(label("name_" + s.position.countries.at(budget.owner).name));
        if (selected >= 0) {
            const auto &sel_tile = s.position.tiles.at(selected);
            const auto income = tile_income(sel_tile, catalog.definitions, s.position.dynamic_battlefield);
            out << ",\"tileInfo\":[" << income.money << ',' << income.industry << ',' << income.food << ','
                << static_cast<int>(100 * tile_defense_reduction(s.position, catalog.definitions, selected,
                                                                 ArmyCategory::infantry, false))
                << ','
                << static_cast<int>(100 * tile_defense_reduction(s.position, catalog.definitions, selected,
                                                                 ArmyCategory::artillery, false))
                << ']';
            if (s.position.dynamic_battlefield && sel_tile.construction &&
                sel_tile.country == s.turn.current_country && !sel_tile.construction->used &&
                sel_tile.construction->durability < 100) {
                const auto repair_cost = repair_construction_cost(*sel_tile.construction);
                const bool ok = can_repair_construction(s.position, s.turn.current_country, selected);
                out << ",\"repairOffer\":{\"canRepair\":" << (ok ? "true" : "false")
                    << ",\"costMoney\":" << repair_cost.money
                    << ",\"costIndustry\":" << repair_cost.industry
                    << ",\"durability\":" << sel_tile.construction->durability << '}';
            }
        }
        if (tutorial) {
            const auto &wait = tutorial->waiting();
            out << ",\"tutorial\":{\"cursor\":" << tutorial->cursor
                << ",\"finished\":" << (tutorial->finished ? "true" : "false")
                << ",\"wait\":" << json_quote(wait.name) << ",\"target\":" << json_quote(wait.target)
                << ",\"id\":" << wait.id << ",\"row\":" << wait.row << ",\"textId\":" << tutorial->text
                << ",\"text\":"
                << json_quote(tutorial->text < 0
                                  ? ""
                                  : label("desc_tutorials_word_" + std::to_string(tutorial->text)))
                << ",\"focus\":" << tutorial->focus << ",\"focusSequence\":" << tutorial->focus_sequence;
            if (tutorial->highlight) {
                const auto &h = *tutorial->highlight;
                out << ",\"highlight\":{\"target\":" << json_quote(h.target) << ",\"id\":" << h.id
                    << ",\"row\":" << h.row << ",\"x\":" << h.x << ",\"y\":" << h.y << ",\"w\":" << h.width
                    << ",\"h\":" << h.height << '}';
            }
            out << '}';
        }
        if (!game && career->campaign_result) {
            const auto &result = *career->campaign_result;
            out << ",\"campaignResult\":{\"round\":" << result.round << ",\"stars\":" << result.stars
                << ",\"previousBest\":" << result.previous_best << ",\"medals\":" << result.awarded_medals
                << ",\"completionAvailable\":" << (runtime::campaign_completion_available(*career, campaigns) ? "true" : "false");
            if (result.completion) {
                const auto &award = *result.completion;
                out << ",\"completion\":{\"line\":" << campaigns.scenarios.at(career->active_campaign_file).line
                    << ",\"medals\":" << award.medals << ",\"badges\":" << award.badges
                    << ",\"refreshes\":" << award.refreshes << '}';
            }
            out << '}';
        }
        if (!game && career->conquest_result) {
            const auto &r = *career->conquest_result;
            out << ",\"conquestResult\":{\"round\":" << r.round << ",\"source\":" << r.source_continent
                << ",\"normal\":" << r.normal_score << ",\"asia\":" << r.asia_score
                << ",\"selected\":" << r.selected_continent << ",\"unlocked\":"
                << (r.unlocked_princess < 0 ? -1 : conquests.princesses[r.unlocked_princess].commander) << '}';
        }
        std::string prompt;
        if (selected >= 0) {
            const auto &unit = s.position.tiles.at(selected).unit;
            if (unit) {
                const auto &army = catalog.definitions.armies.at(unit->definition_index);
                const auto damage = resolve_damage_unit(s.position, catalog.definitions, selected);
                const auto card = std::find_if(catalog.definitions.cards.begin(), catalog.definitions.cards.end(),
                    [&](const auto &entry) { return entry.second.army_type == army.type && entry.second.grade == army.grade; });
                const auto owner = s.position.tiles.at(selected).force_country().value();
                out << ",\"unitInfo\":{\"type\":" << army.type << ",\"grade\":" << army.grade
                    << ",\"armyCountry\":" << json_quote(uniform_nation(s,s.position.countries.at(owner)))
                    << ",\"attackMin\":" << damage.minimum_attack << ",\"attackMax\":" << damage.maximum_attack
                    << ",\"maximumStrength\":" << unit->maximum_strength << ",\"consumption\":"
                    << (commander_has_skill(catalog.definitions, *unit, 22) ? 0 : army.consumption)
                    << ",\"range\":" << army.maximum_range << ",\"movement\":" << army.movement;
                if (card != catalog.definitions.cards.end())
                    out << ",\"money\":" << card->second.money << ",\"industry\":" << card->second.industry;
                if (unit->commander) {
                    out << ",\"commander\":" << inspect_commander(*unit->commander, selected);
                    const bool public_commander = !s.battle.command_centers.empty() && s.position.city_industry &&
                        player_country >= 0 &&
                        (owner == player_country || countries_allied(s.position, player_country, owner));
                    if (public_commander) {
                        const auto traits = resolve_commander_traits(catalog.definitions, *unit->commander);
                        int merit_pts = 0;
                        for (const auto& m : s.position.merit_ledger) {
                            if (m.country == owner &&
                                (m.commander_id == unit->commander->definition_id ||
                                 (m.unit_identity != 0 && m.unit_identity == unit->identity))) {
                                merit_pts += m.merit_points;
                            }
                        }
                        out << ",\"commanderProfile\":{\"styleTag\":" << json_quote(traits.style_tag)
                            << ",\"meritPoints\":" << merit_pts << ",\"honors\":[";
                        bool first_hon = true;
                        for (const auto& h : s.position.national_honors) {
                            if (h.country == owner &&
                                (h.commander_id == unit->commander->definition_id || h.commander_id == -1)) {
                                if (!first_hon) out << ',';
                                first_hon = false;
                                out << json_quote(h.title + (h.provenance == HonorProvenance::historical ? "[史实]" : "[原创]"));
                            }
                        }
                        out << "]}";
                    }
                }
                out << '}';
            }
            if (unit && unit->commander) {
                const auto &commander = *unit->commander;
                std::ostringstream info;
                info << "军衔 " << commander.rank << "　爵位 " << commander.nobility_rank;
                if (commander.headquarters_owned)
                    info << "　军衔经验 " << commander.rank_experience << "　爵位经验 "
                         << commander.nobility_experience;
                out << ",\"commanderInfo\":" << json_quote(info.str());
            }
        }
        if (s.turn.prompt == TurnPrompt::round_notice)
            prompt = "第 " + std::to_string(s.battle.round) + " 回合 · " + label("name_" + country.name);
        else if (s.turn.dialogue) {
            const auto &d = catalog.definitions.dialogues.at(*s.turn.dialogue);
            prompt = label("desc_dialogue " + std::to_string(d.text_id));
            out << ",\"promptDialogue\":{\"id\":" << *s.turn.dialogue << ",\"commander\":" << d.commander
                << ",\"left\":" << (d.left ? "true" : "false") << '}';
        }
        else if (s.turn.quote) {
            const auto &quote = *s.turn.quote;
            prompt = label(runtime::commander_quote_text_key(quote));
            out << ",\"promptDialogue\":{\"commander\":" << quote.commander
                << ",\"left\":true}";
        }
        else if (s.turn.eliminated_country) {
            const auto &eliminated = s.position.countries.at(*s.turn.eliminated_country);
            prompt = label("name_" + (s.battle.command_centers.empty() ? eliminated.army_country_name : eliminated.name));
            out << ",\"eliminatedCountry\":{\"id\":" << *s.turn.eliminated_country
                << ",\"name\":" << json_quote(prompt)
                << ",\"flag\":" << json_quote(eliminated.army_country_name) << '}';
        }
        if (s.turn.prompt == TurnPrompt::round_notice || s.battle.player_won) {
            const auto [income, consumed] = budget.economy(s.position, catalog.definitions, s.battle.round);
            const std::string session = game ? current_slot : career->battle_slot;
            const auto file = session.substr(0, session.find(".btl") + 4);
            const auto scenario = campaigns.scenarios.find(file);
            const int five_star_round = scenario != campaigns.scenarios.end() ? scenario->second.five_star_round
                : s.battle.game_mode == 1
                    ? reference::read_battle_data(read_asset(file), reference::PayloadKind::scenario).header.words[13]
                    : 0;
            const auto standing = battle_standing(s.position);
            const bool local_match = s.battle.game_mode == 3;
            const int group = local_match ? standing.local_group : standing.player_group;
            out << ",\"battleReport\":{\"file\":" << json_quote(file) << ",\"mode\":" << s.battle.game_mode;
            if (group >= 1 && group <= 3) {
                out << ",\"victoryMode\":" << s.battle.victory_mode
                    << ",\"alliedObjectives\":" << standing.objectives[group]
                    << ",\"enemyObjectives\":" << standing.opponents(standing.objectives,group)
                    << ",\"enemyCountries\":" << standing.opponents(local_match ? standing.human : standing.ai,group);
            }
            if (s.battle.entry_mode == rules::ConquestEntryMode::global_conquest ||
                s.battle.hegemony.continuing_after_victory) {
                const auto remaining = std::count_if(s.position.countries.begin(), s.position.countries.end(),
                    [](const auto& entry) { return entry.second.ai_controlled && !entry.second.territory_order.empty(); });
                out << ",\"independentCountries\":" << remaining;
            }
            out
                << ",\"roundLimit\":" << s.battle.round_limit << ",\"fiveStarRound\":"
                << five_star_round
                << ",\"collectedMedals\":" << s.battle.collected_medals
                << ",\"economy\":[" << income.money << ',' << income.industry << ',' << income.food << ','
                << consumed << "]}";
            const bool conquest_timeout = !game && career->conquest_result && s.battle.player_won &&
                !*s.battle.player_won && s.battle.round >= s.battle.round_limit;
            if (!game && s.battle.player_won && (career->campaign_result || conquest_timeout)) {
                const auto source = reference::read_battle_data(read_asset(file), reference::PayloadKind::scenario);
                const int commander = source.header.words[15];
                std::string key;
                if (*s.battle.player_won) {
                    const auto &result = *career->campaign_result;
                    key = "desc_victory " + std::to_string(6 - result.stars);
                    if (result.stars > 1 && result.awarded_medals == 0)
                        key += " no award";
                } else
                    key = s.battle.round >= s.battle.round_limit ? "desc_failure 2" : "desc_failure 1";
                if (catalog.definitions.commanders.contains(commander))
                    out << ",\"resultDialogue\":{\"commander\":" << commander
                        << ",\"left\":true,\"text\":" << json_quote(label(key)) << '}';
            }
        }
        const char *entry_mode_str =
            s.battle.entry_mode == ConquestEntryMode::hegemony_objectives ? "hegemony"
            : s.battle.entry_mode == ConquestEntryMode::global_conquest ? "global_conquest"
                                                                        : "classic";
        out << ",\"playerCountry\":" << player_country << ",\"playerGroup\":" << player_group
            << ",\"entryMode\":" << json_quote(entry_mode_str);
        if (s.battle.entry_mode == ConquestEntryMode::hegemony_objectives) {
            const auto prog = evaluate_hegemony_progress(s.position, s.battle);
            out << ",\"hegemony\":{\"version\":" << s.battle.hegemony.goal_version
                << ",\"controlled\":" << prog.controlled << ",\"total\":" << prog.total
                << ",\"holdCurrent\":" << prog.hold_current << ",\"holdRequired\":" << prog.hold_required
                << ",\"achieved\":" << (prog.achieved ? "true" : "false")
                << ",\"achievedRound\":" << prog.achieved_round
                << ",\"continuing\":" << (prog.continuing ? "true" : "false")
                << ",\"tiles\":[";
            for (std::size_t ti = 0; ti < s.battle.hegemony.required_tiles.size(); ++ti) {
                if (ti) out << ',';
                out << s.battle.hegemony.required_tiles[ti];
            }
            out << "]}";
        }
        if (!s.battle.command_centers.empty()) {
            out << ",\"fronts\":[";
            bool first = true;
            for (const auto& [id,nation] : s.position.countries) {
                const auto& order = nation.front;
                if (order.target < 0 || nation.territory_order.empty()) continue;
                if (s.position.city_industry && player_country >= 0 &&
                    id != player_country && !countries_allied(s.position, player_country, id)) {
                    continue; // Never leak enemy private plans or campaign intent.
                }
                if (!first) out << ',';
                first = false;
                int reserve_tile=-1, transport_tile=-1, ship_tile=-1;
                if (order.reserve_unit || order.expedition_transport || order.expedition_ship) {
                    for (int tile : formation_tiles(s.position, id)) {
                        const auto& unit=s.position.tiles[tile].unit;
                        if (!unit || !unit->identity) continue;
                        if (unit->identity==order.reserve_unit && s.position.tiles.at(order.reserve_city).country==id)
                            reserve_tile=tile;
                        if (unit->identity==order.expedition_transport) transport_tile=tile;
                        if (unit->identity==order.expedition_ship) ship_tile=tile;
                    }
                }
                out << '[' << json_quote(label("name_" + nation.name)) << ','
                    << static_cast<int>(order.mission) << ',' << order.target << ',' << order.sector
                    << ',' << order.issued_round << ',' << (reserve_tile>=0 ? order.reserve_city : -1)
                    << ',' << reserve_tile << ',' << transport_tile << ',' << ship_tile;
                if (targets_hostile_fleet(s.position,id,order)) {
                    const auto& target=s.position.tiles.at(order.target);
                    const auto& flag=s.position.countries.at(*target.force_country());
                    const auto category=catalog.definitions.armies.at(target.unit->definition_index).category;
                    out << ',' << json_quote(label("name_"+flag.name) + (category==ArmyCategory::navy ? "舰队" : "运输船"));
                }
                out << ']';
            }
            out << ']';
            if (s.position.city_industry && player_country >= 0) {
                out << ",\"friendlyDirectives\":[";
                bool first_dir = true;
                for (const auto& [id, nation] : s.position.countries) {
                    if (nation.territory_order.empty()) continue;
                    if (id != player_country && !countries_allied(s.position, player_country, id)) continue;
                    const std::string cname = label("name_" + nation.name);
                    std::map<std::uint64_t, int> unit_tiles;
                    for (const int tile : formation_tiles(s.position, id)) {
                        const auto& unit = s.position.tiles[tile].unit;
                        if (unit && unit->identity) unit_tiles.emplace(unit->identity, tile);
                    }
                    auto emit_dir = [&](const TheaterDirective& dir) {
                        if (dir.sector < 0 || static_cast<std::size_t>(dir.sector) >= s.battle.command_centers.size()) return;
                        if (!first_dir) out << ',';
                        first_dir = false;
                        out << "{\"country\":" << id
                            << ",\"countryName\":" << json_quote(cname)
                            << ",\"sector\":" << dir.sector
                            << ",\"centerTile\":" << s.battle.command_centers[dir.sector]
                            << ",\"mission\":" << static_cast<int>(dir.mission)
                            << ",\"target\":" << dir.target
                            << ",\"leadCommander\":" << dir.lead_commander_id
                            << ",\"supportSector\":" << nation.support_sector
                            << ",\"reserves\":[";
                        bool first_reserve = true;
                        for (const auto identity : dir.assigned_reserves) {
                            if (!first_reserve) out << ',';
                            first_reserve = false;
                            const auto found = unit_tiles.find(identity);
                            const int tile = found != unit_tiles.end() ? found->second : -1;
                            out << "{\"id\":" << identity << ",\"tile\":" << tile
                                << ",\"status\":" << json_quote(theater_reserve_status(dir, identity, tile)) << '}';
                        }
                        out << "]}";
                    };
                    if (!nation.theater_directives.empty()) {
                        for (const auto& [sector, dir] : nation.theater_directives) emit_dir(dir);
                    } else if (nation.front.target >= 0) {
                        TheaterDirective front;
                        front.sector = nation.front.sector;
                        front.mission = nation.front.mission;
                        front.target = nation.front.target;
                        if (nation.front.reserve_unit) front.assigned_reserves.push_back(nation.front.reserve_unit);
                        emit_dir(front);
                    }
                }
                out << "],\"supportSectors\":[";
                bool first_sup = true;
                for (const auto& [id, nation] : s.position.countries) {
                    if (nation.territory_order.empty() || nation.support_sector < 0) continue;
                    if (id != player_country && !countries_allied(s.position, player_country, id)) continue;
                    if (static_cast<std::size_t>(nation.support_sector) >= s.battle.command_centers.size()) continue;
                    if (!first_sup) out << ',';
                    first_sup = false;
                    out << "{\"country\":" << id
                        << ",\"countryName\":" << json_quote(label("name_" + nation.name))
                        << ",\"sector\":" << nation.support_sector
                        << ",\"centerTile\":" << s.battle.command_centers[static_cast<std::size_t>(nation.support_sector)]
                        << ",\"money\":" << nation.support_grant.money
                        << ",\"industry\":" << nation.support_grant.industry << '}';
                }
                out << "],\"disruptedTiles\":[";
                bool first_dis = true;
                for (int ti = 0; ti < s.position.grid.tile_count(); ++ti) {
                    const auto& cell = s.position.tiles[static_cast<std::size_t>(ti)];
                    if (!cell.industry_disrupted || !cell.country) continue;
                    const int owner = *cell.country;
                    if (owner != player_country && !countries_allied(s.position, player_country, owner)) continue;
                    if (!first_dis) out << ',';
                    first_dis = false;
                    out << ti;
                }
                out << ']';
            }
        }
        out << ",\"visualCountries\":{";
        bool first_country = true;
        for (const auto &[id, visual_country] : s.position.countries) {
            if (!first_country)
                out << ',';
            first_country = false;
            out << json_quote(std::to_string(id)) << ':' << json_quote(uniform_nation(s,visual_country));
        }
        out << "},\"promptText\":" << json_quote(prompt);
        write_display_tiles(out, s, previous_revision);
        bool first = true;
        auto list = [&](const char *name, const std::vector<int> &ids) {
            out << "],\"" << name << "\":[";
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (i)
                    out << ',';
                out << ids[i];
            }
        };
        const auto movement = selected_movement();
        list("moves", movement.destinations);
        const auto attackable = targets();
        list("targets", attackable);
        std::vector<int> steady_targets;
        out << "],\"moveParents\":[";
        for (std::size_t i = 0; i < movement.nodes.size(); ++i) {
            if (i) out << ',';
            const auto &node = movement.nodes[i];
            out << '[' << node.tile << ',' << node.parent << ']';
        }
        std::vector<std::pair<int, TacticalTargetForecast>> target_forecasts;
        out << "],\"counterattackPreviews\":{";
        if (!tutorial) {
            for (std::size_t i = 0; i < attackable.size(); ++i) {
                if (i) out << ',';
                const int defender = attackable[i];
                const auto status = counterattack_status(s.position, catalog.definitions, selected, defender);
                std::string message = counterattack_message(status);
                const auto exchange = resolve_damage_exchange(s.position, catalog.definitions, selected, defender);
                if (auto profile = steady_attack_profile(exchange)) {
                    steady_targets.push_back(defender);
                    message += "\n求稳伤害 " + std::to_string(profile->minimum) + " 至 " + std::to_string(profile->maximum);
                    if (exchange.defender.has_skill_32) message += "，防御战术发动时为1";
                    message += "。长按「返回战场」执行求稳攻击，轻点返回。";
                }
                const auto tf = compute_tactical_forecast(s.position, catalog.definitions, selected, defender);
                target_forecasts.emplace_back(defender, tf);
                if (s.position.dynamic_battlefield) {
                    message += "\n战果预判：均伤 -" + std::to_string(tf.avg_dealt) + "（区间 " +
                               std::to_string(tf.min_dealt) + "~" + std::to_string(tf.max_dealt) +
                               "）｜预计战损 -" + std::to_string(tf.avg_taken);
                    if (tf.kill_percent > 0) {
                        message += "｜歼灭率 " + std::to_string(tf.kill_percent) + "%";
                    }
                    if (tf.trench_defense_pct > 0) {
                        message += "｜敌工事减伤 " + std::to_string(tf.trench_defense_pct) + "%" +
                                   (tf.connected_line ? "(连贯防线)" : "");
                    }
                    if (tf.city_defense_pct > 0) {
                        message += "｜敌城防减伤 " + std::to_string(tf.city_defense_pct) + "%";
                    }
                    if (tf.flank_envelopment) {
                        message += "｜双翼夹击";
                    }
                    if (tf.lanchester_pct != 100) {
                        const int tenths = (tf.lanchester_pct + 5) / 10;
                        message += "｜局部火力比 " + std::to_string(tenths / 10) + "." +
                                   std::to_string(tenths % 10) + "x";
                    }
                    if (tf.breaches_tier) {
                        message += "｜击穿防御档位";
                    }
                    if (tf.trench_durability_drop > 0) {
                        message += "\n破障预估：削减敌工事耐久 -" + std::to_string(tf.trench_durability_drop) + "%";
                    }
                    if (tf.city_durability_drop > 0) {
                        message += "\n轰城预估：削减敌城防耐久 -" + std::to_string(tf.city_durability_drop) + "%";
                    }
                }
                out << json_quote(std::to_string(defender)) << ':' << json_quote(message);
            }
        }
        out << "},\"steadyTargets\":[";
        for (std::size_t i = 0; i < steady_targets.size(); ++i) {
            if (i) out << ',';
            out << steady_targets[i];
        }
        out << "],\"tacticalForecasts\":{";
        for (std::size_t i = 0; i < target_forecasts.size(); ++i) {
            if (i) out << ',';
            const auto &[defender, tf] = target_forecasts[i];
            out << json_quote(std::to_string(defender)) << ":["
                << tf.avg_dealt << ',' << tf.avg_taken << ',' << tf.kill_percent << ','
                << tf.grade << ',' << tf.trench_durability_drop << ',' << tf.city_durability_drop << ','
                << tf.lanchester_pct << ',' << (tf.breaches_tier ? 1 : 0) << ']';
        }
        out << '}';
        if (!s.battle.command_centers.empty() && selected>=0 && human() &&
            s.turn.prompt==TurnPrompt::none && !s.battle.player_won && (s.position.tiles[selected].country==s.turn.current_country || commands_unit(s.position,s.turn.current_country,selected))) {
            const auto& tile=s.position.tiles[selected];
            const auto depot=s.position.depots.find(selected);
            if (tile.unit || tile.construction || depot!=s.position.depots.end()) {
                out << ",\"supply\":{\"status\":";
                std::ostringstream summary;
                if (s.position.city_industry) {
                    const int sector = tile.unit && tile.force_country() == s.turn.current_country ? tile.unit->command_sector : site_sector(s.position,selected);
                    const auto local = sector_funds(s.position,s.turn.current_country,sector);
                    summary << "本区可用 金币 " << local.money << " 工业 " << local.industry;
                    if (country.support_sector == sector)
                        summary << "　本轮国家拨付 金币 " << country.support_grant.money << " 工业 " << country.support_grant.industry;
                    if (tile.industry_disrupted) summary << "　设施易手，等待恢复生产";
                    if (s.position.dynamic_battlefield) {
                        if (tile.construction) {
                            summary << "　人口 " << tile.construction->population
                                    << " 繁荣 " << tile.construction->prosperity
                                    << " 耐久 " << tile.construction->durability << "%";
                        }
                        if (tile.installation) {
                            summary << "　工事耐久 " << tile.installation_durability << "%";
                        }
                    }
                    if (tile.unit) {
                        const auto& unit = *tile.unit;
                        if (unit.supply_cost >= 0) summary << "　上回合有补给，通路成本 " << unit.supply_cost;
                        else if (unit.turns_isolated) summary << "　失联已达 " << unit.turns_isolated << " 回合";
                        else summary << "　本回合结束时结算补给";
                        if (unit.industrial_replacements) summary << "　工业补员 " << unit.industrial_replacements;
                        if (unit.commander) {
                            const auto traits = resolve_commander_traits(catalog.definitions, *unit.commander);
                            if (!traits.style_tag.empty()) summary << "　将风 " << traits.style_tag;
                        }
                    }
                    for (const auto& [pair_key, rel] : s.position.diplomacy) {
                        (void)pair_key;
                        if (rel.aid_until_round < s.battle.round ||
                            (rel.aid_commitment.money <= 0 && rel.aid_commitment.industry <= 0)) continue;
                        if (rel.aid_recipient == s.turn.current_country && s.position.countries.contains(rel.aid_donor)) {
                            summary << "　受援(" << label("name_" + uniform_nation(s, s.position.countries.at(rel.aid_donor)))
                                    << ") 金+" << rel.aid_commitment.money << " 工+" << rel.aid_commitment.industry;
                        } else if (rel.aid_donor == s.turn.current_country && s.position.countries.contains(rel.aid_recipient)) {
                            summary << "　援外(" << label("name_" + uniform_nation(s, s.position.countries.at(rel.aid_recipient)))
                                    << ") 金-" << rel.aid_commitment.money << " 工-" << rel.aid_commitment.industry;
                        }
                    }
                    const int honor_count = static_cast<int>(std::count_if(
                        s.position.national_honors.begin(), s.position.national_honors.end(),
                        [&](const NationalHonorAward& h) { return h.country == s.turn.current_country; }));
                    if (honor_count > 0) summary << "　战功勋章 " << honor_count << " 枚";
                }
                if (tile.unit && tile.unit->equipment!=OrdnanceId::none)
                    summary << "装备 " << ordnance_spec(tile.unit->equipment).name_zh << "　";
                if (depot!=s.position.depots.end()) {
                    if (depot->second.production!=OrdnanceId::none)
                        summary << ordnance_spec(depot->second.production).name_zh << "　第 " << depot->second.ready_round << " 回合完工　";
                    for (auto item:field_equipment)
                        if (int n=depot->second.stock[static_cast<int>(item)]; n>0)
                            summary << ordnance_spec(item).name_zh << " 库存 " << n << "　";
                }
                if (tile.unit)
                    for (const auto& cargo:s.position.consignments)
                        if (cargo.recipient==tile.unit->identity) {
                            summary << ordnance_spec(cargo.item).name_zh << " 运输中，现位于地块 " << cargo.tile;
                            if (cargo.waiting_for_route) {
                                summary << "，通路受阻";
                                const int cut=interrupted_link(s.position,cargo);
                                if (cut>=0) summary << "，上次运路在地块 " << cut << " 被截断";
                            }
                            summary << "　";
                        }
                out << json_quote(summary.str()) << ",\"orders\":[";
                bool first=true;
                if (!s.position.city_industry) for (auto item:field_equipment) {
                    const auto& spec=ordnance_spec(item);
                    if (can_manufacture(s.position,s.turn.current_country,selected,item)) {
                        if (!first) out << ',';
                        first=false;
                        std::ostringstream description;
                        description << "制造 " << spec.name_zh << "　金 " << spec.cost_money << " 工 " << field_industry_cost(s.position.countries.at(s.turn.current_country),item)
                                    << "　" << spec.build_rounds << " 回合";
                        out << "[11," << static_cast<int>(item) << ',' << json_quote(description.str()) << ']';
                    }
                    if (!tile.unit || tile.unit->equipment!=OrdnanceId::none ||
                        !fits_field_unit(item,catalog.definitions.armies.at(tile.unit->definition_index).category)) continue;
                    if (std::any_of(s.position.consignments.begin(),s.position.consignments.end(),
                                    [&](const auto& c){return c.recipient==tile.unit->identity;})) continue;
                    const auto path=find_supply_route(s.position,s.turn.current_country,selected,item);
                    if (path.empty()) continue;
                    if (!first) out << ',';
                    first=false;
                    std::ostringstream description;
                    description << "配发 " << spec.name_zh << "　出库地块 " << path.front() << "　"
                                << (path.size()-1) << " 格路程";
                    out << "[12," << static_cast<int>(item) << ',' << json_quote(description.str()) << ']';
                }
                if (s.position.dynamic_battlefield && can_repair_construction(s.position, s.turn.current_country, selected)) {
                    const auto repair_cost = repair_construction_cost(*tile.construction);
                    if (!first) out << ',';
                    first = false;
                    std::ostringstream description;
                    description << "抢修设施 (+35%耐久)　金 " << repair_cost.money << " 工 " << repair_cost.industry;
                    out << "[17," << selected << ',' << json_quote(description.str()) << ']';
                }
                out << ']';
                if (!s.position.city_industry && tile.construction && tile.construction->type==0 && tile.country==s.turn.current_country) {
                    out << ",\"development\":[";
                    const auto& nation=s.position.countries.at(s.turn.current_country);
                    for (auto track:reform_tracks) {
                        const int key=static_cast<int>(track), level=nation.reform_level(track);
                        const auto cost=reform_cost(level+1);
                        if (key) out << ',';
                        std::ostringstream label;
                        label << reform_track_name_zh(track) << "  " << level << "级";
                        if (level<maximum_reform_level) label << " → " << level+1 << "级  金 " << cost.money << " 工 " << cost.industry;
                        out << '[' << key << ',' << json_quote(label.str()) << ','
                            << can_develop(s.position,s.turn.current_country,selected,track) << ','
                            << json_quote(reform_track_name_zh(track)) << ',' << level << ',' << cost.money << ','
                            << cost.industry << ',' << maximum_reform_level << ']';
                    }
                    out << ']';
                }
                out << '}';
            }
        }
        out << ",\"cards\":[";
        first = true;
        if (selected >= 0 && human() && s.turn.prompt == TurnPrompt::none && !s.battle.player_won) {
            for (const auto &[id, card] : catalog.definitions.cards) {
                if (!can_place_card(s.position, catalog.definitions, s.turn.current_country, id, selected))
                    continue;
                const auto price = card_cost(catalog.definitions, id, &s.position.tiles.at(selected));
                if (!first)
                    out << ',';
                first = false;
                out << '[' << id << ',' << card.army_type << ',' << card.grade << ',' << price.money << ','
                    << price.industry << ',' << price.food << ','
                    << can_play_card(s.position, catalog.definitions, s.turn.current_country, id, selected);
                if (card.army_type >= 0) {
                    const auto* profile = find_army(catalog.definitions,
                        s.position.countries.at(s.turn.current_country).army_country_name, card.army_type, card.grade);
                    if (!profile) throw std::runtime_error("招募部队定义缺失");
                    const auto& army = catalog.definitions.armies.at(profile->definition_index);
                    out << ',' << army.minimum_attack << ',' << army.maximum_attack << ',' << army.base_strength
                        << ',' << army.consumption << ',' << army.maximum_range << ',' << army.movement;
                }
                const int paying_sector = s.position.tiles[selected].unit && id != 44 ?
                    s.position.tiles[selected].unit->command_sector : site_sector(s.position,selected);
                const auto remaining = balance_after_card(sector_funds(s.position,s.turn.current_country,paying_sector), id, price);
                out << ",{\"remaining\":[" << remaining.money << ',' << remaining.industry << ',' << remaining.food
                    << "],\"cooldown\":" << country.card_cooldowns.at(id) << "}]";
            }
        }
        out << "],\"battleShop\":" << battle_shop_json(career, game.has_value(), selected, items) << ",\"trades\":[";
        if (human() && s.turn.prompt == TurnPrompt::none && !s.battle.player_won &&
            market_available(s.position, s.turn.current_country, selected, s.battle.game_mode)) {
            for (int offer = 0; offer < 8; ++offer) {
                const auto quote = quote_trade(s.position, s.turn.current_country, selected, offer);
                if (offer) out << ',';
                out << '[' << offer << ',' << quote.cost.money << ',' << quote.cost.industry << ','
                    << quote.cost.food << ',' << quote.received.money << ',' << quote.received.industry << ','
                    << quote.received.food << ',' << quote.affordable << ']';
            }
        }
        out << "],\"tavern\":[";
        first = true;
        for (const auto &tavern : s.battle.taverns)
            if (tavern.tile == selected) {
                for (int i = 0; i < tavern.count; ++i) {
                    if (!first)
                        out << ',';
                    first = false;
                    const auto &offer = tavern.offers[i];
                    out << '[' << i << ',' << offer.commander << ',' << offer.money << ',' << offer.industry << ','
                        << offer.medals << ',' << offer.available_round << ','
                        << (human() && s.turn.prompt == TurnPrompt::none && !s.battle.player_won &&
                            s.position.tiles.at(selected).country == s.turn.current_country &&
                            can_purchase_tavern_commander(s.position, s.battle, s.headquarters, selected, i))
                        << ',' << inspect_commander(make_scenario_commander(catalog.definitions, offer.commander), -1)
                        << ']';
                }
            }
        out << "],\"consumables\":[";
        first = true;
        if (!game && career)
            for (const auto &slot : career->inventory.slots) {
                if (!runtime::can_use_inventory_item(*career, catalog.definitions, selected, slot.item))
                    continue;
                if (!first)
                    out << ',';
                first = false;
                const auto &item = catalog.definitions.items.at(slot.item);
                out << '[' << slot.item << ',' << slot.quantity << ',' << item.function << ',' << item.value
                    << ']';
            }
        out << "],\"itemOffers\":[";
        for (int id = 11; id <= 15; ++id) {
            int quantity = 0;
            if (career)
                for (const auto &slot : career->inventory.slots)
                    if (slot.item == id)
                        quantity = slot.quantity;
            if (id != 11)
                out << ',';
            out << '[' << id << ',' << quantity << ','
                << (!game && career &&
                    runtime::can_use_inventory_item(*career, catalog.definitions, selected, id))
                << ']';
        }
        out << ']';
        if (!s.battle.command_centers.empty() && s.position.city_industry) {
            out << ",\"diplomacySummary\":[";
            bool first_rel = true;
            if (player_country >= 0) {
                for (const auto& [other_id, other] : s.position.countries) {
                    if (other_id == player_country || other.territory_order.empty()) continue;
                    const auto rel_it = s.position.diplomacy.find(make_diplomatic_key(player_country, other_id));
                    if (rel_it == s.position.diplomacy.end()) continue;
                    const auto& rel = rel_it->second;
                    if (!first_rel) out << ',';
                    first_rel = false;
                    out << "{\"country\":" << other_id
                        << ",\"code\":" << json_quote(uniform_nation(s, other))
                        << ",\"name\":" << json_quote(label("name_" + other.name))
                        << ",\"status\":" << json_quote(diplomatic_status_name(rel.status))
                        << ",\"sinceRound\":" << rel.since_round
                        << ",\"expiresRound\":" << rel.expires_round
                        << ",\"trust\":" << rel.trust
                        << ",\"aidDonor\":" << rel.aid_donor
                        << ",\"aidRecipient\":" << rel.aid_recipient
                        << ",\"aidMoney\":" << rel.aid_commitment.money
                        << ",\"aidIndustry\":" << rel.aid_commitment.industry
                        << ",\"aidUntilRound\":" << rel.aid_until_round << '}';
                }
            }
            out << "],\"unificationDiplomacy\":[";
            int shown = 0;
            for (auto event = s.position.diplomatic_events.rbegin(); event != s.position.diplomatic_events.rend() && shown < 4; ++event) {
                if (event->actor_a != player_country && event->actor_b != player_country) continue;
                if (event->reason != "unification_pact_ended" && event->reason != "unification_war_declared") continue;
                if (shown++) out << ',';
                out << "{\"round\":" << event->round
                    << ",\"actor\":" << json_quote(label("name_" + s.position.countries.at(event->actor_a).name))
                    << ",\"partner\":" << json_quote(label("name_" + s.position.countries.at(event->actor_b).name))
                    << ",\"war\":" << (event->new_status == DiplomaticStatus::war ? "true" : "false") << '}';
            }
            out << "],\"honors\":[";
            for (std::size_t i = 0; i < s.position.national_honors.size(); ++i) {
                if (i) out << ',';
                const auto& h = s.position.national_honors[i];
                const std::string c_name = s.position.countries.contains(h.country)
                    ? label("name_" + s.position.countries.at(h.country).name)
                    : "";
                out << "{\"awardId\":" << json_quote(h.award_id)
                    << ",\"title\":" << json_quote(h.title)
                    << ",\"provenance\":" << json_quote(h.provenance == HonorProvenance::historical ? "historical" : "game_original")
                    << ",\"sourceNote\":" << json_quote(h.source_note)
                    << ",\"roundAwarded\":" << h.round_awarded
                    << ",\"country\":" << h.country
                    << ",\"countryName\":" << json_quote(c_name)
                    << ",\"commanderId\":" << h.commander_id
                    << ",\"factSummary\":" << json_quote(h.fact_summary) << '}';
            }
            out << ']';
        }
        if (s.position.dynamic_battlefield && !tutorial) {
            std::vector<int> ready_tiles;
            std::vector<int> repair_tiles;
            if (human() && s.turn.prompt == TurnPrompt::none && !s.battle.player_won &&
                s.position.countries.contains(s.turn.current_country)) {
                std::set<int> seen_ready;
                const auto consider_ready = [&](int tid) {
                    if (tid < 0 || static_cast<std::size_t>(tid) >= s.position.tiles.size()) return;
                    if (!seen_ready.insert(tid).second) return;
                    const auto &t = s.position.tiles[static_cast<std::size_t>(tid)];
                    if (!t.unit || !commands_unit(s.position, s.turn.current_country, tid)) return;
                    if (t.unit->movement > 0 || (!t.unit->attack_blocked && t.unit->attack_available_cached)) {
                        ready_tiles.push_back(tid);
                    }
                };
                for (const int tid : country.territory_order) {
                    consider_ready(tid);
                    if (tid >= 0 && static_cast<std::size_t>(tid) < s.position.tiles.size()) {
                        const auto &t = s.position.tiles[static_cast<std::size_t>(tid)];
                        if (t.construction && t.construction->durability < 70 &&
                            can_repair_construction(s.position, s.turn.current_country, tid)) {
                            repair_tiles.push_back(tid);
                        }
                    }
                }
                for (const int tid : s.position.guest_tiles) {
                    consider_ready(tid);
                }
            }
            out << ",\"advisorBrief\":{\"readyTiles\":[";
            for (std::size_t i = 0; i < ready_tiles.size(); ++i) {
                if (i) out << ',';
                out << ready_tiles[i];
            }
            out << "],\"repairTiles\":[";
            for (std::size_t i = 0; i < repair_tiles.size(); ++i) {
                if (i) out << ',';
                out << repair_tiles[i];
            }
            out << "],\"isolatedUnits\":[";
            bool first_iso = true;
            for (int tid = 0; tid < static_cast<int>(s.position.tiles.size()); ++tid) {
                const auto &t = s.position.tiles[static_cast<std::size_t>(tid)];
                if (!t.active || !t.unit || t.unit->turns_isolated <= 0) continue;
                int side = 2;
                if (const auto fc = t.force_country()) {
                    if (player_country >= 0) {
                        side = (*fc == player_country) ? 0
                             : countries_allied(s.position, player_country, *fc) ? 1 : 2;
                    }
                }
                if (!first_iso) out << ',';
                first_iso = false;
                out << '[' << tid << ',' << t.unit->turns_isolated << ',' << side << ']';
            }
            out << "],\"hotspots\":[";
            if (s.position.dynamic_battlefield && player_country >= 0) {
                const auto hotspots = rules::compute_tactical_hotspots(s.position, catalog.definitions, player_country);
                for (std::size_t i = 0; i < hotspots.size(); ++i) {
                    if (i) out << ',';
                    out << '[' << hotspots[i].tile << ',' << hotspots[i].kind << ',' << hotspots[i].intensity << ']';
                }
            }
            out << "]}";
        }
        out << '}';
        return env->NewStringUTF(out.str().c_str());
    } catch (const std::exception &error) {
        __android_log_print(ANDROID_LOG_ERROR, "EW4Rebuild", "snapshot: %s", error.what());
        return env->NewStringUTF(("{\"error\":" + json_quote(error.what()) + '}').c_str());
    }
}

extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeSnapshot(JNIEnv *env, jclass) {
    return display_snapshot(env, std::nullopt);
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeDisplaySnapshot(
    JNIEnv *env, jclass, jlong previous_revision) {
    return display_snapshot(env, static_cast<std::uint64_t>(previous_revision));
}

extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeTutorial(JNIEnv *env, jclass,
                                                                                      jstring event,
                                                                                      jstring target,
                                                                                      jint value) {
    return guarded(env, [&] {
        if (!tutorial)
            throw std::runtime_error("当前没有教程");
        const auto kind = utf(env, event);
        if (kind == "exit") {
            const auto carried = session_random();
            apply_career_random(*career, carried);
            idle_battle_random = career->battle ? rules::BattleRandom{} : carried.battle;
            tutorial.reset();
            game.reset();
            current_slot = "@career";
            selected = -1;
            movement_undo.reset();
            presentation_event = "null";
            battle_music.clear();
            notice.clear();
            return;
        }
        if (!tutorial->acknowledge(kind, utf(env, target), value, *game, selected))
            throw std::runtime_error("教程事件与当前步骤不符");
        log_tutorial_state();
        __android_log_print(ANDROID_LOG_INFO, "EW4Tutorial", "cursor=%zu text=%d wait=%s target=%s value=%d",
                            tutorial->cursor, tutorial->text, tutorial->waiting().name.c_str(),
                            tutorial->waiting().target.c_str(), value);
    });
}
