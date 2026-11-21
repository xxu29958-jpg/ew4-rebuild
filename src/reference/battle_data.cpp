#include "reference/battle_data.hpp"
#include "reference/binary.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <set>
#include <utility>

namespace ew4::reference {
namespace {

std::size_t count_value(std::int32_t value, const std::string& field) {
    if (value < 0) throw DataFormatError("Negative " + field + ": " + std::to_string(value));
    return static_cast<std::size_t>(value);
}

void add_section_size(std::size_t& total, std::size_t count, std::size_t stride,
                      const std::string& field) {
    if (count > (std::numeric_limits<std::size_t>::max() - total) / stride) {
        throw DataFormatError("Size overflow in " + field);
    }
    total += count * stride;
}

void require_exact_size(std::size_t expected, std::size_t actual, const char* format) {
    if (expected != actual) {
        throw DataFormatError(std::string(format) + " length mismatch: expected "
                              + std::to_string(expected) + ", have " + std::to_string(actual));
    }
}

class RecordCursor {
public:
    explicit RecordCursor(std::span<const std::byte> bytes) : bytes_(bytes) {}

    template<std::size_t N>
    std::array<std::byte, N> take() {
        if (bytes_.size() < N) throw DataFormatError("Truncated record at section boundary");
        std::array<std::byte, N> record{};
        std::copy_n(bytes_.begin(), N, record.begin());
        bytes_ = bytes_.subspan(N);
        return record;
    }

    std::int8_t take_owner() { return binary::i8(take<1>()[0]); }

private:
    std::span<const std::byte> bytes_;
};

template<std::size_t N>
std::vector<std::array<std::byte, N>> take_records(RecordCursor& cursor, std::size_t count) {
    std::vector<std::array<std::byte, N>> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) result.push_back(cursor.take<N>());
    return result;
}

template<class Records>
void validate_tiles(const Records& records, const BattleHeader& header,
                    const WorldMap& world, const char* section) {
    std::set<std::int32_t> seen;
    for (const auto& record : records) {
        const std::int32_t tile = record.tile_id();
        if (tile < 0 || static_cast<std::uint64_t>(tile) >= world.cells.size()) {
            throw DataFormatError(std::string(section) + " tile outside world: " + std::to_string(tile));
        }
        const auto x = tile % world.width;
        const auto y = tile / world.width;
        if (x < header.origin_x() || y < header.origin_y()
            || x >= std::int64_t{header.origin_x()} + header.width()
            || y >= std::int64_t{header.origin_y()} + header.height()) {
            throw DataFormatError(std::string(section) + " tile outside battle region: " + std::to_string(tile));
        }
        if (!seen.insert(tile).second) {
            throw DataFormatError(std::string(section) + " duplicate tile: " + std::to_string(tile));
        }
    }
}

} // namespace

std::int32_t CountryRecord::money() const { return binary::i32(base, 0); }
std::int32_t CountryRecord::industry() const { return binary::i32(base, 4); }
std::int32_t CountryRecord::food() const { return binary::i32(base, 8); }
std::int32_t CountryRecord::control_word() const { return binary::i32(base, 12); }
std::string CountryRecord::country_name() const { return binary::bounded_string(std::span(base).subspan(24, 16)); }
std::string CountryRecord::army_country_name() const { return binary::bounded_string(std::span(base).subspan(40, 16)); }
std::int16_t TileOverlayRecord::tile_id() const { return binary::i16(raw, 0); }
std::int16_t ArmyRecord::tile_id() const { return binary::i16(raw, 0); }
std::int8_t ArmyRecord::type_index() const { return binary::i8(raw[2]); }
std::int8_t ArmyRecord::grade() const { return binary::i8(raw[3]); }
std::int16_t ArmyRecord::stored_strength() const { return binary::i16(raw, 4); }
std::int16_t ArmyRecord::stored_max_strength() const { return binary::i16(raw, 6); }
std::int32_t ArmyRecord::damage_experience() const { return binary::i32(raw, 8); }
std::int16_t ArmyRecord::commander_id() const { return binary::i16(raw, 16); }
std::int32_t TileStateRecord::tile_id() const { return binary::i32(raw, 0); }

BattleData read_battle_data(std::span<const std::byte> bytes, PayloadKind kind) {
    if (bytes.size() < 72) throw DataFormatError("Truncated battle header: need 72 bytes");
    BattleData result{};
    result.kind = kind;
    auto& words = result.header.words;
    for (std::size_t i = 0; i < words.size(); ++i) words[i] = binary::i32(bytes, i * 4);
    if (words[0] != 2) {
        throw DataFormatError("Unsupported battle payload version: " + std::to_string(words[0]));
    }
    std::size_t country_stride;
    switch (kind) {
    case PayloadKind::scenario: country_stride = 180; break;
    case PayloadKind::saved_game: country_stride = 428; break;
    default: throw DataFormatError("Unknown battle payload kind");
    }
    const auto width = count_value(words[4], "region width");
    const auto height = count_value(words[5], "region height");
    if (width == 0 || height == 0) throw DataFormatError("Empty battle region");
    std::size_t cell_count = 0;
    add_section_size(cell_count, width, height, "region cells");
    const auto country_count = count_value(words[6], "country count");
    const auto overlay_count = count_value(words[7], "tile overlay count");
    const auto army_count = count_value(words[8], "army count");
    const auto count_44 = count_value(words[9], "44-byte record count");
    const auto count_116 = count_value(words[10], "116-byte record count");
    const auto count_108 = count_value(words[14], "108-byte record count");
    const auto tile_state_count = count_value(words[16], "tile state count");

    std::size_t expected = 72;
    add_section_size(expected, country_count, country_stride, "countries");
    add_section_size(expected, cell_count, 1, "ownership");
    add_section_size(expected, overlay_count, 16, "tile overlays");
    add_section_size(expected, army_count, 32, "armies");
    add_section_size(expected, tile_state_count, 8, "tile states");
    add_section_size(expected, count_116, 116, "116-byte records");
    add_section_size(expected, count_108, 108, "108-byte records");
    add_section_size(expected, count_44, 44, "44-byte records");
    require_exact_size(expected, bytes.size(), "Battle payload");

    RecordCursor cursor(bytes.subspan(72));
    result.countries.reserve(country_count);
    for (std::size_t i = 0; i < country_count; ++i) {
        CountryRecord country;
        country.base = cursor.take<180>();
        if (kind == PayloadKind::saved_game) country.saved_extension = cursor.take<248>();
        result.countries.push_back(std::move(country));
    }
    result.ownership.reserve(cell_count);
    for (std::size_t i = 0; i < cell_count; ++i) result.ownership.push_back(cursor.take_owner());
    result.tile_overlays.reserve(overlay_count);
    for (std::size_t i = 0; i < overlay_count; ++i) result.tile_overlays.push_back({cursor.take<16>()});
    result.armies.reserve(army_count);
    for (std::size_t i = 0; i < army_count; ++i) result.armies.push_back({cursor.take<32>()});
    result.tile_states.reserve(tile_state_count);
    for (std::size_t i = 0; i < tile_state_count; ++i) result.tile_states.push_back({cursor.take<8>()});
    result.item_store_records = take_records<116>(cursor, count_116);
    result.unresolved_108 = take_records<108>(cursor, count_108);
    result.unresolved_44 = take_records<44>(cursor, count_44);
    return result;
}

SavedBattle read_saved_battle(std::span<const std::byte> bytes) {
    const auto header = read_save_header(bytes);
    return {header, read_battle_data(bytes.subspan(save_header_size), PayloadKind::saved_game)};
}

const char* classic_world_map_filename(std::int32_t map_id) {
    switch (map_id) {
    case 1: return "europe.bin";
    case 2: return "america.bin";
    default: throw DataFormatError("Unknown original world map ID: " + std::to_string(map_id));
    }
}

WorldMap read_world_map(std::span<const std::byte> bytes) {
    if (bytes.size() < 16) throw DataFormatError("Truncated world map header: need 16 bytes");
    if (binary::u32(bytes, 0) != 0x45415359u) throw DataFormatError("World map signature mismatch: expected YSAE");
    if (binary::u32(bytes, 4) != 1) throw DataFormatError("Unsupported world map version");
    WorldMap result{binary::i32(bytes, 8), binary::i32(bytes, 12), {}};
    const auto width = count_value(result.width, "world width");
    const auto height = count_value(result.height, "world height");
    if (width == 0 || height == 0) throw DataFormatError("Empty world map");
    std::size_t cell_count = 0;
    add_section_size(cell_count, width, height, "world cells");
    std::size_t expected = 16;
    add_section_size(expected, cell_count, 12, "world records");
    require_exact_size(expected, bytes.size(), "World map");
    RecordCursor cursor(bytes.subspan(16));
    result.cells = take_records<12>(cursor, cell_count);
    return result;
}

void validate_battle_references(const BattleData& battle, const WorldMap& world) {
    const auto& header = battle.header;
    if (world.width <= 0 || world.height <= 0
        || world.cells.size() != std::uint64_t(world.width) * std::uint64_t(world.height)) {
        throw DataFormatError("Inconsistent world map dimensions");
    }
    if (header.width() <= 0 || header.height() <= 0 || header.origin_x() < 0 || header.origin_y() < 0
        || std::int64_t{header.origin_x()} + header.width() > world.width
        || std::int64_t{header.origin_y()} + header.height() > world.height) {
        throw DataFormatError("Battle region outside world map");
    }
    if (battle.ownership.size() != std::uint64_t(header.width()) * std::uint64_t(header.height())) {
        throw DataFormatError("Ownership count inconsistent with region");
    }
    for (std::size_t i = 0; i < battle.ownership.size(); ++i) {
        const auto owner = battle.ownership[i];
        if (owner >= 0 && static_cast<std::size_t>(owner) >= battle.countries.size()) {
            throw DataFormatError("Unknown country index at ownership cell " + std::to_string(i));
        }
    }
    validate_tiles(battle.tile_overlays, header, world, "Overlay");
    validate_tiles(battle.armies, header, world, "Army");
    validate_tiles(battle.tile_states, header, world, "Tile state");
}

} // namespace ew4::reference
