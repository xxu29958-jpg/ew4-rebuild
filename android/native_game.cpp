#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/new_game.hpp"
#include <algorithm>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <chrono>
#include <filesystem>
#include <jni.h>
#include <set>
#include <sstream>

namespace {
using namespace ew4;
using namespace rules;
namespace fs = std::filesystem;
AAssetManager *assets = nullptr;
content::CombatCatalog catalog;
std::map<std::string, std::string> strings;
std::set<std::string> scenarios;
std::string pack_id, current_slot;
fs::path saves;
std::optional<runtime::GameState> game;
std::uint64_t generation = 0;
int selected = -1;
std::string notice;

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
std::string json_quote(std::string_view value) {
    std::string result = "\"";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') {
            result += '\\';
            result += static_cast<char>(c);
        } else if (c == '\n')
            result += "\\n";
        else if (c == '\r')
            result += "\\r";
        else if (c == '\t')
            result += "\\t";
        else if (c >= 32)
            result += static_cast<char>(c);
    }
    return result + '"';
}
std::string label(const std::string &key) {
    const auto found = strings.find(key);
    return found == strings.end() ? key : found->second;
}
runtime::GameState &state() {
    if (!game)
        throw std::runtime_error("No active game");
    return *game;
}
bool human() {
    const auto &s = state();
    return !s.position.countries.at(s.turn.current_country).ai_controlled;
}
void player_gate() {
    const auto &s = state();
    if (!human() || s.ai.submitted || s.turn.prompt != TurnPrompt::none || s.battle.player_won)
        throw std::runtime_error("当前不能执行玩家行动");
}
void persist() {
    generation = persistence::save_game(saves / current_slot, state(), catalog.definitions, generation);
    __android_log_print(ANDROID_LOG_INFO, "EW4Rebuild", "saved generation=%llu round=%d country=%d",
                        static_cast<unsigned long long>(generation), state().battle.round,
                        state().turn.current_country);
}
std::vector<int> moves() {
    const auto &s = state();
    if (selected < 0 || !human() || s.turn.prompt != TurnPrompt::none || s.battle.player_won)
        return {};
    const auto &tile = s.position.tiles.at(selected);
    if (tile.country != s.turn.current_country || !tile.unit || tile.unit->movement <= 0 ||
        tile.unit->morale == -3)
        return {};
    return query_movement(s.position, catalog.definitions, selected, {s.turn.current_country, true, -1})
        .destinations;
}
std::vector<int> targets() {
    const auto &s = state();
    if (selected < 0 || !human() || s.turn.prompt != TurnPrompt::none || s.battle.player_won ||
        s.position.tiles.at(selected).country != s.turn.current_country)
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
        assets = AAssetManager_fromJava(env, manager);
        saves = fs::path(utf(env, directory)) / "independent-saves";
        fs::create_directories(saves);
        std::istringstream definitions(asset_text("combat-catalog.txt"));
        catalog = content::read_combat_catalog(definitions);
        pack_id = asset_text("content-id.txt");
        std::istringstream index(asset_text("scenario-files.txt"));
        for (std::string line; std::getline(index, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (!line.empty())
                scenarios.insert(line);
        }
        std::istringstream text(asset_text("strings.ini"));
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
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeStart(JNIEnv *env, jclass,
                                                                                   jstring filename, jint player) {
    return guarded(env, [&] {
        const auto name = utf(env, filename);
        if (!scenarios.contains(name))
            throw std::runtime_error("Unknown scenario");
        if (name.starts_with("multiplay"))
            throw std::runtime_error("联机模式尚未接入");
        const auto battle = reference::read_battle_data(read_asset(name), reference::PayloadKind::scenario);
        const auto world =
            reference::read_world_map(read_asset(battle.header.map_id() == 1 ? "europe.bin" : "america.bin"));
        const int mode = name.starts_with("conquest") ? 2 : name.starts_with("tutorial") ? 4 : 1;
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        auto next =
            runtime::new_game(battle, world, catalog, pack_id, mode, player, static_cast<std::uint32_t>(stamp));
        const auto slot = name + "-" + std::to_string(stamp);
        if (!fs::create_directory(saves / slot))
            throw std::runtime_error("Cannot create fresh save slot");
        const auto written = persistence::save_game(saves / slot, next, catalog.definitions, 0);
        game = std::move(next);
        current_slot = slot;
        generation = written;
        selected = -1;
        notice = "新开局已保存";
        log_position("new-game");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeResume(JNIEnv *env, jclass,
                                                                                    jstring slot) {
    return guarded(env, [&] {
        const auto name = utf(env, slot);
        if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
            name.find("..") != std::string::npos)
            throw std::runtime_error("Invalid save slot");
        auto loaded = persistence::load_game(saves / name, pack_id, catalog.definitions);
        if (!loaded.saved)
            throw std::runtime_error(loaded.interrupted_write_present ? "上次写入未完成，没有已提交进度"
                                                                      : "没有可恢复进度");
        game = std::move(loaded.saved->state);
        generation = loaded.saved->generation;
        current_slot = name;
        selected = -1;
        notice = loaded.recovered_from_corruption   ? "已从上一份有效记录恢复"
                 : loaded.interrupted_write_present ? "已恢复已提交进度；上次写入未完成"
                                                    : "已恢复进度";
        log_position("resume");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeAction(JNIEnv *env, jclass,
                                                                                    jint action, jint value) {
    return guarded(env, [&] {
        auto &s = state();
        if (action == 0) {
            persist();
            notice = "进度已保存";
            return;
        }
        if (action == 1) {
            s.position.grid.require_tile(value);
            const auto attacks = targets(), destinations = moves();
            if (std::find(attacks.begin(), attacks.end(), value) != attacks.end()) {
                player_gate();
                const auto result = execute_attack(s.position, catalog.definitions,
                                                   {s.turn.current_country, selected, value, false}, s.battle,
                                                   s.headquarters, s.battle_random, s.platform_random);
                if (result.status != AttackStatus::applied)
                    throw std::runtime_error("此攻击尚无法结算，原局面已保留");
                notice = "攻击：造成 " + std::to_string(result.main_damage.damage_to_defender) + "，反击 " +
                         std::to_string(result.main_damage.damage_to_attacker);
                log_position("player-attack");
                persist();
            } else if (std::find(destinations.begin(), destinations.end(), value) != destinations.end()) {
                player_gate();
                const auto result =
                    execute_movement(s.position, catalog.definitions, s.turn.current_country, selected, value,
                                     s.battle, s.battle_random, false, &s.headquarters);
                if (result.status != MovementStatus::applied)
                    throw std::runtime_error("此移动尚无法结算，原局面已保留");
                selected = value;
                notice = "移动完成";
                log_position("player-move");
                persist();
            } else
                selected = value;
        } else if (action == 2) {
            player_gate();
            advance_battle_turn(s.position, catalog.definitions, s.battle, s.turn, s.battle_random);
            selected = -1;
            notice = "回合推进";
            log_position("end-turn");
            persist();
        } else if (action == 3) {
            acknowledge_turn_prompt(s.position, catalog.definitions, s.battle, s.turn, s.battle_random);
            persist();
        } else if (action == 4) {
            player_gate();
            if (selected < 0 ||
                !can_play_card(s.position, catalog.definitions, s.turn.current_country, value, selected))
                throw std::runtime_error("当前不能购买此项");
            if (!execute_card_purchase(s.position, catalog.definitions, s.turn.current_country, value, selected)
                     .purchased)
                throw std::runtime_error("购买未成功，资源未扣除");
            notice = "购买完成";
            log_position("player-card");
            persist();
        } else if (action == 5) {
            if (s.turn.prompt != TurnPrompt::none || s.battle.player_won || human())
                return;
            if (s.ai.submitted) {
                const auto settled = settle_ai_command(s.position, catalog.definitions, s.battle, s.turn,
                                                       s.headquarters, s.ai, s.battle_random, s.platform_random);
                if (const auto *purchase = std::get_if<CardPurchaseResult>(&settled.action);
                    purchase && !purchase->purchased) {
                    notice = "敌军购买被规则拒绝，继续行动";
                    __android_log_print(ANDROID_LOG_INFO, "EW4Rebuild",
                                        "AI purchase rejected country=%d card=%d target=%d",
                                        settled.command.country, settled.command.card, settled.command.target);
                }
            } else {
                (void)report_next_elimination(s.position, s.battle, false);
                advance_ai_tick(s.position, catalog.definitions, s.battle, s.turn, s.headquarters, s.ai, s.bounds,
                                s.battle_random, s.platform_random, false);
            }
            log_position("ai-step");
            if (human() || s.battle.player_won) {
                notice = "敌军回合结束";
                persist();
            }
        } else if (action == 6) {
            player_gate();
            if (selected < 0 || s.position.tiles.at(selected).country != s.turn.current_country ||
                !execute_tavern_purchase(s.position, catalog.definitions, s.battle, s.headquarters, selected,
                                         value))
                throw std::runtime_error("当前不能招募此将领");
            notice = "将领已上阵";
            persist();
        } else
            throw std::runtime_error("Unknown action");
    });
}
extern "C" JNIEXPORT jstring JNICALL Java_org_ew4_rebuild_MainActivity_nativeSnapshot(JNIEnv *env, jclass) {
    try {
        if (!game)
            return env->NewStringUTF("{}");
        const auto &s = state();
        const auto &country = s.position.countries.at(s.turn.current_country);
        std::ostringstream out;
        out << "{\"slot\":" << json_quote(current_slot) << ",\"round\":" << s.battle.round
            << ",\"country\":" << json_quote(label("name_" + country.name))
            << ",\"countryId\":" << s.turn.current_country << ",\"money\":" << country.resources.money
            << ",\"industry\":" << country.resources.industry << ",\"food\":" << country.resources.food
            << ",\"ai\":" << (country.ai_controlled ? "true" : "false")
            << ",\"prompt\":" << static_cast<int>(s.turn.prompt) << ",\"selected\":" << selected
            << ",\"generation\":" << generation << ",\"notice\":" << json_quote(notice)
            << ",\"width\":" << s.position.grid.width << ",\"bounds\":[" << s.bounds.left << ',' << s.bounds.top
            << ',' << s.bounds.right << ',' << s.bounds.bottom << ']'
            << ",\"ended\":" << (s.battle.player_won ? (*s.battle.player_won ? "1" : "0") : "-1");
        std::string prompt;
        if (selected >= 0) {
            const auto &unit = s.position.tiles.at(selected).unit;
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
        }
        out << ",\"promptText\":" << json_quote(prompt) << ",\"tiles\":[";
        bool first = true;
        for (std::size_t id = 0; id < s.position.tiles.size(); ++id) {
            const auto &t = s.position.tiles[id];
            if (!t.active)
                continue;
            if (!first)
                out << ',';
            first = false;
            const auto *unit = t.unit ? &*t.unit : nullptr;
            out << '[' << id << ',' << t.terrain_id << ',' << (t.country ? *t.country : -1) << ','
                << (t.country ? s.position.countries.at(*t.country).relationship_group : 5) << ','
                << (unit ? static_cast<int>(catalog.definitions.armies.at(unit->definition_index).category) : -1)
                << ',' << (unit ? unit->strength : 0) << ',' << (unit ? unit->maximum_strength : 0) << ','
                << (unit ? unit->movement : 0) << ',' << (unit && unit->attack_blocked ? 1 : 0) << ','
                << (t.construction ? t.construction->type : -1) << ','
                << (t.construction ? t.construction->level : 0) << ','
                << (unit && unit->commander ? unit->commander->definition_id : -1) << ',' << t.objective << ','
                << t.vegetation << ',' << t.fire << ']';
        }
        auto list = [&](const char *name, const std::vector<int> &ids) {
            out << "],\"" << name << "\":[";
            for (std::size_t i = 0; i < ids.size(); ++i) {
                if (i)
                    out << ',';
                out << ids[i];
            }
        };
        list("moves", moves());
        list("targets", targets());
        out << "],\"cards\":[";
        first = true;
        if (selected >= 0 && human() && s.turn.prompt == TurnPrompt::none && !s.battle.player_won) {
            for (const auto &[id, card] : catalog.definitions.cards) {
                if (!can_play_card(s.position, catalog.definitions, s.turn.current_country, id, selected))
                    continue;
                const auto price = card_cost(catalog.definitions, id, &s.position.tiles.at(selected));
                if (!first)
                    out << ',';
                first = false;
                out << '[' << id << ',' << card.army_type << ',' << card.grade << ',' << price.money << ','
                    << price.industry << ']';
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
                        << offer.medals << ',' << offer.available_round << ']';
                }
            }
        out << "]}";
        return env->NewStringUTF(out.str().c_str());
    } catch (const std::exception &error) {
        __android_log_print(ANDROID_LOG_ERROR, "EW4Rebuild", "snapshot: %s", error.what());
        return env->NewStringUTF(("{\"error\":" + json_quote(error.what()) + '}').c_str());
    }
}
