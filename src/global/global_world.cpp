#include "global/global_world.hpp"

#include <algorithm>
#include <cmath>

namespace ew4::global {

CorpsUnit GlobalWorld::make_unit_from_type(std::int32_t army_type) {
    CorpsUnit u;
    u.army_type = army_type;
    if (army_type >= 14 && army_type <= 17) {
        u.category = 3; // Navy: 14=Privateer/Cruiser, 15=Frigate, 16=Battleship, 17=Ironclad
        u.grade = army_type == 17 ? 2 : (army_type == 16 ? 2 : (army_type == 15 ? 1 : 0));
        u.max_strength = army_type == 17 ? 380 : (army_type == 16 ? 340 : (army_type == 15 ? 260 : 190));
        u.min_attack = army_type == 17 ? 36 : (army_type == 16 ? 32 : 24);
        u.max_attack = army_type == 17 ? 54 : (army_type == 16 ? 48 : 36);
        u.min_range = 1;
        u.max_range = army_type >= 16 ? 2 : 1;
        u.movement = army_type == 14 ? 7 : 6;
    } else if (army_type >= 10 && army_type <= 13) {
        u.category = 2; // Artillery: 10=LightArt, 11=HeavyArt, 12=SiegeArt, 13=Rocket
        u.grade = army_type >= 11 ? 2 : 1;
        u.max_strength = army_type == 12 ? 235 : (army_type == 13 ? 195 : (175 + u.grade * 25));
        u.min_attack = army_type == 13 ? 38 : (army_type == 12 ? 36 : (28 + u.grade * 5));
        u.max_attack = army_type == 13 ? 56 : (army_type == 12 ? 52 : (42 + u.grade * 6));
        u.min_range = 1;
        u.max_range = 2;
        u.movement = army_type == 12 ? 2 : 3;
    } else if (army_type >= 6 && army_type <= 9) {
        u.category = 1; // Cavalry & Armor: 6=LightCav, 7=HeavyCav, 8=GuardsCav, 9=ArmoredCar
        u.grade = army_type >= 8 ? 2 : (army_type == 7 ? 2 : 1);
        u.max_strength = army_type == 9 ? 280 : (army_type == 8 ? 270 : (210 + u.grade * 25));
        u.min_attack = army_type == 9 ? 34 : (army_type == 8 ? 33 : (24 + u.grade * 4));
        u.max_attack = army_type == 9 ? 50 : (army_type == 8 ? 48 : (36 + u.grade * 5));
        u.min_range = 1;
        u.max_range = 1;
        u.movement = army_type == 9 ? 6 : 5;
    } else {
        u.category = 0; // Infantry: 0=Militia, 1=Line, 2=Light, 3=Grenadier, 4=Guards, 5=MachineGun
        u.grade = army_type >= 4 ? 2 : (army_type >= 2 ? 1 : (army_type == 1 ? 1 : 0));
        u.max_strength = army_type == 4 ? 260 : (army_type == 3 ? 235 : (army_type == 5 ? 225 : (190 + u.grade * 30)));
        u.min_attack = army_type == 5 ? 30 : (army_type == 4 ? 28 : (18 + u.grade * 4));
        u.max_attack = army_type == 5 ? 44 : (army_type == 4 ? 40 : (28 + u.grade * 5));
        u.min_range = 1;
        u.max_range = 1;
        u.movement = army_type == 2 ? 5 : (army_type == 5 ? 3 : 4);
    }
    u.strength = u.max_strength;
    u.morale = 1;
    return u;
}

void GlobalWorld::rebuild_indices() {
    const std::size_t n = tiles_.size();
    tile_to_hub_.assign(n, -1);
    for (std::size_t i = 0; i < hubs_.size(); ++i) {
        const std::int32_t t = hubs_[i].tile_id;
        if (t >= 0 && static_cast<std::size_t>(t) < n) {
            tile_to_hub_[static_cast<std::size_t>(t)] = static_cast<std::int32_t>(i);
        }
    }
    for (auto &t : tiles_) {
        t.corps_id = 0;
    }
    // Enforce zero single-hex stacking on rebuild: keep first corps if duplicate
    std::vector<GlobalCorps> unique_corps;
    unique_corps.reserve(corps_.size());
    for (auto &c : corps_) {
        if (c.tile_id < 0 || static_cast<std::size_t>(c.tile_id) >= n || c.total_strength() <= 0) {
            continue;
        }
        auto &tile = tiles_[static_cast<std::size_t>(c.tile_id)];
        if (tile.corps_id == 0) {
            tile.corps_id = c.id;
            unique_corps.push_back(std::move(c));
        } else {
            // Relocate duplicate to nearest free passable neighbor
            std::int32_t placed = -1;
            for (const std::int32_t nb : grid_.neighbors(c.tile_id)) {
                if (tiles_[static_cast<std::size_t>(nb)].corps_id == 0 && is_tile_passable_for_corps(c, nb)) {
                    placed = nb;
                    break;
                }
            }
            if (placed >= 0) {
                c.tile_id = placed;
                tiles_[static_cast<std::size_t>(placed)].corps_id = c.id;
                unique_corps.push_back(std::move(c));
            }
        }
    }
    corps_ = std::move(unique_corps);
    scratch_stamp_.assign(n, 0);
    scratch_parent_.assign(n, -1);
    scratch_dist_.assign(n, -1);
    scratch_queue_.clear();
    scratch_epoch_ = 1;
}

float GlobalWorld::u_to_lon(float u) const noexcept {
    float wrapped = u - std::floor(u);
    if (wrapped < 0.0f) {
        wrapped += 1.0f;
    }
    const std::size_t idx = std::min<std::size_t>(255, static_cast<std::size_t>(wrapped * 256.0f));
    return lon_lut_[idx];
}

float GlobalWorld::v_to_lat(float v) const noexcept {
    const float clamped = std::clamp(v, 0.0f, 1.0f);
    const std::size_t idx = std::min<std::size_t>(127, static_cast<std::size_t>(clamped * 127.0f));
    return lat_lut_[idx];
}

const GlobalCorps *GlobalWorld::find_corps(std::int32_t corps_id) const noexcept {
    for (const auto &c : corps_) {
        if (c.id == corps_id) {
            return &c;
        }
    }
    return nullptr;
}

GlobalCorps *GlobalWorld::find_corps_mut(std::int32_t corps_id) noexcept {
    for (auto &c : corps_) {
        if (c.id == corps_id) {
            return &c;
        }
    }
    return nullptr;
}

const GlobalHub *GlobalWorld::find_hub_at_tile(std::int32_t tile_id) const noexcept {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tile_to_hub_.size()) {
        return nullptr;
    }
    const std::int32_t idx = tile_to_hub_[static_cast<std::size_t>(tile_id)];
    return idx >= 0 ? &hubs_[static_cast<std::size_t>(idx)] : nullptr;
}

GlobalHub *GlobalWorld::find_hub_at_tile_mut(std::int32_t tile_id) noexcept {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tile_to_hub_.size()) {
        return nullptr;
    }
    const std::int32_t idx = tile_to_hub_[static_cast<std::size_t>(tile_id)];
    return idx >= 0 ? &hubs_[static_cast<std::size_t>(idx)] : nullptr;
}

void GlobalWorld::set_player_country(std::int32_t country_id) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size()) {
        return;
    }
    for (auto &c : countries_) {
        c.ai_controlled = (c.id != country_id);
    }
    player_country_ = country_id;
    active_country_ = country_id;
    recompute_visibility();
    evaluate_endgame_status();
    publish_snapshot();
}

ActionResult GlobalWorld::create_corps(std::int32_t country_id, std::int32_t hub_tile_id,
                                       const std::vector<std::int32_t> &army_types, bool is_navy, std::string name_zh) {
    if (army_types.empty() || army_types.size() > GlobalCorps::max_units) {
        return {false, "bad_size", "军团编制上限为 1..8 队", 0};
    }
    if (hub_tile_id < 0 || static_cast<std::size_t>(hub_tile_id) >= tiles_.size()) {
        return {false, "bad_tile", "无效部署地块", 0};
    }
    auto &c = countries_.at(static_cast<std::size_t>(country_id));
    const std::int32_t cost_m = static_cast<std::int32_t>(army_types.size()) * 75;
    const std::int32_t cost_i = static_cast<std::int32_t>(army_types.size()) * 20;
    if (c.money < cost_m || c.industry < cost_i) {
        return {false, "insufficient_funds", "财政或工业不足，无法组建军团", 0};
    }
    std::int32_t spawn_tile = -1;
    auto fits = [&](std::int32_t tid) {
        if (tiles_[static_cast<std::size_t>(tid)].corps_id != 0) {
            return false;
        }
        return is_navy ? !tiles_[static_cast<std::size_t>(tid)].is_land() : tiles_[static_cast<std::size_t>(tid)].is_land();
    };
    if (fits(hub_tile_id)) {
        spawn_tile = hub_tile_id;
    } else {
        for (const std::int32_t nb : grid_.neighbors(hub_tile_id)) {
            if (fits(nb)) {
                spawn_tile = nb;
                break;
            }
        }
    }
    if (spawn_tile < 0) {
        return {false, "no_space", "周边六边形已被军团占满（拒绝单格无限堆叠）", 0};
    }

    c.money -= cost_m;
    c.industry -= cost_i;
    GlobalCorps nc;
    nc.id = next_corps_id_++;
    nc.country_id = country_id;
    nc.tile_id = spawn_tile;
    nc.is_navy = is_navy;
    nc.name_zh = std::move(name_zh);
    nc.name_en = "Expeditionary Corps";
    for (const std::int32_t at : army_types) {
        nc.units.push_back(make_unit_from_type(at));
    }
    nc.ap_remaining = nc.movement_allowance();
    tiles_[static_cast<std::size_t>(spawn_tile)].corps_id = nc.id;
    const std::int32_t new_id = nc.id;
    corps_.push_back(std::move(nc));
    publish_snapshot();
    return {true, "created", "新军团已编组并入列", new_id};
}

ActionResult GlobalWorld::queue_overseas_deployment(std::int32_t country_id, std::int32_t hub_id,
                                                    std::int32_t army_type) {
    if (country_id < 0 || static_cast<std::size_t>(country_id) >= countries_.size() || hub_id < 0 ||
        static_cast<std::size_t>(hub_id) >= hubs_.size()) {
        return {false, "bad_args", "无效国家或海外据点", 0};
    }
    auto &country = countries_[static_cast<std::size_t>(country_id)];
    const auto &hub = hubs_[static_cast<std::size_t>(hub_id)];
    if (tiles_[static_cast<std::size_t>(hub.tile_id)].controller_country != country_id) {
        return {false, "not_controlled", "须实际控制该海外据点才可调遣援军", 0};
    }
    if (hub.blockaded) {
        return {false, "blockaded", "港口航道已被封锁，远洋投送无法抵达", 0};
    }
    constexpr std::int32_t cost_m = 135;
    constexpr std::int32_t cost_i = 35;
    if (country.money < cost_m || country.industry < cost_i) {
        return {false, "insufficient_funds", "远洋投送预算不足", 0};
    }
    const std::int32_t dist = country.capital_tile >= 0 ? grid_.distance(country.capital_tile, hub.tile_id) : 40;
    const std::int32_t eta = std::clamp(1 + dist / 45, 1, 4);
    country.money -= cost_m;
    country.industry -= cost_i;
    overseas_orders_.push_back(OverseasDeployment{next_overseas_id_++, country_id, hub_id, army_type, eta});
    return {true, "queued", "已签发远洋航运调遣令，按航程回合抵达", eta};
}

ActionResult GlobalWorld::select_tile(std::int32_t tile_id) {
    if (tile_id < 0 || static_cast<std::size_t>(tile_id) >= tiles_.size()) {
        selected_tile_ = -1;
        selected_corps_id_ = 0;
        update_selection_overlays();
        publish_snapshot();
        return {false, "deselected", "取消选择", 0};
    }
    selected_tile_ = tile_id;
    selected_corps_id_ = tiles_[static_cast<std::size_t>(tile_id)].corps_id;
    update_selection_overlays();
    publish_snapshot();
    return {true, "selected", "选中地块", tile_id};
}

void GlobalWorld::update_selection_overlays() {
    reachable_tiles_.clear();
    attackable_tiles_.clear();
    active_march_path_.clear();

    const GlobalCorps *c = selected_corps_id_ > 0 ? find_corps(selected_corps_id_) : nullptr;
    if (!c) {
        return;
    }
    active_march_path_ = c->waypoints;
    if (c->ap_remaining > 0) {
        const std::size_t n = tiles_.size();
        if (scratch_stamp_.size() != n) {
            scratch_stamp_.assign(n, 0);
            scratch_dist_.assign(n, -1);
        }
        if (++scratch_epoch_ == 0) {
            std::fill(scratch_stamp_.begin(), scratch_stamp_.end(), 0);
            scratch_epoch_ = 1;
        }
        const std::uint32_t epoch = scratch_epoch_;
        scratch_queue_.clear();
        scratch_stamp_[static_cast<std::size_t>(c->tile_id)] = epoch;
        scratch_dist_[static_cast<std::size_t>(c->tile_id)] = 0;
        scratch_queue_.push_back(c->tile_id);

        std::size_t head = 0;
        while (head < scratch_queue_.size()) {
            const std::int32_t cur = scratch_queue_[head++];
            const std::int32_t d = scratch_dist_[static_cast<std::size_t>(cur)];
            if (d >= c->ap_remaining) {
                continue;
            }
            for (const std::int32_t nb : grid_.neighbors(cur)) {
                const auto nu = static_cast<std::size_t>(nb);
                if (scratch_stamp_[nu] == epoch) {
                    continue;
                }
                if (!is_tile_passable_for_corps(*c, nb)) {
                    continue;
                }
                const std::int32_t occ = tiles_[nu].corps_id;
                if (occ != 0) {
                    const auto *ec = find_corps(occ);
                    if (ec && are_at_war(c->country_id, ec->country_id)) {
                        attackable_tiles_.push_back(nb);
                    }
                    continue;
                }
                scratch_stamp_[nu] = epoch;
                scratch_dist_[nu] = d + 1;
                scratch_queue_.push_back(nb);
                reachable_tiles_.push_back(nb);
            }
        }
    }
    // Also check range-2 artillery/ship targets from current position
    std::int32_t max_r = 1;
    for (const auto &u : c->units) {
        if (u.strength > 0) {
            max_r = std::max(max_r, u.max_range);
        }
    }
    if (max_r >= 1 && c->ap_remaining > 0 && !c->attack_locked) {
        for (const auto &other : corps_) {
            if (other.id != c->id && are_at_war(c->country_id, other.country_id) &&
                grid_.distance(c->tile_id, other.tile_id) <= max_r) {
                if (std::find(attackable_tiles_.begin(), attackable_tiles_.end(), other.tile_id) ==
                    attackable_tiles_.end()) {
                    attackable_tiles_.push_back(other.tile_id);
                }
            }
        }
    } else if (c->attack_locked) {
        attackable_tiles_.clear();
    }
}

void GlobalWorld::publish_snapshot() {
    auto snap = std::make_shared<GlobalRenderSnapshot>();
    snap->version = ++snapshot_version_;
    snap->mode = ew4::rules::BattleMode::global_conquest;
    snap->width = grid_.width;
    snap->height = grid_.height;
    snap->wrap_east_west = grid_.wrap_east_west;
    snap->year = year_;
    snap->quarter = quarter_;
    snap->round = round_;
    snap->player_country = player_country_;
    snap->active_country = active_country_;
    snap->selected_tile = selected_tile_;
    snap->selected_corps_id = selected_corps_id_;
    snap->pending_prompt_kind = pending_prompt_kind_;

    const std::size_t n = tiles_.size();
    snap->tile_country_rg.resize(n * 2);
    snap->tile_state_u8.resize(n);
    snap->abatis_tiles.clear();
    for (std::size_t i = 0; i < n; ++i) {
        const auto &t = tiles_[i];
        const auto enc = [](std::int16_t cid) -> std::uint8_t {
            return cid < 0 ? 0 : static_cast<std::uint8_t>(std::min<int>(cid + 1, 255));
        };
        snap->tile_country_rg[i * 2] = enc(t.sovereign_country);
        snap->tile_country_rg[i * 2 + 1] = enc(t.controller_country);
        snap->tile_state_u8[i] = t.flags;
        if (t.abatis_ttl > 0) {
            snap->abatis_tiles.push_back(static_cast<std::int32_t>(i));
        }
    }

    snap->countries = countries_;
    snap->provinces = provinces_;
    snap->hubs = hubs_;
    snap->straits = straits_;
    snap->corps = corps_;
    snap->sea_lanes = sea_lanes_;
    snap->wars = wars_;
    snap->treaties = treaties_;
    snap->reachable_tiles = reachable_tiles_;
    snap->attackable_tiles = attackable_tiles_;
    snap->active_march_path = active_march_path_;
    snap->player_visibility = player_visibility_;
    snap->commanders = commanders_;
    snap->recruitment_orders = recruitment_orders_;
    snap->ordnance_orders = ordnance_orders_;
    snap->corridors = corridors_;
    snap->protectorates = protectorates_;
    snap->endgame = endgame_;

    std::int32_t assess_prov = 0;
    if (selected_tile_ >= 0 && static_cast<std::size_t>(selected_tile_) < tiles_.size() &&
        tiles_[static_cast<std::size_t>(selected_tile_)].province_id >= 0) {
        assess_prov = tiles_[static_cast<std::size_t>(selected_tile_)].province_id;
    } else if (player_country_ >= 0 && static_cast<std::size_t>(player_country_) < countries_.size()) {
        const auto cap = countries_[static_cast<std::size_t>(player_country_)].capital_tile;
        if (cap >= 0 && static_cast<std::size_t>(cap) < tiles_.size() && tiles_[static_cast<std::size_t>(cap)].province_id >= 0) {
            assess_prov = tiles_[static_cast<std::size_t>(cap)].province_id;
        }
    }
    snap->active_theater = assess_theater(player_country_, assess_prov);
    snap->notice = notice_;

    std::lock_guard<std::mutex> lock(snapshot_mutex_);
    published_snapshot_ = std::move(snap);
}

std::shared_ptr<const GlobalRenderSnapshot> GlobalWorld::snapshot() const {
    std::lock_guard<std::mutex> lock(snapshot_mutex_);
    return published_snapshot_;
}

} // namespace ew4::global
