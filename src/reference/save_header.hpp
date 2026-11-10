#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace ew4::reference {

// This is a forensic reader for the original format, not a reconstructed save system.
// Evidence: ARM64 writer 0x7d470 and reader 0x68478 in baseline 61216a08...19b41.
inline constexpr std::size_t save_header_size = 104;

class SaveFormatError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct SaveHeader {
    std::uint32_t format_version;
    std::uint32_t game_mode;
    std::array<char, 8> player_country;
    std::array<std::byte, 28> reserved_20_47;
    std::uint32_t branch_word;
    float camera_x;
    float camera_y;
    float camera_scale;
    std::uint32_t current_country_index;
    std::uint32_t game_round;
    std::uint32_t collect_medal;
    std::array<std::uint32_t, 5> local_year_month_day_hour_minute;
    std::uint32_t warzone_word;
    std::uint32_t selected_battle_word;
};

SaveHeader read_save_header(std::span<const std::byte> bytes);

} // namespace ew4::reference
