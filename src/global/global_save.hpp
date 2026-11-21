#pragma once

#include "global/global_world.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace ew4::global {

struct GlobalSaveCodec {
    static constexpr std::uint32_t format_version = 4;

    [[nodiscard]] static std::vector<std::uint8_t> save_to_bytes(const GlobalWorld &world);
    static void load_from_bytes(GlobalWorld &world, std::span<const std::uint8_t> bytes);

    static void save_to_file(const GlobalWorld &world, const std::filesystem::path &path);
    static void load_from_file(GlobalWorld &world, const std::filesystem::path &path);
};

} // namespace ew4::global
