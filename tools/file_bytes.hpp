#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace ew4::tools {

inline std::vector<std::byte> read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) throw std::runtime_error("Cannot open " + path.string());
    const auto size = input.tellg();
    // Acquisition tool guard, not a game-format limit. Frozen files are < 65 KB.
    if (size < 0 || size > 64 * 1024 * 1024) {
        throw std::runtime_error("Invalid size or reference file exceeds 64 MiB: " + path.string());
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!bytes.empty() && !input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("Incomplete read: " + path.string());
    }
    return bytes;
}

} // namespace ew4::tools
