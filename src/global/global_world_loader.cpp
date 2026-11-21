#include "global/global_world.hpp"
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace ew4::global {

namespace {
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> data) noexcept : data_(data) {}

    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size() - pos_; }
    [[nodiscard]] std::size_t offset() const noexcept { return pos_; }

    template <typename T>
    T read_le() {
        if (pos_ + sizeof(T) > data_.size()) {
            throw std::runtime_error("EWG3 数据截断");
        }
        T value{};
        std::memcpy(&value, data_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
        return value;
    }

    std::string read_str16() {
        const auto len = read_le<std::uint16_t>();
        if (pos_ + len > data_.size()) {
            throw std::runtime_error("EWG3 字符串越界");
        }
        std::string s(reinterpret_cast<const char *>(data_.data() + pos_), len);
        pos_ += len;
        return s;
    }

    std::string read_fixed_ascii(std::size_t n) {
        if (pos_ + n > data_.size()) {
            throw std::runtime_error("EWG3 固定字段越界");
        }
        std::string s(reinterpret_cast<const char *>(data_.data() + pos_), n);
        pos_ += n;
        while (!s.empty() && s.back() == '\0') {
            s.pop_back();
        }
        return s;
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t pos_ = 0;
};

#pragma pack(push, 1)
struct RawEwg3Header {
    char magic[4];
    std::uint32_t version;
    std::uint32_t width;
    std::uint32_t height;
    std::uint8_t wrap_east_west;
    std::uint16_t start_year;
    std::uint8_t start_quarter;
    std::uint16_t country_count;
    std::uint16_t province_count;
    std::uint16_t hub_count;
    std::uint16_t strait_count;
    std::uint16_t corps_count;
    std::uint16_t sea_lane_count;
    std::uint16_t war_count;
    std::uint16_t treaty_count;
};

struct RawCountryTail {
    std::uint8_t fill_rgba[4];
    std::uint8_t border_rgb[3];
    std::int32_t capital_tile;
    std::uint8_t ai_controlled;
    std::uint8_t is_major;
    std::uint8_t agenda;
    std::int32_t money;
    std::int32_t industry;
    std::int32_t food;
    std::uint8_t tech[4];
};

struct RawTileRecord {
    std::uint8_t terrain_id;
    std::uint8_t elevation_q;
    std::uint8_t flags;
    std::uint8_t strait_id;
    std::int16_t province_id;
    std::int16_t sovereign_country;
    std::int16_t controller_country;
    std::uint8_t continent_id;
    std::uint8_t climate_zone;
    std::int16_t area_index;
    std::uint16_t road_cost;
};
#pragma pack(pop)

static_assert(sizeof(RawTileRecord) == 16, "EWG3 tile record must be 16 bytes");

} // namespace

std::uint32_t crc32_ieee(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = (crc & 1u) ? 0xEDB88320u : 0u;
            crc = (crc >> 1u) ^ mask;
        }
    }
    return ~crc;
}

std::unique_ptr<GlobalWorld> GlobalWorld::load_ewg3_bytes(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < sizeof(RawEwg3Header) + sizeof(std::uint32_t)) {
        throw std::runtime_error("EWG3 文件过小");
    }
    const std::size_t payload_size = bytes.size() - sizeof(std::uint32_t);
    std::uint32_t expected_crc = 0;
    std::memcpy(&expected_crc, bytes.data() + payload_size, sizeof(std::uint32_t));
    if (crc32_ieee(bytes.subspan(0, payload_size)) != expected_crc) {
        throw std::runtime_error("EWG3 校验失败（CRC32 不匹配）");
    }

    ByteReader reader(bytes.subspan(0, payload_size));
    const auto hdr = reader.read_le<RawEwg3Header>();
    if (std::memcmp(hdr.magic, "EWG3", 4) != 0) {
        throw std::runtime_error("无效的 EWG3 文件头");
    }
    if (hdr.version != 1) {
        throw std::runtime_error("不支持的 EWG3 格式版本");
    }
    if (hdr.width == 0 || hdr.height == 0 || hdr.width > 4096 || hdr.height > 2048) {
        throw std::runtime_error("非法的全球地图尺寸");
    }

    auto world = std::unique_ptr<GlobalWorld>(new GlobalWorld());
    world->grid_ = ew4::rules::HexGrid{static_cast<std::int32_t>(hdr.width), static_cast<std::int32_t>(hdr.height),
                                       hdr.wrap_east_west != 0};
    world->year_ = hdr.start_year;
    world->quarter_ = hdr.start_quarter;
    world->round_ = 1;

    for (float &v : world->lon_lut_) {
        v = reader.read_le<float>();
    }
    for (float &v : world->lat_lut_) {
        v = reader.read_le<float>();
    }

    world->countries_.reserve(hdr.country_count);
    for (std::uint16_t i = 0; i < hdr.country_count; ++i) {
        GlobalCountry c;
        c.id = reader.read_le<std::int32_t>();
        c.tag = reader.read_fixed_ascii(4);
        c.name_zh = reader.read_str16();
        c.name_en = reader.read_str16();
        const auto tail = reader.read_le<RawCountryTail>();
        for (std::size_t k = 0; k < 4; ++k) {
            c.fill_rgba[k] = tail.fill_rgba[k];
            c.tech[k] = tail.tech[k];
        }
        for (std::size_t k = 0; k < 3; ++k) {
            c.border_rgb[k] = tail.border_rgb[k];
        }
        c.capital_tile = tail.capital_tile;
        c.ai_controlled = tail.ai_controlled != 0;
        c.is_major = tail.is_major != 0;
        c.agenda = tail.agenda;
        c.money = tail.money;
        c.industry = tail.industry;
        c.food = tail.food;
        if (!c.ai_controlled && world->player_country_ == 0) {
            world->player_country_ = c.id;
        }
        world->countries_.push_back(std::move(c));
    }
    world->active_country_ = world->player_country_;

    world->provinces_.reserve(hdr.province_count);
    for (std::uint16_t i = 0; i < hdr.province_count; ++i) {
        GlobalProvince p;
        p.id = reader.read_le<std::int32_t>();
        p.name_zh = reader.read_str16();
        p.name_en = reader.read_str16();
        p.region = reader.read_str16();
        p.sovereign_country = reader.read_le<std::int32_t>();
        p.capital_tile = reader.read_le<std::int32_t>();
        p.base_manpower = reader.read_le<std::uint16_t>();
        p.governor_focus = GovernorFocus::balanced;
        world->provinces_.push_back(std::move(p));
    }

    world->hubs_.reserve(hdr.hub_count);
    for (std::uint16_t i = 0; i < hdr.hub_count; ++i) {
        GlobalHub h;
        h.id = reader.read_le<std::int32_t>();
        h.tile_id = reader.read_le<std::int32_t>();
        h.province_id = reader.read_le<std::int32_t>();
        h.kind = static_cast<HubKind>(reader.read_le<std::uint8_t>());
        h.level = reader.read_le<std::uint8_t>();
        h.has_market = reader.read_le<std::uint8_t>() != 0;
        const auto flags = reader.read_le<std::uint8_t>();
        h.is_capital = (flags & 0x01u) != 0u;
        h.is_strategic_pivot = (flags & 0x02u) != 0u;
        h.name_zh = reader.read_str16();
        h.name_en = reader.read_str16();
        h.max_hp = 240 + static_cast<std::int32_t>(h.level) * 45 + (h.kind == HubKind::fortress ? 120 : 0);
        h.hp = h.max_hp;
        h.garrison_strength = 120 + static_cast<std::int32_t>(h.level) * 35;
        world->hubs_.push_back(std::move(h));
    }

    world->straits_.reserve(hdr.strait_count);
    for (std::uint16_t i = 0; i < hdr.strait_count; ++i) {
        GlobalStrait s;
        s.id = reader.read_le<std::int32_t>();
        s.tile_id = reader.read_le<std::int32_t>();
        s.owner_country = reader.read_le<std::int32_t>();
        s.name_zh = reader.read_str16();
        s.name_en = reader.read_str16();
        world->straits_.push_back(std::move(s));
    }

    world->sea_lanes_.reserve(hdr.sea_lane_count);
    for (std::uint16_t i = 0; i < hdr.sea_lane_count; ++i) {
        GlobalSeaLane lane;
        const auto wp_count = reader.read_le<std::uint16_t>();
        lane.waypoints.resize(wp_count);
        for (std::uint16_t w = 0; w < wp_count; ++w) {
            lane.waypoints[w] = reader.read_le<std::int32_t>();
        }
        world->sea_lanes_.push_back(std::move(lane));
    }

    world->corps_.reserve(hdr.corps_count);
    for (std::uint16_t i = 0; i < hdr.corps_count; ++i) {
        GlobalCorps c;
        c.id = reader.read_le<std::int32_t>();
        c.country_id = reader.read_le<std::int32_t>();
        c.tile_id = reader.read_le<std::int32_t>();
        c.order_kind = static_cast<CorpsOrderKind>(reader.read_le<std::uint8_t>());
        c.commander_id = reader.read_le<std::int32_t>();
        c.is_navy = reader.read_le<std::uint8_t>() != 0;
        c.name_zh = reader.read_str16();
        c.name_en = reader.read_str16();
        c.commander_name = reader.read_str16();
        const auto unit_count = reader.read_le<std::uint8_t>();
        const std::size_t clamped = std::min<std::size_t>(unit_count, GlobalCorps::max_units);
        c.units.reserve(clamped);
        for (std::uint8_t u = 0; u < unit_count; ++u) {
            const auto army_type = static_cast<std::int32_t>(reader.read_le<std::uint8_t>());
            if (u < clamped) {
                c.units.push_back(make_unit_from_type(army_type));
            }
        }
        c.ap_remaining = c.movement_allowance();
        world->next_corps_id_ = std::max(world->next_corps_id_, c.id + 1);
        world->corps_.push_back(std::move(c));
    }

    world->wars_.reserve(hdr.war_count);
    for (std::uint16_t i = 0; i < hdr.war_count; ++i) {
        GlobalWar w;
        w.id = reader.read_le<std::int32_t>();
        const auto atk_n = reader.read_le<std::uint16_t>();
        const auto def_n = reader.read_le<std::uint16_t>();
        w.name_zh = reader.read_str16();
        w.name_en = reader.read_str16();
        w.attackers.resize(atk_n);
        for (std::uint16_t k = 0; k < atk_n; ++k) {
            w.attackers[k] = reader.read_le<std::int32_t>();
        }
        w.defenders.resize(def_n);
        for (std::uint16_t k = 0; k < def_n; ++k) {
            w.defenders[k] = reader.read_le<std::int32_t>();
        }
        world->next_war_id_ = std::max(world->next_war_id_, w.id + 1);
        world->wars_.push_back(std::move(w));
    }

    world->treaties_.reserve(hdr.treaty_count);
    for (std::uint16_t i = 0; i < hdr.treaty_count; ++i) {
        GlobalTreaty t;
        t.id = reader.read_le<std::int32_t>();
        t.kind = static_cast<TreatyKind>(reader.read_le<std::uint8_t>());
        t.country_a = reader.read_le<std::int32_t>();
        t.country_b = reader.read_le<std::int32_t>();
        t.expiry_round = reader.read_le<std::int32_t>();
        t.gold_per_turn = reader.read_le<std::int32_t>();
        world->next_treaty_id_ = std::max(world->next_treaty_id_, t.id + 1);
        world->treaties_.push_back(t);
    }

    const std::size_t n_tiles = static_cast<std::size_t>(hdr.width) * static_cast<std::size_t>(hdr.height);
    world->tiles_.resize(n_tiles);
    for (std::size_t i = 0; i < n_tiles; ++i) {
        const auto raw = reader.read_le<RawTileRecord>();
        GlobalTile &t = world->tiles_[i];
        t.terrain_id = raw.terrain_id;
        t.elevation_q = raw.elevation_q;
        t.flags = raw.flags;
        t.strait_id = raw.strait_id;
        t.province_id = raw.province_id;
        t.sovereign_country = raw.sovereign_country;
        t.controller_country = raw.controller_country;
        t.continent_id = raw.continent_id;
        t.climate_zone = raw.climate_zone;
        t.area_index = raw.area_index;
        t.road_cost = raw.road_cost;
    }

    if (reader.remaining() != 0) {
        throw std::runtime_error("EWG3 存在未解析的尾部字节");
    }

    // Seed initial diplomatic relations from treaties & wars
    for (const auto &tr : world->treaties_) {
        if (tr.kind == TreatyKind::alliance || tr.kind == TreatyKind::vassal) {
            world->adjust_relation(tr.country_a, tr.country_b, 70, 50, 0);
        } else if (tr.kind == TreatyKind::trade) {
            world->adjust_relation(tr.country_a, tr.country_b, 30, 20, 0);
        }
    }
    for (const auto &w : world->wars_) {
        for (const auto a : w.attackers) {
            for (const auto d : w.defenders) {
                world->adjust_relation(a, d, -85, -45, 30);
            }
        }
    }

    world->rebuild_indices();
    world->seed_v05_defaults();
    world->recompute_supply_and_blockades();
    world->recompute_visibility();
    world->evaluate_endgame_status();
    world->publish_snapshot();
    return world;
}

std::unique_ptr<GlobalWorld> GlobalWorld::load_ewg3_file(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("无法打开 EWG3 世界文件: " + path.string());
    }
    const auto sz = static_cast<std::size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(sz);
    if (sz > 0 && !in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(sz))) {
        throw std::runtime_error("读取 EWG3 世界文件失败");
    }
    return load_ewg3_bytes(buf);
}

} // namespace ew4::global
