#pragma once
#include <cstdint>

namespace ew4::rules {
enum class CommanderQuoteKind { death, kill, capture };
struct CommanderQuoteRequest {
    CommanderQuoteKind kind;
    std::int32_t country;
    std::int32_t commander;
    std::int32_t variant; // 1..6; sampled by the action, never by the renderer.
    bool operator==(const CommanderQuoteRequest&) const = default;
};
}
