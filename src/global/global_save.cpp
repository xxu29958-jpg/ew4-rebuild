#include "global/global_save.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace ew4::global {

namespace {

class ByteWriter {
public:
    void write_raw(const void *ptr, std::size_t n) {
        const auto *p = static_cast<const std::uint8_t *>(ptr);
        buf_.insert(buf_.end(), p, p + n);
    }

    template <typename T>
    void write_le(const T &val) {
        write_raw(&val, sizeof(T));
    }

    void write_str16(const std::string &s) {
        const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(s.size(), 65535u));
        write_le<std::uint16_t>(len);
        if (len > 0) {
            write_raw(s.data(), len);
        }
    }

    template <typename EnumT>
    void write_u8_vec(const std::vector<EnumT> &items) {
        const auto cnt = static_cast<std::uint16_t>(std::min<std::size_t>(items.size(), 65535u));
        write_le<std::uint16_t>(cnt);
        for (std::uint16_t i = 0; i < cnt; ++i) {
            write_le<std::uint8_t>(static_cast<std::uint8_t>(items[i]));
        }
    }

    [[nodiscard]] std::vector<std::uint8_t> finish_with_crc() {
        const std::uint32_t crc = crc32_ieee(buf_);
        write_le<std::uint32_t>(crc);
        return std::move(buf_);
    }

private:
    std::vector<std::uint8_t> buf_;
};

class SaveReader {
public:
    explicit SaveReader(std::span<const std::uint8_t> data) noexcept : data_(data) {}

    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size() - pos_; }

    template <typename T>
    T read_le() {
        if (pos_ + sizeof(T) > data_.size()) {
            throw std::runtime_error("EW4G 存档数据截断");
        }
        T val{};
        std::memcpy(&val, data_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
        return val;
    }

    std::string read_str16() {
        const auto len = read_le<std::uint16_t>();
        if (pos_ + len > data_.size()) {
            throw std::runtime_error("EW4G 字符串越界");
        }
        std::string s(reinterpret_cast<const char *>(data_.data() + pos_), len);
        pos_ += len;
        return s;
    }

    template <typename EnumT>
    std::vector<EnumT> read_u8_vec() {
        const auto cnt = read_le<std::uint16_t>();
        std::vector<EnumT> out(cnt);
        for (std::uint16_t i = 0; i < cnt; ++i) {
            out[i] = static_cast<EnumT>(read_le<std::uint8_t>());
        }
        return out;
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t pos_ = 0;
};

constexpr std::size_t kMaxSaveBytes = 64u * 1024u * 1024u;

} // namespace

std::vector<std::uint8_t> GlobalSaveCodec::save_to_bytes(const GlobalWorld &world) {
    ByteWriter w;
    w.write_raw("EW4G", 4);
    w.write_le<std::uint32_t>(format_version);
    w.write_le<std::int32_t>(world.width());
    w.write_le<std::int32_t>(world.height());
    w.write_le<std::uint64_t>(world.random().state());
    w.write_le<std::int32_t>(world.year_);
    w.write_le<std::int32_t>(world.quarter_);
    w.write_le<std::int32_t>(world.round_);
    w.write_le<std::int32_t>(world.player_country_);
    w.write_le<std::int32_t>(world.active_country_);
    w.write_le<std::int32_t>(world.selected_tile_);
    w.write_le<std::int32_t>(world.selected_corps_id_);
    w.write_le<std::int32_t>(world.pending_prompt_kind_);
    w.write_le<std::int32_t>(world.next_corps_id_);
    w.write_le<std::int32_t>(world.next_war_id_);
    w.write_le<std::int32_t>(world.next_treaty_id_);
    w.write_le<std::int32_t>(world.next_overseas_id_);
    w.write_le<std::int32_t>(world.next_order_id_);
    w.write_str16(world.notice_);

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.countries_.size()));
    for (const auto &c : world.countries_) {
        w.write_le<std::uint8_t>(c.ai_controlled ? 1 : 0);
        w.write_le<std::int32_t>(c.money);
        w.write_le<std::int32_t>(c.industry);
        w.write_le<std::int32_t>(c.food);
        w.write_raw(c.tech.data(), 4);
        w.write_raw(c.reforms.data(), 4);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.control_kind));
        w.write_le<std::int32_t>(c.suzerain_country);
        w.write_le<std::int32_t>(c.threat_score);
        w.write_le<std::int32_t>(c.war_exhaustion);
        w.write_le<std::int32_t>(c.governor_budget_money);
        w.write_le<std::int32_t>(c.governor_budget_industry);
        w.write_le<std::uint8_t>(c.eliminated ? 1 : 0);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.provinces_.size()));
    for (const auto &p : world.provinces_) {
        w.write_le<std::int32_t>(p.sovereign_country);
        w.write_le<std::uint8_t>(p.governor_enabled ? 1 : 0);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(p.governor_focus));
        w.write_le<std::int32_t>(p.unrest);
        w.write_le<std::int32_t>(p.autonomy);
        w.write_le<std::int32_t>(p.fort_level);
        w.write_le<std::int32_t>(p.manpower_pool);
        w.write_le<std::int32_t>(p.manpower_max);
        w.write_le<std::int32_t>(p.mobilization_pressure);
        w.write_le<std::int32_t>(p.stability);
        w.write_le<std::int32_t>(p.wounded_recover_pool);
        w.write_le<std::int32_t>(p.food_stock);
        w.write_le<std::int32_t>(p.industry_stock);
        w.write_le<std::uint8_t>(p.arsenal_level);
        w.write_u8_vec(p.depot_ordnance);
        w.write_u8_vec(p.depot_consumables);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.hubs_.size()));
    for (const auto &h : world.hubs_) {
        w.write_le<std::uint8_t>(h.level);
        w.write_le<std::int32_t>(h.hp);
        w.write_le<std::int32_t>(h.max_hp);
        w.write_le<std::int32_t>(h.garrison_strength);
        w.write_le<std::uint8_t>(h.blockaded ? 1 : 0);
        w.write_le<std::uint8_t>(h.local_arsenal);
        w.write_le<std::int32_t>(h.local_food);
        w.write_le<std::int32_t>(h.local_industry);
        w.write_le<std::int32_t>(h.disputed_held_rounds);
        w.write_u8_vec(h.local_ordnance);
        w.write_u8_vec(h.local_consumables);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.corps_.size()));
    for (const auto &c : world.corps_) {
        w.write_le<std::int32_t>(c.id);
        w.write_le<std::int32_t>(c.country_id);
        w.write_le<std::int32_t>(c.tile_id);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.order_kind));
        w.write_le<std::int32_t>(c.commander_id);
        w.write_le<std::uint8_t>(c.is_navy ? 1 : 0);
        w.write_str16(c.name_zh);
        w.write_str16(c.name_en);
        w.write_str16(c.commander_name);
        w.write_le<std::int32_t>(c.target_tile);
        w.write_le<std::uint32_t>(c.roe_flags);
        w.write_le<std::int32_t>(c.ap_remaining);
        w.write_le<std::int32_t>(c.supply_status);
        w.write_u8_vec(c.ordnance_slots);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.field_slot));
        w.write_le<std::int32_t>(c.field_charges);
        w.write_le<std::int32_t>(c.carried_supply);
        w.write_le<std::int32_t>(c.max_carried_supply);
        w.write_le<std::int32_t>(c.isolated_munition_rounds);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.supply_state));
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.naval_mission));
        w.write_le<std::uint16_t>(static_cast<std::uint16_t>(c.waypoints.size()));
        for (const auto wp : c.waypoints) {
            w.write_le<std::int32_t>(wp);
        }
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(c.units.size()));
        for (const auto &u : c.units) {
            w.write_le<CorpsUnit>(u);
        }
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.overseas_orders_.size()));
    for (const auto &o : world.overseas_orders_) {
        w.write_le<OverseasDeployment>(o);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.relations_.size()));
    for (const auto &[k, r] : world.relations_) {
        w.write_le<std::int32_t>(k.first);
        w.write_le<std::int32_t>(k.second);
        w.write_le<RelationState>(r);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.wars_.size()));
    for (const auto &war : world.wars_) {
        w.write_le<std::int32_t>(war.id);
        w.write_str16(war.name_zh);
        w.write_str16(war.name_en);
        w.write_le<std::int32_t>(war.battle_warscore);
        w.write_le<std::int32_t>(war.started_round);
        w.write_le<std::uint16_t>(static_cast<std::uint16_t>(war.attackers.size()));
        for (const auto a : war.attackers) {
            w.write_le<std::int32_t>(a);
        }
        w.write_le<std::uint16_t>(static_cast<std::uint16_t>(war.defenders.size()));
        for (const auto d : war.defenders) {
            w.write_le<std::int32_t>(d);
        }
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.treaties_.size()));
    for (const auto &t : world.treaties_) {
        w.write_le<std::int32_t>(t.id);
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(t.kind));
        w.write_le<std::int32_t>(t.country_a);
        w.write_le<std::int32_t>(t.country_b);
        w.write_le<std::int32_t>(t.expiry_round);
        w.write_le<std::int32_t>(t.gold_per_turn);
    }

    // RLE compress tile ownership & flags for compact v3 deltas
    struct RleRun {
        std::uint32_t count;
        std::int16_t sov;
        std::int16_t ctrl;
        std::uint8_t flags;
    };
    std::vector<RleRun> runs;
    runs.reserve(8192);
    for (const auto &t : world.tiles_) {
        if (!runs.empty() && runs.back().sov == t.sovereign_country && runs.back().ctrl == t.controller_country &&
            runs.back().flags == t.flags) {
            ++runs.back().count;
        } else {
            runs.push_back(RleRun{1u, t.sovereign_country, t.controller_country, t.flags});
        }
    }
    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(runs.size()));
    for (const auto &run : runs) {
        w.write_le<std::uint32_t>(run.count);
        w.write_le<std::int16_t>(run.sov);
        w.write_le<std::int16_t>(run.ctrl);
        w.write_le<std::uint8_t>(run.flags);
    }

    // V0.5 Rich Strategy, Queues, Corridors, Commanders & Tactical Field Obstacles
    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.commanders_.size()));
    for (const auto &cm : world.commanders_) {
        w.write_le<std::int32_t>(cm.commander_id);
        w.write_le<std::int32_t>(cm.country_id);
        w.write_str16(cm.name_zh);
        for (const auto rid : cm.regalia) {
            w.write_le<std::uint8_t>(static_cast<std::uint8_t>(rid));
        }
        w.write_le<std::uint8_t>(static_cast<std::uint8_t>(cm.transit_regalia));
        w.write_le<std::int32_t>(cm.transit_target_commander_id);
        w.write_le<std::int32_t>(cm.transit_eta_rounds);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.recruitment_orders_.size()));
    for (const auto &ro : world.recruitment_orders_) {
        w.write_le<std::int32_t>(ro.id);
        w.write_le<std::int32_t>(ro.country_id);
        w.write_le<std::int32_t>(ro.province_id);
        w.write_le<std::int32_t>(ro.hub_id);
        w.write_le<std::int32_t>(ro.unit_type);
        w.write_le<std::int32_t>(ro.remaining_rounds);
        w.write_le<std::int32_t>(ro.manpower_committed);
        w.write_le<std::uint8_t>(ro.paused_by_blockade ? 1 : 0);
        w.write_str16(ro.blocked_reason);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.ordnance_orders_.size()));
    for (const auto &oo : world.ordnance_orders_) {
        w.write_le<std::int32_t>(oo.id);
        w.write_le<std::int32_t>(oo.country_id);
        w.write_le<std::int32_t>(oo.province_id);
        w.write_le<std::int32_t>(oo.hub_id);
        w.write_le<std::uint8_t>(oo.is_consumable ? 1 : 0);
        w.write_le<std::uint8_t>(oo.item_id);
        w.write_le<std::int32_t>(oo.quantity);
        w.write_le<std::int32_t>(oo.remaining_rounds);
        w.write_le<std::uint8_t>(oo.paused_by_blockade ? 1 : 0);
        w.write_str16(oo.blocked_reason);
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.corridors_.size()));
    for (const auto &cor : world.corridors_) {
        w.write_le<std::int32_t>(cor.id);
        w.write_str16(cor.name_zh);
        w.write_le<std::int32_t>(cor.owner_country_id);
        w.write_le<std::int32_t>(cor.from_hub_id);
        w.write_le<std::int32_t>(cor.to_hub_id);
        w.write_le<std::int32_t>(cor.sea_lane_id);
        w.write_le<std::int32_t>(cor.capacity_slots);
        w.write_le<std::uint16_t>(static_cast<std::uint16_t>(cor.slots.size()));
        for (const auto &s : cor.slots) {
            w.write_le<ConvoySlotAssignment>(s);
        }
    }

    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(world.protectorates_.size()));
    for (const auto &pc : world.protectorates_) {
        w.write_le<ProtectorateContract>(pc);
    }

    w.write_le<std::uint8_t>(static_cast<std::uint8_t>(world.endgame_.state));
    w.write_le<std::int32_t>(world.endgame_.consecutive_hegemony_rounds);
    w.write_le<std::int32_t>(world.endgame_.required_rounds);
    w.write_le<std::int32_t>(world.endgame_.controlled_or_bound_countries);
    w.write_le<std::int32_t>(world.endgame_.total_active_countries);
    w.write_str16(world.endgame_.summary_zh);

    std::vector<std::pair<std::int32_t, std::pair<std::uint8_t, std::int16_t>>> abatis_sparse;
    for (std::size_t i = 0; i < world.tiles_.size(); ++i) {
        if (world.tiles_[i].abatis_ttl > 0) {
            abatis_sparse.push_back({static_cast<std::int32_t>(i),
                                     {world.tiles_[i].abatis_ttl, world.tiles_[i].abatis_owner}});
        }
    }
    w.write_le<std::uint32_t>(static_cast<std::uint32_t>(abatis_sparse.size()));
    for (const auto &[tid, meta] : abatis_sparse) {
        w.write_le<std::int32_t>(tid);
        w.write_le<std::uint8_t>(meta.first);
        w.write_le<std::int16_t>(meta.second);
    }

    auto out = w.finish_with_crc();
    if (out.size() > kMaxSaveBytes) {
        throw std::runtime_error("EW4G 存档体积超出上限");
    }
    return out;
}

void GlobalSaveCodec::load_from_bytes(GlobalWorld &world, std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 24 || bytes.size() > kMaxSaveBytes) {
        throw std::runtime_error("EW4G 存档大小非法");
    }
    const std::size_t payload = bytes.size() - sizeof(std::uint32_t);
    std::uint32_t crc = 0;
    std::memcpy(&crc, bytes.data() + payload, sizeof(std::uint32_t));
    if (crc32_ieee(bytes.subspan(0, payload)) != crc) {
        throw std::runtime_error("EW4G 存档 CRC32 校验失败");
    }

    SaveReader r(bytes.subspan(0, payload));
    char magic[4]{};
    for (char &ch : magic) {
        ch = r.read_le<char>();
    }
    if (std::memcmp(magic, "EW4G", 4) != 0) {
        throw std::runtime_error("无效的 EW4G 存档头");
    }
    const auto ver = r.read_le<std::uint32_t>();
    if (ver != format_version && ver != 3) {
        throw std::runtime_error("不兼容的全球存档版本");
    }
    const auto w = r.read_le<std::int32_t>();
    const auto h = r.read_le<std::int32_t>();
    if (w != world.width() || h != world.height()) {
        throw std::runtime_error("存档地图维度与当前世界剧本不匹配");
    }

    const auto rng_state = r.read_le<std::uint64_t>();
    world.random_.restore_state(rng_state);
    world.year_ = r.read_le<std::int32_t>();
    world.quarter_ = r.read_le<std::int32_t>();
    world.round_ = r.read_le<std::int32_t>();
    world.player_country_ = r.read_le<std::int32_t>();
    world.active_country_ = r.read_le<std::int32_t>();
    world.selected_tile_ = r.read_le<std::int32_t>();
    world.selected_corps_id_ = r.read_le<std::int32_t>();
    world.pending_prompt_kind_ = r.read_le<std::int32_t>();
    world.next_corps_id_ = r.read_le<std::int32_t>();
    world.next_war_id_ = r.read_le<std::int32_t>();
    world.next_treaty_id_ = r.read_le<std::int32_t>();
    world.next_overseas_id_ = r.read_le<std::int32_t>();
    world.next_order_id_ = ver >= 4 ? r.read_le<std::int32_t>() : 1000;
    world.notice_ = r.read_str16();

    const auto nc = r.read_le<std::uint32_t>();
    if (nc != world.countries_.size()) {
        throw std::runtime_error("存档国家数量不匹配");
    }
    for (auto &c : world.countries_) {
        c.ai_controlled = r.read_le<std::uint8_t>() != 0;
        c.money = r.read_le<std::int32_t>();
        c.industry = r.read_le<std::int32_t>();
        c.food = r.read_le<std::int32_t>();
        for (std::size_t k = 0; k < 4; ++k) {
            c.tech[k] = r.read_le<std::uint8_t>();
        }
        if (ver >= 4) {
            for (std::size_t k = 0; k < 4; ++k) {
                c.reforms[k] = r.read_le<std::uint8_t>();
            }
            c.control_kind = static_cast<ControlSubjectKind>(r.read_le<std::uint8_t>());
            c.suzerain_country = r.read_le<std::int32_t>();
        }
        c.threat_score = r.read_le<std::int32_t>();
        c.war_exhaustion = r.read_le<std::int32_t>();
        c.governor_budget_money = r.read_le<std::int32_t>();
        c.governor_budget_industry = r.read_le<std::int32_t>();
        c.eliminated = r.read_le<std::uint8_t>() != 0;
    }

    const auto np = r.read_le<std::uint32_t>();
    if (np != world.provinces_.size()) {
        throw std::runtime_error("存档行省数量不匹配");
    }
    for (auto &p : world.provinces_) {
        p.sovereign_country = r.read_le<std::int32_t>();
        p.governor_enabled = r.read_le<std::uint8_t>() != 0;
        p.governor_focus = static_cast<GovernorFocus>(r.read_le<std::uint8_t>());
        p.unrest = r.read_le<std::int32_t>();
        p.autonomy = r.read_le<std::int32_t>();
        p.fort_level = r.read_le<std::int32_t>();
        if (ver >= 4) {
            p.manpower_pool = r.read_le<std::int32_t>();
            p.manpower_max = r.read_le<std::int32_t>();
            p.mobilization_pressure = r.read_le<std::int32_t>();
            p.stability = r.read_le<std::int32_t>();
            p.wounded_recover_pool = r.read_le<std::int32_t>();
            p.food_stock = r.read_le<std::int32_t>();
            p.industry_stock = r.read_le<std::int32_t>();
            p.arsenal_level = r.read_le<std::uint8_t>();
            p.depot_ordnance = r.read_u8_vec<OrdnanceId>();
            p.depot_consumables = r.read_u8_vec<ConsumableId>();
        }
    }

    const auto nh = r.read_le<std::uint32_t>();
    if (nh != world.hubs_.size()) {
        throw std::runtime_error("存档据点数量不匹配");
    }
    for (auto &hub : world.hubs_) {
        hub.level = r.read_le<std::uint8_t>();
        hub.hp = r.read_le<std::int32_t>();
        hub.max_hp = r.read_le<std::int32_t>();
        hub.garrison_strength = r.read_le<std::int32_t>();
        hub.blockaded = r.read_le<std::uint8_t>() != 0;
        if (ver >= 4) {
            hub.local_arsenal = r.read_le<std::uint8_t>();
            hub.local_food = r.read_le<std::int32_t>();
            hub.local_industry = r.read_le<std::int32_t>();
            hub.disputed_held_rounds = r.read_le<std::int32_t>();
            hub.local_ordnance = r.read_u8_vec<OrdnanceId>();
            hub.local_consumables = r.read_u8_vec<ConsumableId>();
        }
    }

    const auto n_corps = r.read_le<std::uint32_t>();
    world.corps_.clear();
    world.corps_.reserve(n_corps);
    for (std::uint32_t i = 0; i < n_corps; ++i) {
        GlobalCorps c;
        c.id = r.read_le<std::int32_t>();
        c.country_id = r.read_le<std::int32_t>();
        c.tile_id = r.read_le<std::int32_t>();
        c.order_kind = static_cast<CorpsOrderKind>(r.read_le<std::uint8_t>());
        c.commander_id = r.read_le<std::int32_t>();
        c.is_navy = r.read_le<std::uint8_t>() != 0;
        c.name_zh = r.read_str16();
        c.name_en = r.read_str16();
        c.commander_name = r.read_str16();
        c.target_tile = r.read_le<std::int32_t>();
        c.roe_flags = r.read_le<std::uint32_t>();
        c.ap_remaining = r.read_le<std::int32_t>();
        c.supply_status = r.read_le<std::int32_t>();
        if (ver >= 4) {
            c.ordnance_slots = r.read_u8_vec<OrdnanceId>();
            c.field_slot = static_cast<ConsumableId>(r.read_le<std::uint8_t>());
            c.field_charges = r.read_le<std::int32_t>();
            c.carried_supply = r.read_le<std::int32_t>();
            c.max_carried_supply = r.read_le<std::int32_t>();
            c.isolated_munition_rounds = r.read_le<std::int32_t>();
            c.supply_state = static_cast<SupplyStatus>(r.read_le<std::uint8_t>());
            c.naval_mission = static_cast<NavalMission>(r.read_le<std::uint8_t>());
        }
        const auto wp_n = r.read_le<std::uint16_t>();
        c.waypoints.resize(wp_n);
        for (std::uint16_t k = 0; k < wp_n; ++k) {
            c.waypoints[k] = r.read_le<std::int32_t>();
        }
        const auto u_n = r.read_le<std::uint8_t>();
        c.units.resize(u_n);
        for (std::uint8_t k = 0; k < u_n; ++k) {
            c.units[k] = r.read_le<CorpsUnit>();
        }
        world.corps_.push_back(std::move(c));
    }

    const auto no = r.read_le<std::uint32_t>();
    world.overseas_orders_.resize(no);
    for (std::uint32_t i = 0; i < no; ++i) {
        world.overseas_orders_[i] = r.read_le<OverseasDeployment>();
    }

    const auto n_rel = r.read_le<std::uint32_t>();
    world.relations_.clear();
    for (std::uint32_t i = 0; i < n_rel; ++i) {
        const auto a = r.read_le<std::int32_t>();
        const auto b = r.read_le<std::int32_t>();
        const auto rs = r.read_le<RelationState>();
        world.relations_[{a, b}] = rs;
    }

    const auto n_wars = r.read_le<std::uint32_t>();
    world.wars_.clear();
    world.wars_.reserve(n_wars);
    for (std::uint32_t i = 0; i < n_wars; ++i) {
        GlobalWar war;
        war.id = r.read_le<std::int32_t>();
        war.name_zh = r.read_str16();
        war.name_en = r.read_str16();
        war.battle_warscore = r.read_le<std::int32_t>();
        war.started_round = r.read_le<std::int32_t>();
        const auto ak = r.read_le<std::uint16_t>();
        war.attackers.resize(ak);
        for (std::uint16_t k = 0; k < ak; ++k) {
            war.attackers[k] = r.read_le<std::int32_t>();
        }
        const auto dk = r.read_le<std::uint16_t>();
        war.defenders.resize(dk);
        for (std::uint16_t k = 0; k < dk; ++k) {
            war.defenders[k] = r.read_le<std::int32_t>();
        }
        world.wars_.push_back(std::move(war));
    }

    const auto n_tr = r.read_le<std::uint32_t>();
    world.treaties_.clear();
    world.treaties_.reserve(n_tr);
    for (std::uint32_t i = 0; i < n_tr; ++i) {
        GlobalTreaty t;
        t.id = r.read_le<std::int32_t>();
        t.kind = static_cast<TreatyKind>(r.read_le<std::uint8_t>());
        t.country_a = r.read_le<std::int32_t>();
        t.country_b = r.read_le<std::int32_t>();
        t.expiry_round = r.read_le<std::int32_t>();
        t.gold_per_turn = r.read_le<std::int32_t>();
        world.treaties_.push_back(t);
    }

    const auto run_count = r.read_le<std::uint32_t>();
    std::size_t tile_idx = 0;
    for (std::uint32_t i = 0; i < run_count; ++i) {
        const auto cnt = r.read_le<std::uint32_t>();
        const auto sov = r.read_le<std::int16_t>();
        const auto ctrl = r.read_le<std::int16_t>();
        const auto flg = r.read_le<std::uint8_t>();
        if (tile_idx + cnt > world.tiles_.size()) {
            throw std::runtime_error("EW4G 地形 RLE 计数越界");
        }
        for (std::uint32_t k = 0; k < cnt; ++k) {
            auto &tile = world.tiles_[tile_idx++];
            tile.sovereign_country = sov;
            tile.controller_country = ctrl;
            tile.flags = flg;
            tile.abatis_ttl = 0;
            tile.abatis_owner = -1;
        }
    }
    if (tile_idx != world.tiles_.size()) {
        throw std::runtime_error("EW4G 地块数量不一致");
    }

    if (ver >= 4) {
        const auto n_cmds = r.read_le<std::uint32_t>();
        world.commanders_.clear();
        world.commanders_.reserve(n_cmds);
        for (std::uint32_t i = 0; i < n_cmds; ++i) {
            CommanderState cm;
            cm.commander_id = r.read_le<std::int32_t>();
            cm.country_id = r.read_le<std::int32_t>();
            cm.name_zh = r.read_str16();
            for (std::size_t s = 0; s < 3; ++s) {
                cm.regalia[s] = static_cast<RegaliaId>(r.read_le<std::uint8_t>());
            }
            cm.transit_regalia = static_cast<RegaliaId>(r.read_le<std::uint8_t>());
            cm.transit_target_commander_id = r.read_le<std::int32_t>();
            cm.transit_eta_rounds = r.read_le<std::int32_t>();
            world.commanders_.push_back(std::move(cm));
        }

        const auto n_ro = r.read_le<std::uint32_t>();
        world.recruitment_orders_.clear();
        world.recruitment_orders_.reserve(n_ro);
        for (std::uint32_t i = 0; i < n_ro; ++i) {
            RecruitmentOrder ro;
            ro.id = r.read_le<std::int32_t>();
            ro.country_id = r.read_le<std::int32_t>();
            ro.province_id = r.read_le<std::int32_t>();
            ro.hub_id = r.read_le<std::int32_t>();
            ro.unit_type = r.read_le<std::int32_t>();
            ro.remaining_rounds = r.read_le<std::int32_t>();
            ro.manpower_committed = r.read_le<std::int32_t>();
            ro.paused_by_blockade = r.read_le<std::uint8_t>() != 0;
            ro.blocked_reason = r.read_str16();
            world.recruitment_orders_.push_back(std::move(ro));
        }

        const auto n_oo = r.read_le<std::uint32_t>();
        world.ordnance_orders_.clear();
        world.ordnance_orders_.reserve(n_oo);
        for (std::uint32_t i = 0; i < n_oo; ++i) {
            OrdnanceOrder oo;
            oo.id = r.read_le<std::int32_t>();
            oo.country_id = r.read_le<std::int32_t>();
            oo.province_id = r.read_le<std::int32_t>();
            oo.hub_id = r.read_le<std::int32_t>();
            oo.is_consumable = r.read_le<std::uint8_t>() != 0;
            oo.item_id = r.read_le<std::uint8_t>();
            oo.quantity = r.read_le<std::int32_t>();
            oo.remaining_rounds = r.read_le<std::int32_t>();
            oo.paused_by_blockade = r.read_le<std::uint8_t>() != 0;
            oo.blocked_reason = r.read_str16();
            world.ordnance_orders_.push_back(std::move(oo));
        }

        const auto n_cor = r.read_le<std::uint32_t>();
        world.corridors_.clear();
        world.corridors_.reserve(n_cor);
        for (std::uint32_t i = 0; i < n_cor; ++i) {
            TransportCorridor cor;
            cor.id = r.read_le<std::int32_t>();
            cor.name_zh = r.read_str16();
            cor.owner_country_id = r.read_le<std::int32_t>();
            cor.from_hub_id = r.read_le<std::int32_t>();
            cor.to_hub_id = r.read_le<std::int32_t>();
            cor.sea_lane_id = r.read_le<std::int32_t>();
            cor.capacity_slots = r.read_le<std::int32_t>();
            const auto ns = r.read_le<std::uint16_t>();
            cor.slots.resize(ns);
            for (std::uint16_t k = 0; k < ns; ++k) {
                cor.slots[k] = r.read_le<ConvoySlotAssignment>();
            }
            world.corridors_.push_back(std::move(cor));
        }

        const auto n_prot = r.read_le<std::uint32_t>();
        world.protectorates_.resize(n_prot);
        for (std::uint32_t i = 0; i < n_prot; ++i) {
            world.protectorates_[i] = r.read_le<ProtectorateContract>();
        }

        world.endgame_.state = static_cast<EndgameState>(r.read_le<std::uint8_t>());
        world.endgame_.consecutive_hegemony_rounds = r.read_le<std::int32_t>();
        world.endgame_.required_rounds = r.read_le<std::int32_t>();
        world.endgame_.controlled_or_bound_countries = r.read_le<std::int32_t>();
        world.endgame_.total_active_countries = r.read_le<std::int32_t>();
        world.endgame_.summary_zh = r.read_str16();

        const auto n_ab = r.read_le<std::uint32_t>();
        for (std::uint32_t i = 0; i < n_ab; ++i) {
            const auto tid = r.read_le<std::int32_t>();
            const auto ttl = r.read_le<std::uint8_t>();
            const auto own = r.read_le<std::int16_t>();
            if (tid >= 0 && static_cast<std::size_t>(tid) < world.tiles_.size()) {
                world.tiles_[static_cast<std::size_t>(tid)].abatis_ttl = ttl;
                world.tiles_[static_cast<std::size_t>(tid)].abatis_owner = own;
            }
        }
    }

    if (r.remaining() != 0) {
        throw std::runtime_error("EW4G 存档尾部字节不一致");
    }

    world.rebuild_indices();
    if (ver < 4) {
        world.seed_v05_defaults();
    }
    world.recompute_supply_and_blockades();
    world.recompute_visibility();
    world.update_selection_overlays();
    world.publish_snapshot();
}

void GlobalSaveCodec::save_to_file(const GlobalWorld &world, const std::filesystem::path &path) {
    const auto bytes = save_to_bytes(world);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("无法写入 EW4G 存档: " + path.string());
    }
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        throw std::runtime_error("写入 EW4G 存档失败");
    }
}

void GlobalSaveCodec::load_from_file(GlobalWorld &world, const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("无法读取 EW4G 存档: " + path.string());
    }
    const auto sz = static_cast<std::size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(sz);
    if (sz > 0 && !in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(sz))) {
        throw std::runtime_error("读取 EW4G 存档数据失败");
    }
    load_from_bytes(world, buf);
}

} // namespace ew4::global
