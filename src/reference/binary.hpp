#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace ew4::reference::binary {

// Callers establish the complete record's bounds before using these readers.
inline std::uint32_t u32(std::span<const std::byte> bytes, std::size_t offset) {
    return std::to_integer<std::uint32_t>(bytes[offset])
        | (std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8)
        | (std::to_integer<std::uint32_t>(bytes[offset + 2]) << 16)
        | (std::to_integer<std::uint32_t>(bytes[offset + 3]) << 24);
}

inline std::int32_t i32(std::span<const std::byte> bytes, std::size_t offset) {
    return std::bit_cast<std::int32_t>(u32(bytes, offset));
}

inline std::int16_t i16(std::span<const std::byte> bytes, std::size_t offset) {
    const auto value = std::to_integer<std::uint16_t>(bytes[offset])
        | (std::to_integer<std::uint16_t>(bytes[offset + 1]) << 8);
    return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

inline std::int8_t i8(std::byte value) {
    return std::bit_cast<std::int8_t>(std::to_integer<std::uint8_t>(value));
}

inline std::string bounded_string(std::span<const std::byte> bytes) {
    std::string value;
    for (const auto byte : bytes) {
        if (byte == std::byte{0}) break;
        value.push_back(static_cast<char>(std::to_integer<unsigned char>(byte)));
    }
    return value;
}

} // namespace ew4::reference::binary
