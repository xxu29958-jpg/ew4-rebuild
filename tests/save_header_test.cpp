#include "reference/save_header.hpp"

#include <array>
#include <iostream>
#include <string_view>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Independently captured hex header of the original first-slot save, not generated
// using the reader's offsets. Complete raw save stays outside the source repository.
constexpr std::string_view observed_header =
    "5953414501000000010000006672610000000000000000000000000000000000"
    "0000000000000000000000000000000000000000008089440040e3440000803f"
    "000000000100000000000000ea0700000b00000009000000110000001c000000"
    "0000000000000000";

std::array<std::byte, 104> sample() {
    require(observed_header.size() == 208, "Golden header length changed");
    std::array<std::byte, 104> bytes{};
    auto digit = [](char value) { return value <= '9' ? value - '0' : value - 'a' + 10; };
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] = static_cast<std::byte>(digit(observed_header[index * 2]) * 16
                                           + digit(observed_header[index * 2 + 1]));
    }
    return bytes;
}

void expect_rejection(std::span<const std::byte> bytes, std::string_view reason) {
    try {
        ew4::reference::read_save_header(bytes);
    } catch (const ew4::reference::SaveFormatError& error) {
        require(std::string_view(error.what()).find(reason) != std::string_view::npos,
                "Reader failed for a different reason");
        return;
    }
    throw std::runtime_error("Invalid input was silently accepted");
}

} // namespace

int main() {
    try {
        auto bytes = sample();
        const auto header = ew4::reference::read_save_header(bytes);
        require(header.format_version == 1 && header.game_mode == 1, "Observed campaign identity lost");
        require(header.player_country[0] == 'f' && header.player_country[1] == 'r'
                && header.player_country[2] == 'a' && header.player_country[3] == '\0', "Country field corrupt");
        require(header.game_round == 1 && header.collect_medal == 0, "Observed round or collection mismatched");
        require(header.camera_x == 1100.0f && header.camera_y == 1818.0f
                && header.camera_scale == 1.0f, "Float endianness/offset mismatch");
        require(header.local_year_month_day_hour_minute == std::array<std::uint32_t,5>{2026,11,9,17,28},
                "Raw emulator-local timestamp changed");
        for (std::size_t length = 0; length < bytes.size(); ++length) {
            expect_rejection(std::span(bytes).first(length), "Truncated");
        }
        bytes[0] = std::byte{0};
        expect_rejection(bytes, "signature");
        bytes = sample();
        bytes[4] = std::byte{2};
        expect_rejection(bytes, "Unsupported");
        bytes = sample();
        bytes[64] = std::byte{0x7f};
        require(ew4::reference::read_save_header(bytes).unresolved_word_64 == 127,
                "Unknown state must be preserved rather than silently defaulted");
        std::cout << "PASS: captured header, every truncated prefix, bad signature/version, unknown-field preservation\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
