#include "global/global_world.hpp"
#include <algorithm>
#include <limits>

namespace ew4::global {

bool GlobalWorld::is_tile_passable_for_corps(const GlobalCorps &corps_ref, std::int32_t tile_id) const noexcept {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tiles_.size()) {
        return false;
    }
    const auto &tile = tiles_[static_cast<std::size_t>(tile_id)];
    if (!tile.is_active()) {
        return false;
    }
    if (corps_ref.is_navy) {
        if (!tile.is_land()) {
            return true;
        }
        const auto *hub = find_hub_at_tile(tile_id);
        return hub != nullptr && hub->kind == HubKind::port &&
               has_military_access(corps_ref.country_id, tile.controller_country);
    }
    // Land corps
    if (tile.is_land()) {
        return has_military_access(corps_ref.country_id, tile.controller_country);
    }
    // Naval transport / strait crossing only on coastal/strait/sea-lane hexes unless strait owner hostile blocks
    if (tile.on_sea_lane() || tile.is_strait() || tile.is_coastal()) {
        if (tile.is_strait()) {
            for (const auto &s : straits_) {
                if (s.id == tile.strait_id && are_at_war(corps_ref.country_id, s.owner_country)) {
                    return false;
                }
            }
        }
        return true;
    }
    return false;
}

std::vector<std::int32_t> GlobalWorld::find_shortest_path(std::int32_t corps_id, std::int32_t dst_tile) const {
    const auto *c = find_corps(corps_id);
    if (!c || c->tile_id < 0 || dst_tile < 0 || static_cast<std::size_t>(dst_tile) >= tiles_.size()) {
        return {};
    }
    if (c->tile_id == dst_tile) {
        return {dst_tile};
    }

    const std::size_t n = tiles_.size();
    if (scratch_stamp_.size() != n) {
        scratch_stamp_.assign(n, 0);
        scratch_parent_.assign(n, -1);
        scratch_dist_.assign(n, -1);
    }
    if (++scratch_epoch_ == 0) {
        std::fill(scratch_stamp_.begin(), scratch_stamp_.end(), 0);
        scratch_epoch_ = 1;
    }
    const std::uint32_t epoch = scratch_epoch_;
    scratch_queue_.clear();

    scratch_stamp_[static_cast<std::size_t>(c->tile_id)] = epoch;
    scratch_parent_[static_cast<std::size_t>(c->tile_id)] = -1;
    scratch_dist_[static_cast<std::size_t>(c->tile_id)] = 0;
    scratch_queue_.push_back(c->tile_id);

    std::size_t head = 0;
    bool found = false;
    while (head < scratch_queue_.size()) {
        const std::int32_t cur = scratch_queue_[head++];
        if (cur == dst_tile) {
            found = true;
            break;
        }
        for (const std::int32_t nb : grid_.neighbors(cur)) {
            const auto nu = static_cast<std::size_t>(nb);
            if (scratch_stamp_[nu] == epoch) {
                continue;
            }
            const bool is_goal = (nb == dst_tile);
            if (!is_tile_passable_for_corps(*c, nb) && !is_goal) {
                continue;
            }
            // Don't path through another friendly corps unless goal is an enemy corps
            const std::int32_t occ = tiles_[nu].corps_id;
            if (occ != 0 && !is_goal) {
                continue;
            }
            if (occ != 0 && is_goal) {
                const auto *occ_corps = find_corps(occ);
                if (occ_corps && !are_at_war(c->country_id, occ_corps->country_id)) {
                    continue;
                }
            }
            scratch_stamp_[nu] = epoch;
            scratch_parent_[nu] = cur;
            scratch_dist_[nu] = scratch_dist_[static_cast<std::size_t>(cur)] + 1;
            scratch_queue_.push_back(nb);
        }
    }

    if (!found) {
        return {};
    }
    std::vector<std::int32_t> path;
    for (std::int32_t cur = dst_tile; cur >= 0 && cur != c->tile_id; cur = scratch_parent_[static_cast<std::size_t>(cur)]) {
        path.push_back(cur);
    }
    std::reverse(path.begin(), path.end());
    return path;
}

ActionResult GlobalWorld::move_corps_step(std::int32_t corps_id, std::int32_t next_tile) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    if (next_tile < 0 || static_cast<std::size_t>(next_tile) >= tiles_.size()) {
        return {false, "bad_tile", "目标地块越界", 0};
    }
    if (grid_.distance(c->tile_id, next_tile) != 1) {
        return {false, "not_adjacent", "单步机动必须相邻（包含跨日界线相邻）", 0};
    }
    if (c->ap_remaining <= 0) {
        return {false, "no_ap", "该军团本回合行动力已耗尽", 0};
    }
    if (tiles_[static_cast<std::size_t>(next_tile)].corps_id != 0) {
        return {false, "hex_occupied", "禁止同格堆叠：目标地块已有军团驻扎", 0};
    }
    if (!is_tile_passable_for_corps(*c, next_tile)) {
        return {false, "impassable", "目标地块不可通行或未获得军事通行权", 0};
    }
    const auto &dst = tiles_[static_cast<std::size_t>(next_tile)];
    if (!c->is_navy && dst.is_land() && dst.controller_country >= 0 &&
        are_at_war(c->country_id, dst.controller_country)) {
        const auto *hub = find_hub_at_tile(next_tile);
        if (hub != nullptr && hub->hp > 0) {
            // Must fight garrison before occupying intact city/fortress
            const auto ex = resolve_corps_attack(corps_id, next_tile);
            return {ex.executed, ex.tile_captured ? "captured" : "engaged",
                    ex.tile_captured ? "攻克据点并占领" : "与守军交战", ex.defender_loss};
        }
    }

    std::int32_t move_cost = (dst.terrain_id == static_cast<std::uint8_t>(GlobalTerrain::mountain)) ? 2 : 1;
    if (!c->is_navy && dst.has_river() && !has_adjacent_friendly_with_ordnance(*c, OrdnanceId::pontoon_wagon)) {
        ++move_cost;
    }
    const bool enemy_abatis =
        dst.abatis_ttl > 0 && dst.abatis_owner >= 0 && dst.abatis_owner != c->country_id && !c->is_navy;
    tiles_[static_cast<std::size_t>(c->tile_id)].corps_id = 0;
    c->tile_id = next_tile;
    tiles_[static_cast<std::size_t>(next_tile)].corps_id = c->id;
    c->ap_remaining = enemy_abatis ? 0 : std::max(0, c->ap_remaining - move_cost);
    if (enemy_abatis) {
        for (auto &u : c->units) {
            if (u.category == 1) {
                u.cohesion = std::max(25, u.cohesion - 8);
            }
        }
        notice_ = c->name_zh + " 强闯敌方拒马鹿砦防线，机动受阻停步！";
    }
    if (!c->is_navy && dst.is_land() && dst.controller_country >= 0 &&
        are_at_war(c->country_id, dst.controller_country)) {
        apply_occupation_tile(next_tile, c->country_id);
    }
    if (selected_corps_id_ == corps_id) {
        selected_tile_ = c->tile_id;
    }
    recompute_visibility();
    update_selection_overlays();
    publish_snapshot();
    return {true, "moved", "军团机动完成", next_tile};
}

ActionResult GlobalWorld::order_corps_march(std::int32_t corps_id, std::int32_t target_tile, std::uint32_t roe_flags) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c) {
        return {false, "no_corps", "军团不存在", 0};
    }
    const auto path = find_shortest_path(corps_id, target_tile);
    if (path.empty()) {
        return {false, "no_path", "无法规划前往目标地块的合法行军路线", 0};
    }
    c->order_kind = CorpsOrderKind::march;
    c->target_tile = target_tile;
    c->roe_flags = roe_flags;
    c->waypoints = path;
    active_march_path_ = path;
    publish_snapshot();
    return {true, "ordered", "已下达军团进军命令", static_cast<std::int32_t>(path.size())};
}

ActionResult GlobalWorld::execute_corps_turn(std::int32_t corps_id) {
    GlobalCorps *c = find_corps_mut(corps_id);
    if (!c || c->order_kind != CorpsOrderKind::march || c->waypoints.empty()) {
        return {true, "idle", "无需推进", 0};
    }

    int steps = 0;
    while (c->ap_remaining > 0 && !c->waypoints.empty()) {
        const std::int32_t next = c->waypoints.front();
        const std::int32_t occ = tiles_[static_cast<std::size_t>(next)].corps_id;
        if (occ != 0) {
            const auto *enemy = find_corps(occ);
            if (enemy && are_at_war(c->country_id, enemy->country_id)) {
                const float ratio = static_cast<float>(c->total_strength()) /
                                    static_cast<float>(std::max(1, enemy->total_strength()));
                if ((c->roe_flags & CorpsRoe::stop_on_major_enemy) && ratio < 1.35f) {
                    c->order_kind = CorpsOrderKind::idle;
                    pending_prompt_kind_ = 1;
                    notice_ = c->name_zh + " 在战区遭遇主力敌军 " + enemy->name_zh + "，已按交战准则停止待命";
                    publish_snapshot();
                    return {true, "stopped_on_enemy", notice_, occ};
                }
                if (c->roe_flags & CorpsRoe::auto_clear_low_risk) {
                    resolve_corps_attack(corps_id, next);
                    c = find_corps_mut(corps_id);
                    if (!c) {
                        return {true, "eliminated", "军团阵亡", 0};
                    }
                    if (tiles_[static_cast<std::size_t>(next)].corps_id == 0 && c->tile_id != next) {
                        c->ap_remaining = std::max(1, c->ap_remaining);
                        move_corps_step(corps_id, next);
                        c->waypoints.erase(c->waypoints.begin());
                    }
                    ++steps;
                    continue;
                }
            }
            // Blocked by allied/neutral corps -> recompute once around obstacle
            auto replanned = find_shortest_path(corps_id, c->target_tile);
            if (replanned.empty()) {
                c->order_kind = CorpsOrderKind::idle;
                break;
            }
            c->waypoints = std::move(replanned);
            continue;
        }
        const auto step_res = move_corps_step(corps_id, next);
        if (!step_res.ok) {
            c->order_kind = CorpsOrderKind::idle;
            break;
        }
        c = find_corps_mut(corps_id);
        if (!c) {
            return {true, "eliminated", "军团阵亡", 0};
        }
        if (!c->waypoints.empty() && c->tile_id == c->waypoints.front()) {
            c->waypoints.erase(c->waypoints.begin());
        } else {
            break;
        }
        ++steps;
    }
    if (c && c->waypoints.empty()) {
        c->order_kind = CorpsOrderKind::idle;
    }
    publish_snapshot();
    return {true, "marched", "军团本回合进军已结算", steps};
}

void GlobalWorld::execute_delegated_marches() {
    std::vector<std::int32_t> corps_ids;
    corps_ids.reserve(corps_.size());
    for (const auto &c : corps_) {
        if (c.country_id == player_country_ && c.order_kind == CorpsOrderKind::march) {
            corps_ids.push_back(c.id);
        }
    }
    for (const std::int32_t cid : corps_ids) {
        execute_corps_turn(cid);
    }
}

void GlobalWorld::execute_ai_front_orders() {
    for (std::size_t ci = 0; ci < corps_.size(); ++ci) {
        const std::int32_t cid = corps_[ci].id;
        const std::int32_t owner = corps_[ci].country_id;
        if (owner == player_country_ || owner < 0 || static_cast<std::size_t>(owner) >= countries_.size() ||
            !countries_[static_cast<std::size_t>(owner)].ai_controlled) {
            continue;
        }
        // Check if this AI country is at war with anyone
        bool at_war_any = false;
        for (const auto &w : wars_) {
            if (std::find(w.attackers.begin(), w.attackers.end(), owner) != w.attackers.end() ||
                std::find(w.defenders.begin(), w.defenders.end(), owner) != w.defenders.end()) {
                at_war_any = true;
                break;
            }
        }
        if (!at_war_any) {
            continue;
        }
        // Attack adjacent enemy if present
        std::int32_t adj_enemy_tile = -1;
        for (const std::int32_t nb : grid_.neighbors(corps_[ci].tile_id)) {
            const std::int32_t occ = tiles_[static_cast<std::size_t>(nb)].corps_id;
            if (occ > 0) {
                const auto *ec = find_corps(occ);
                if (ec && are_at_war(owner, ec->country_id)) {
                    adj_enemy_tile = nb;
                    break;
                }
            }
        }
        if (adj_enemy_tile >= 0) {
            resolve_corps_attack(cid, adj_enemy_tile);
        } else {
            // Greedy 1-hex step toward nearest enemy hub within same domain (O(hubs), fast on 768x384!)
            std::int32_t best_hub_tile = -1;
            std::int32_t best_dist = std::numeric_limits<std::int32_t>::max();
            for (const auto &h : hubs_) {
                const std::int32_t ho = tiles_[static_cast<std::size_t>(h.tile_id)].controller_country;
                if (are_at_war(owner, ho)) {
                    const std::int32_t d = grid_.distance(corps_[ci].tile_id, h.tile_id);
                    if (d < best_dist) {
                        best_dist = d;
                        best_hub_tile = h.tile_id;
                    }
                }
            }
            if (best_hub_tile >= 0) {
                std::int32_t best_nb = -1;
                std::int32_t best_nb_d = grid_.distance(corps_[ci].tile_id, best_hub_tile);
                for (const std::int32_t nb : grid_.neighbors(corps_[ci].tile_id)) {
                    if (tiles_[static_cast<std::size_t>(nb)].corps_id == 0 &&
                        is_tile_passable_for_corps(corps_[ci], nb)) {
                        const std::int32_t d = grid_.distance(nb, best_hub_tile);
                        if (d < best_nb_d) {
                            best_nb_d = d;
                            best_nb = nb;
                        }
                    }
                }
                if (best_nb >= 0) {
                    move_corps_step(cid, best_nb);
                }
            }
        }
    }
}

} // namespace ew4::global
