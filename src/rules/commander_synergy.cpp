#include "rules/commander_synergy.hpp"

#include <algorithm>
#include <limits>
#include <sstream>

namespace ew4::rules {
namespace {
std::int8_t clamp_trait(int v) { return static_cast<std::int8_t>(std::clamp(v, -2, 2)); }

int unit_sector(const CombatSnapshot& board, int tile, const CombatUnitSnapshot& u) {
    return u.command_sector >= 0 ? u.command_sector : site_sector(board, tile);
}

bool is_promo_merit(const MeritEntry& m) noexcept {
    return m.fact_key.starts_with("promo_rank:") || m.fact_key.starts_with("promo_noble:");
}

bool has_honor(const CombatSnapshot& board, int country, int commander_id, std::string_view award_id) {
    for (const auto& h : board.national_honors) {
        if (h.country == country && h.commander_id == commander_id && h.award_id == award_id) return true;
    }
    return false;
}

bool has_country_honor(const CombatSnapshot& board, int country, std::string_view award_id) {
    for (const auto& h : board.national_honors) {
        if (h.country == country && h.award_id == award_id) return true;
    }
    return false;
}

bool matches_country_code(const CombatCountrySnapshot& nation, std::string_view code) {
    return (!nation.name.empty() && nation.name == code) || nation.army_country_name == code;
}

NationalHonorAward make_historical_national_honor(const CombatCountrySnapshot& nation, int country, int commander_id,
                                                  int round, std::string_view summary) {
    if (matches_country_code(nation, "fra")) {
        return NationalHonorAward{
            "fra_legion_honneur",
            "荣誉军团勋章",
            HonorProvenance::historical,
            "史实出处：法兰西1802年设立拿破仑时期荣誉军团制度（Légion d'honneur）",
            round,
            country,
            commander_id,
            std::string(summary),
        };
    }
    if (matches_country_code(nation, "aus")) {
        return NationalHonorAward{
            "aus_maria_theresa",
            "玛丽亚·特蕾莎军事勋章",
            HonorProvenance::historical,
            "史实出处：奥地利1757年设立玛丽亚·特蕾莎军事勋章（Militär-Maria-Theresien-Orden）",
            round,
            country,
            commander_id,
            std::string(summary),
        };
    }
    if (matches_country_code(nation, "gbr")) {
        return NationalHonorAward{
            "gbr_order_of_the_bath",
            "巴斯骑士勋章",
            HonorProvenance::historical,
            "史实出处：大不列颠巴斯骑士勋章制度（Order of the Bath，拿破仑战争期间授予主要将领）",
            round,
            country,
            commander_id,
            std::string(summary),
        };
    }
    if (matches_country_code(nation, "rus")) {
        return NationalHonorAward{
            "rus_st_george",
            "圣乔治军事勋章",
            HonorProvenance::historical,
            "史实出处：俄罗斯帝国1769年设立圣乔治军事勋章（Order of St. George）",
            round,
            country,
            commander_id,
            std::string(summary),
        };
    }
    if (matches_country_code(nation, "pru")) {
        return NationalHonorAward{
            "pru_pour_le_merite",
            "蓝马克斯功勋勋章（Pour le Mérite）",
            HonorProvenance::historical,
            "史实出处：普鲁士1740年设立军事功勋勋章（Pour le Mérite）",
            round,
            country,
            commander_id,
            std::string(summary),
        };
    }
    return NationalHonorAward{
        "orig_theater_command_citation",
        "战区统帅嘉奖令（原创）",
        HonorProvenance::game_original,
        "原创游戏荣誉：《1805》通用战功表彰称号（非史实专有勋章名）",
        round,
        country,
        commander_id,
        std::string(summary),
    };
}
} // namespace

CommanderTraits resolve_commander_traits(const CombatDefinitions& defs, const CommanderSnapshot& commander) {
    if (commander.traits.has_value()) return *commander.traits;

    // Derive deterministic traits from individual ability distribution & combat skills using
    // widened 64-bit arithmetic so extreme codec-valid saved abilities never overflow signed int.
    // Abilities index map: 0 infantry, 1 cavalry, 2 artillery, 3 navy, 4 fort, 5 march/speed, 6 business.
    const std::int64_t inf = commander.abilities[0];
    const std::int64_t cav = commander.abilities[1];
    const std::int64_t art = commander.abilities[2];
    const std::int64_t fort = commander.abilities[4];
    const std::int64_t march = commander.abilities[5];
    const auto clamp_trait64 = [](std::int64_t v) -> std::int8_t {
        return static_cast<std::int8_t>(std::clamp<std::int64_t>(v, -2, 2));
    };

    CommanderTraits t{};
    t.risk_appetite = clamp_trait64((cav + march - 3) / 2 - (fort >= 4 && cav + march <= 4 ? 1 : 0));
    t.concentration_bias = clamp_trait64((art + inf + cav - 6) / 3 - (fort >= 4 && art <= 2 ? 1 : 0));
    t.reserve_threshold = clamp_trait64((fort * 2 - cav - march) / 3);
    t.retreat_threshold = clamp_trait64((fort - cav) / 2);

    if (const auto def_it = defs.commanders.find(commander.definition_id); def_it != defs.commanders.end()) {
        for (int i = 0; i < commander.active_skill_count && i < 4; ++i) {
            const int s = def_it->second.skills[static_cast<std::size_t>(i)];
            if (s == 1 || s == 7 || s == 8) t.risk_appetite = clamp_trait(t.risk_appetite + 1); // march/assault traits
            if (s == 3 || s == 4 || s == 32) t.retreat_threshold = clamp_trait(t.retreat_threshold + 1);
        }
    }

    if (t.risk_appetite >= 1 && t.concentration_bias >= 1) t.style_tag = "锐进集中";
    else if (t.risk_appetite >= 1) t.style_tag = "机动突击";
    else if (t.risk_appetite <= -1 || (fort >= 4 && cav + march <= 4)) t.style_tag = "稳守筑垒";
    else t.style_tag = "均衡统筹";
    return t;
}

int commander_experience_stability(const CommanderSnapshot& commander) noexcept {
    const auto experience = static_cast<std::int64_t>(commander.rank) +
                            commander.rank_experience / 250 + commander.nobility_experience / 150;
    return static_cast<int>(std::clamp<std::int64_t>(experience, 0, 18));
}

SectorCommanderInfluence evaluate_sector_commander_synergy(const CombatSnapshot& board,
                                                                 const CombatDefinitions& defs, int country,
                                                                 int sector) {
    SectorCommanderInfluence out{};
    if (!board.countries.contains(country)) return out;

    std::map<int, std::int64_t> merit_by_commander;
    for (const auto& entry : board.merit_ledger) {
        if (entry.country == country && !is_promo_merit(entry)) {
            merit_by_commander[entry.commander_id] += static_cast<std::int64_t>(entry.merit_points);
        }
    }
    const CommanderSnapshot* best_cmd = nullptr;
    std::int64_t best_merit = 0;
    std::int64_t best_score = std::numeric_limits<std::int64_t>::min();
    for (int tile : formation_tiles(board, country)) {
        const auto& cell = board.tiles[tile];
        if (!cell.unit || !cell.unit->commander) continue;
        if (unit_sector(board, tile, *cell.unit) != sector) continue;
        const auto& cmd = *cell.unit->commander;
        const std::int64_t rank_score = static_cast<std::int64_t>(cmd.rank) * 4 +
                                        static_cast<std::int64_t>(cmd.nobility_rank) * 5 +
                                        static_cast<std::int64_t>(cell.unit->strength) / 25;
        const std::int64_t personal_merit = merit_by_commander[cmd.definition_id];
        if (!best_cmd || rank_score > best_score ||
            (rank_score == best_score && (personal_merit > best_merit ||
             (personal_merit == best_merit && cmd.definition_id < best_cmd->definition_id)))) {
            best_merit = personal_merit;
            best_score = rank_score;
            best_cmd = &cmd;
        }
    }
    if (!best_cmd) return out;

    out.lead_commander_id = best_cmd->definition_id;
    out.traits = resolve_commander_traits(defs, *best_cmd);
    out.nobility_weight = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(best_cmd->nobility_rank) * 2, 0, 18));
    out.experience_stability = commander_experience_stability(*best_cmd);

    const std::int64_t offensive_cap =
        static_cast<std::int64_t>(best_cmd->abilities[0]) + best_cmd->abilities[1] +
        best_cmd->abilities[2] + best_cmd->abilities[3];
    const std::int64_t defensive_cap = static_cast<std::int64_t>(best_cmd->abilities[4]) * 3;
    out.command_alignment = static_cast<int>(std::clamp<std::int64_t>((offensive_cap - defensive_cap) * 2, -12, 18));

    const std::int64_t merit_sum = best_merit + merit_by_commander[-1];
    out.merit_recognition = static_cast<int>(std::clamp<std::int64_t>(merit_sum / 6, 0, 16));

    std::ostringstream oss;
    oss << "c" << out.lead_commander_id << "[" << out.traits.style_tag
        << ",risk=" << static_cast<int>(out.traits.risk_appetite)
        << ",conc=" << static_cast<int>(out.traits.concentration_bias)
        << ",nob=" << out.nobility_weight
        << ",exp=" << out.experience_stability
        << ",cmd=" << out.command_alignment
        << ",merit=" << out.merit_recognition << "]";
    out.attribution_summary = oss.str();
    return out;
}

bool record_war_merit(CombatSnapshot& board, MeritEntry entry) {
    if (entry.fact_key.empty() || entry.country < 0 || entry.merit_points <= 0) return false;
    for (const auto& existing : board.merit_ledger) {
        if (existing.fact_key == entry.fact_key) return false;
    }
    // Auto-link causal_parent_index to the most recent prior war-merit entry for the same
    // commander/unit (or fallback: same country & theater sector) to form emergent narrative arcs.
    if (entry.causal_parent_index < 0 && !board.merit_ledger.empty()) {
        int sector_fallback = -1;
        for (int i = static_cast<int>(board.merit_ledger.size()) - 1; i >= 0; --i) {
            const auto& prev = board.merit_ledger[static_cast<std::size_t>(i)];
            if (prev.country != entry.country || is_promo_merit(prev)) continue;
            const bool same_cmd = entry.commander_id >= 0 && prev.commander_id == entry.commander_id;
            const bool same_unit = entry.unit_identity != 0 && prev.unit_identity == entry.unit_identity;
            if (same_cmd || same_unit) {
                entry.causal_parent_index = i;
                break;
            }
            if (sector_fallback < 0 && entry.sector >= 0 && prev.sector == entry.sector) {
                sector_fallback = i;
            }
        }
        if (entry.causal_parent_index < 0 && sector_fallback >= 0) {
            entry.causal_parent_index = sector_fallback;
        }
    }
    board.merit_ledger.push_back(std::move(entry));
    return true;
}

std::vector<NationalHonorAward> evaluate_national_honors(CombatSnapshot& board, int country, int round) {
    std::vector<NationalHonorAward> newly_awarded;
    if (!board.countries.contains(country)) return newly_awarded;
    const auto& nation = board.countries.at(country);

    int total_merit = 0;
    int primary_cmd = -1;
    std::map<int, int> merit_by_commander;
    std::vector<std::int32_t> country_merit_indices;
    std::map<int, std::vector<std::int32_t>> cmd_merit_indices;
    std::vector<std::int32_t> relief_indices;
    std::vector<std::int32_t> aid_indices;
    std::vector<std::int32_t> objective_indices;
    int allied_support_count = 0;
    int relief_count = 0;
    int objective_count = 0;

    for (std::size_t idx = 0; idx < board.merit_ledger.size(); ++idx) {
        const auto& m = board.merit_ledger[idx];
        if (m.country != country || is_promo_merit(m)) continue;
        const auto i32 = static_cast<std::int32_t>(idx);
        total_merit += m.merit_points;
        country_merit_indices.push_back(i32);
        if (m.commander_id >= 0) {
            merit_by_commander[m.commander_id] += m.merit_points;
            cmd_merit_indices[m.commander_id].push_back(i32);
        }
        if (m.kind == MeritEventKind::allied_support) {
            ++allied_support_count;
            aid_indices.push_back(i32);
        } else if (m.kind == MeritEventKind::city_relieved) {
            ++relief_count;
            relief_indices.push_back(i32);
        } else if (m.kind == MeritEventKind::objective_captured) {
            ++objective_count;
            objective_indices.push_back(i32);
        }
    }

    int best_cmd_merit = -1;
    for (const auto& [cid, pts] : merit_by_commander) {
        if (pts > best_cmd_merit) {
            best_cmd_merit = pts;
            primary_cmd = cid;
        }
    }

    // 0. Organic campaign merit promotions for non-HQ scenario commanders in theater mode:
    // links battlefield merit -> rank/nobility promotion -> higher rank_score -> theater command -> honors!
    if (board.city_industry) {
        for (const auto& [cid, pts] : merit_by_commander) {
            if (cid < 0 || pts < 20) continue;
            int live_tile = -1;
            for (int tile : formation_tiles(board, country)) {
                const auto& u = board.tiles[static_cast<std::size_t>(tile)].unit;
                if (u && u->commander && u->commander->definition_id == cid && !u->commander->headquarters_owned) {
                    live_tile = tile;
                    break;
                }
            }
            if (live_tile < 0) continue;
            auto& u = *board.tiles[static_cast<std::size_t>(live_tile)].unit;
            auto& cmd = *u.commander;
            const int sec = unit_sector(board, live_tile, u);
            if (pts >= 20 && cmd.rank < 14) {
                const std::string key = "promo_rank:" + std::to_string(country) + ":" + std::to_string(cid);
                if (record_war_merit(board, MeritEntry{
                        round, country, cid, u.identity, MeritEventKind::major_victory, live_tile, 1, key, sec, -1, -1})) {
                    cmd.rank = std::min(14, cmd.rank + 1);
                }
            }
            if (pts >= 45 && cmd.nobility_rank < 9) {
                const std::string key = "promo_noble:" + std::to_string(country) + ":" + std::to_string(cid);
                if (record_war_merit(board, MeritEntry{
                        round, country, cid, u.identity, MeritEventKind::major_victory, live_tile, 1, key, sec, -1, -1})) {
                    cmd.nobility_rank = std::min(9, cmd.nobility_rank + 1);
                }
            }
        }
    }

    // 1. Historical country-specific highest order upon 30+ verified战功 points (once per country threshold,
    // plus any individual commander who independently reaches 30+ personal merit).
    if (total_merit >= 30) {
        auto award = make_historical_national_honor(
            nation, country, primary_cmd, round,
            "累计核实军功 " + std::to_string(total_merit) + " 点（夺取战略要地/主力决胜）");
        award.source_merit_indices = country_merit_indices;
        if (!has_country_honor(board, country, award.award_id)) {
            board.national_honors.push_back(award);
            newly_awarded.push_back(std::move(award));
        }
    }
    for (const auto& [cid, pts] : merit_by_commander) {
        if (pts < 30) continue;
        auto award = make_historical_national_honor(
            nation, country, cid, round,
            "将领个人累计核实军功 " + std::to_string(pts) + " 点（战区决定性战绩）");
        award.source_merit_indices = cmd_merit_indices[cid];
        if (!has_honor(board, country, cid, award.award_id)) {
            board.national_honors.push_back(award);
            newly_awarded.push_back(std::move(award));
        }
    }

    // 2. Original tactical relief / defense honor.
    if (relief_count >= 1 && total_merit >= 15) {
        const std::string id = "orig_bastion_relief_cross";
        if (!has_country_honor(board, country, id)) {
            NationalHonorAward award{
                id,
                "铁壁解围勋章（原创）",
                HonorProvenance::game_original,
                "原创游戏荣誉：《1805》原创战功勋章（重兵解救受威胁要地）",
                round,
                country,
                primary_cmd,
                "成功解除战略城池围困并重创攻方主力",
                relief_indices,
            };
            board.national_honors.push_back(award);
            newly_awarded.push_back(std::move(award));
        }
    }

    // 3. Original coalition solidarity honor.
    if (allied_support_count >= 1) {
        const std::string id = "orig_coalition_solidarity_order";
        if (!has_country_honor(board, country, id)) {
            NationalHonorAward award{
                id,
                "同盟协同勋章（原创）",
                HonorProvenance::game_original,
                "原创游戏荣誉：《1805》原创外交与战区协同勋章",
                round,
                country,
                -1,
                "兑现真实财政/军事同盟支援并维系多战区联合作战",
                aid_indices,
            };
            board.national_honors.push_back(award);
            newly_awarded.push_back(std::move(award));
        }
    }

    // 4. Original strategic breakthrough honor for smaller / under-resourced nations.
    if (objective_count >= 1 && nation.territory_order.size() <= 18) {
        const std::string id = "orig_breakthrough_banner";
        if (!has_country_honor(board, country, id)) {
            NationalHonorAward award{
                id,
                "战区破局奖章（原创）",
                HonorProvenance::game_original,
                "原创游戏荣誉：《1805》原创弱国/险境破局嘉奖",
                round,
                country,
                primary_cmd,
                "在兵力受限格局下夺取战略要地打开局面",
                objective_indices,
            };
            board.national_honors.push_back(award);
            newly_awarded.push_back(std::move(award));
        }
    }

    return newly_awarded;
}

bool settle_hegemony_achievement(CombatSnapshot& board, BattleRulesContext& battle) {
    if (battle.entry_mode != ConquestEntryMode::hegemony_objectives || !battle.hegemony.achieved ||
        battle.hegemony.reward_settled) {
        return false;
    }
    int player_country = -1;
    for (const auto& [cid, country] : board.countries) {
        if (!country.ai_controlled && !country.territory_order.empty()) {
            player_country = cid;
            break;
        }
    }
    if (player_country < 0) return false;
    int player_commander_id = -1;
    int best_rank = -1;
    for (const int tile : formation_tiles(board, player_country)) {
        const auto& u = board.tiles.at(static_cast<std::size_t>(tile)).unit;
        if (!u || !u->commander) continue;
        if (board.player_sector >= 0 && u->command_sector >= 0 && u->command_sector != board.player_sector) continue;
        if (player_commander_id < 0 || u->commander->rank > best_rank) {
            player_commander_id = u->commander->definition_id;
            best_rank = u->commander->rank;
        }
    }
    battle.hegemony.reward_settled = true;
    const std::string award_id = "orig_hegemony_laurel";
    const int achieved_round = battle.hegemony.achieved_round > 0 ? battle.hegemony.achieved_round : battle.round;
    const int req_tile = battle.hegemony.required_tiles.empty() ? -1 : battle.hegemony.required_tiles.front();
    const int req_sec = req_tile >= 0 ? site_sector(board, req_tile) : board.player_sector;
    (void)record_war_merit(board, MeritEntry{
        achieved_round,
        player_country,
        player_commander_id,
        0,
        MeritEventKind::objective_captured,
        req_tile,
        25,
        "hegemony_victory:v" + std::to_string(battle.hegemony.goal_version),
        req_sec,
        -1,
        -1,
    });
    std::vector<std::int32_t> source_indices;
    for (std::size_t idx = 0; idx < board.merit_ledger.size(); ++idx) {
        const auto& m = board.merit_ledger[idx];
        if (m.country == player_country && !is_promo_merit(m)) {
            source_indices.push_back(static_cast<std::int32_t>(idx));
        }
    }
    if (!has_honor(board, player_country, player_commander_id, award_id) &&
        !has_country_honor(board, player_country, award_id)) {
        board.national_honors.push_back(NationalHonorAward{
            award_id,
            "霸权桂冠",
            HonorProvenance::game_original,
            "《1805》原创霸权目标完成勋章",
            achieved_round,
            player_country,
            player_commander_id,
            "连续" + std::to_string(battle.hegemony.hold_rounds_required) + "回合稳固控制全部" +
                std::to_string(battle.hegemony.required_tiles.size()) + "处战略要地",
            std::move(source_indices),
        });
    }
    return true;
}

} // namespace ew4::rules
