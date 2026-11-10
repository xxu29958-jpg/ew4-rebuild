#include "reference/save_header.hpp"

#include <algorithm>
#include <bit>
#include <string>

namespace ew4::reference {
namespace {

std::uint32_t read_u32(std::span<const std::byte> bytes, std::size_t offset) {
    return std::to_integer<std::uint32_t>(bytes[offset])
        | (std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8)
        | (std::to_integer<std::uint32_t>(bytes[offset + 2]) << 16)
        | (std::to_integer<std::uint32_t>(bytes[offset + 3]) << 24);
}

float read_f32(std::span<const std::byte> bytes, std::size_t offset) {
    return std::bit_cast<float>(read_u32(bytes, offset));
}

} // namespace

SaveHeader read_save_header(std::span<const std::byte> bytes) {
    if (bytes.size() < save_header_size) {
        throw SaveFormatError("Truncated original save header: need 104 bytes, have "
                              + std::to_string(bytes.size()));
    }
    if (read_u32(bytes, 0) != 0x45415359u) {
        throw SaveFormatError("Original save signature mismatch at byte 0: expected YSAE");
    }
    const auto version = read_u32(bytes, 4);
    if (version != 1) {
        throw SaveFormatError("Unsupported original save version at byte 4: "
                              + std::to_string(version));
    }

    SaveHeader result{};
    result.format_version = version;
    result.game_mode = read_u32(bytes, 8);
    for (std::size_t index = 0; index < result.player_country.size(); ++index) {
        result.player_country[index] = static_cast<char>(std::to_integer<unsigned char>(bytes[12 + index]));
    }
    std::copy_n(bytes.begin() + 20, result.reserved_20_47.size(), result.reserved_20_47.begin());
    result.branch_word = read_u32(bytes, 48);
    result.camera_x = read_f32(bytes, 52);
    result.camera_y = read_f32(bytes, 56);
    result.camera_scale = read_f32(bytes, 60);
    result.current_country_index = read_u32(bytes, 64);
    result.game_round = read_u32(bytes, 68);
    result.collect_medal = read_u32(bytes, 72);
    for (std::size_t index = 0; index < result.local_year_month_day_hour_minute.size(); ++index) {
        result.local_year_month_day_hour_minute[index] = read_u32(bytes, 76 + index * 4);
    }
    result.warzone_word = read_u32(bytes, 96);
    result.selected_battle_word = read_u32(bytes, 100);
    return result;
}

} // namespace ew4::reference
