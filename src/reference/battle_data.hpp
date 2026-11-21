#pragma once

#include "reference/save_header.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace ew4::reference {

class DataFormatError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class PayloadKind { scenario, saved_game };

// These are forensic records. Raw bytes/words are authoritative; accessors decode
// proven fields without maintaining another copy. This is not runtime game state.
struct BattleHeader {
    std::array<std::int32_t, 18> words{};
    std::int32_t map_id() const { return words[1]; }
    std::int32_t origin_x() const { return words[2]; }
    std::int32_t origin_y() const { return words[3]; }
    std::int32_t width() const { return words[4]; }
    std::int32_t height() const { return words[5]; }
};

struct CountryRecord {
    std::array<std::byte, 180> base{};
    std::optional<std::array<std::byte, 248>> saved_extension;
    std::int32_t money() const;
    std::int32_t industry() const;
    std::int32_t food() const;
    std::int32_t control_word() const;
    std::string country_name() const;
    std::string army_country_name() const;
};

struct TileOverlayRecord {
    std::array<std::byte, 16> raw{};
    std::int16_t tile_id() const;
};

struct ArmyRecord {
    std::array<std::byte, 32> raw{};
    std::int16_t tile_id() const;
    std::int8_t type_index() const;
    std::int8_t grade() const;
    std::int16_t stored_strength() const;
    std::int16_t stored_max_strength() const;
    std::int32_t damage_experience() const;
    std::int16_t commander_id() const;
    // The original loader can rescale strength using definitions and commander
    // attributes. Stored values must not be presented as the final runtime values.
};

struct TileStateRecord {
    std::array<std::byte, 8> raw{};
    std::int32_t tile_id() const;
};

struct BattleData {
    PayloadKind kind;
    BattleHeader header;
    std::vector<CountryRecord> countries;
    std::vector<std::int8_t> ownership; // Row-major region; negative values retained.
    std::vector<TileOverlayRecord> tile_overlays;
    std::vector<ArmyRecord> armies;
    std::vector<TileStateRecord> tile_states;
    std::vector<std::array<std::byte, 116>> item_store_records;
    std::vector<std::array<std::byte, 108>> unresolved_108;
    std::vector<std::array<std::byte, 44>> unresolved_44;
};

struct SavedBattle {
    SaveHeader header;
    BattleData battle;
};

struct WorldMap {
    std::int32_t width;
    std::int32_t height;
    std::vector<std::array<std::byte, 12>> cells;
};

// Complete-input readers: v2 payload / v1 world map only. They reject malformed
// lengths before allocating records and preserve all unclassified bytes.
BattleData read_battle_data(std::span<const std::byte> bytes, PayloadKind kind);
SavedBattle read_saved_battle(std::span<const std::byte> bytes);
const char* classic_world_map_filename(std::int32_t map_id);
WorldMap read_world_map(std::span<const std::byte> bytes);

// Separate cross-file audit. This reports references inconsistent with the frozen
// corpus; it does not silently imitate the original loader's ignored references.
void validate_battle_references(const BattleData& battle, const WorldMap& world);

} // namespace ew4::reference
