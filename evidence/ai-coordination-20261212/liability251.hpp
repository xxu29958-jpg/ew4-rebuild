#pragma once
#include "rules/card_action.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_allegiance.hpp"
#include <iostream>
#include <stdexcept>
#include <array>

namespace ew4::rules::audit251 {
// observe both predicates at one actual call, choose exactly one for this tick
inline int tick = 0, mode = 0;
inline bool flipped = false;
inline std::array<int,3> calls{};
inline bool consider(int path, const CombatSnapshot& pos, int seat, int card, int tile,
                     int legacy, int payer, bool was, bool now) {
    if (!CandidateDecision::active(seat)) throw std::runtime_error("Inactive candidate");
    ++calls.at(path);
    if (legacy == payer && was != now) throw std::runtime_error("Wrong control");
    if (legacy != payer) {
        const auto& t = pos.tiles.at(tile);
        if (!t.unit || card < 41 || card > 43 || card_sector(pos,card,tile)!=payer)
            throw std::runtime_error("Unexpected liability");
        const auto a = sector_funds(pos,seat,legacy), b = sector_funds(pos,seat,payer);
        std::cout << "Q " << tick << ' ' << path << ' ' << seat << ' ' << tile << ' ' << t.unit->identity
                  << ' ' << card << ' ' << legacy << ' ' << payer << ' ' << a.money << ' ' << a.industry
                  << ' ' << b.money << ' ' << b.industry << ' ' << was << ' ' << now << '\n';
        flipped |= was != now;
    }
    return mode ? now : was;
}
}
