#pragma once

#include "observe266.hpp"
#include "rules/theater_sector_key.hpp"
#include "rules/theater_belief.hpp"

#include <cstdio>
#include <tuple>

namespace ledger269 {
using namespace ew4::rules;

inline int pulse{};
inline bool old_view{}, old_belief{};
inline std::vector<std::uint8_t> last_map;
inline std::uint64_t prefix{};
inline bool valid{};

inline void projection(const std::vector<std::uint8_t>& data,
                       std::uint64_t seed,std::uint64_t replay) {
    const bool same=last_map==data;
    if(!same){
        std::fprintf(stderr,"D ");
        for(auto byte:data)std::fprintf(stderr,"%02x",unsigned(byte));
        std::fputc('\n',stderr);
        last_map=data;
    }
    auto direct=seed;
    for(std::uint64_t code:data)
        direct^=code+UINT64_C(0x9e3779b97f4a7c15)+(direct<<6)+(direct>>2);
    std::fprintf(stderr,"R %d %llu %llu %llu %zu %d %d\n",pulse,
                 static_cast<unsigned long long>(seed),static_cast<unsigned long long>(direct),
                 static_cast<unsigned long long>(replay),data.size(),int(same),
                 int(!data.empty()&&valid&&same&&seed==prefix));
    if(!data.empty()){
        prefix=seed;
        valid=true;
    }
}

inline auto content(const TheaterBeliefState& q){
    return std::tie(q.country,q.round,q.info_set_hash,q.enemy_sample_seed,q.hostile_strategies,
        q.vanished_contacts,q.tile_beliefs,q.sector_beliefs,q.hot_recon_blocks,q.recon_blocks_w,q.recon_blocks_h,
        q.recon_block_potential,q.updated_contacts,q.updated_sector_posture_priors);
}
} // namespace ledger269
