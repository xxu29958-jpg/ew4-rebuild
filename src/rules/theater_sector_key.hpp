#pragma once

#include <cstdint>
#include <vector>

namespace ew4::rules::belief_detail {

inline void mix_cache_hash(std::uint64_t& h, std::uint64_t x) noexcept {
    h ^= x + UINT64_C(0x9e3779b97f4a7c15) + (h << 6) + (h >> 2);
}

// Cache only this contiguous part of the input stream. The caller has
// already mixed its length. Reuse requires the identical incoming state
// AND all the same map bytes, including after a save reload or in-place
// edit. The rest of the observation still has to be read on every call.
class SectorMapFold {
  public:
    std::uint64_t append(std::uint64_t incoming, const std::vector<std::uint8_t>& map) {
        if (map.empty()) return incoming;
        const bool same = snapshot_ == map;
        if (same && incoming_ == incoming) return outgoing_;

        auto result = incoming;
        for (const auto sector : map) mix_cache_hash(result, sector);
        if (!same) snapshot_ = map;
        incoming_ = incoming;
        outgoing_ = result;
        return result;
    }

  private:
    std::vector<std::uint8_t> snapshot_;
    std::uint64_t incoming_{};
    std::uint64_t outgoing_{};
};

} // namespace ew4::rules::belief_detail
