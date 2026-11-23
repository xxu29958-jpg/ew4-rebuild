#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {

inline int group_of(const CombatSnapshot& position, const CombatTileSnapshot& tile) {
    return tile.country ? position.countries.at(*tile.country).relationship_group : 5;
}

inline bool hostile(int own_group, int other_group) {
    return own_group != other_group && other_group != 4 && other_group != 5;
}

inline DiplomaticPairKey make_diplomatic_key(int a, int b) {
    return a <= b ? DiplomaticPairKey{a, b} : DiplomaticPairKey{b, a};
}

inline bool uses_theater_diplomacy(const CombatSnapshot& board) {
    return board.city_industry && !board.diplomacy.empty();
}

inline DiplomaticStatus diplomatic_status(const CombatSnapshot& board, int a, int b) {
    if (a == b) return DiplomaticStatus::allied;
    if (!board.countries.contains(a) || !board.countries.contains(b)) return DiplomaticStatus::neutral;
    if (uses_theater_diplomacy(board)) {
        const auto found = board.diplomacy.find(make_diplomatic_key(a, b));
        if (found != board.diplomacy.end()) return found->second.status;
    }
    const int ga = board.countries.at(a).relationship_group;
    const int gb = board.countries.at(b).relationship_group;
    if (ga == 4 || gb == 4 || ga == 5 || gb == 5) return DiplomaticStatus::neutral;
    return ga == gb ? DiplomaticStatus::allied : DiplomaticStatus::war;
}

inline bool countries_hostile(const CombatSnapshot& board, int a, int b) {
    if (a == b || !board.countries.contains(a) || !board.countries.contains(b)) return false;
    if (uses_theater_diplomacy(board)) return diplomatic_status(board, a, b) == DiplomaticStatus::war;
    return hostile(board.countries.at(a).relationship_group, board.countries.at(b).relationship_group);
}

inline bool countries_allied(const CombatSnapshot& board, int a, int b) {
    if (!board.countries.contains(a) || !board.countries.contains(b)) return false;
    if (a == b) return true;
    if (uses_theater_diplomacy(board)) return diplomatic_status(board, a, b) == DiplomaticStatus::allied;
    const int ga = board.countries.at(a).relationship_group;
    const int gb = board.countries.at(b).relationship_group;
    return ga != 4 && ga != 5 && ga == gb;
}

inline bool countries_can_pass(const CombatSnapshot& board, int mover, int owner) {
    if (!board.countries.contains(mover) || !board.countries.contains(owner)) return false;
    if (mover == owner) return true;
    if (uses_theater_diplomacy(board)) {
        const auto status = diplomatic_status(board, mover, owner);
        return status == DiplomaticStatus::allied || status == DiplomaticStatus::military_access;
    }
    return board.countries.at(mover).relationship_group == board.countries.at(owner).relationship_group;
}

inline bool countries_share_supply_port(const CombatSnapshot& board, int a, int b) {
    if (a == b || !board.countries.contains(a) || !board.countries.contains(b)) return false;
    if (uses_theater_diplomacy(board)) return countries_can_pass(board, a, b);
    return countries_allied(board, a, b);
}

inline bool can_claim_territory(const CombatSnapshot& board, int country, const CombatTileSnapshot& tile) {
    return !tile.country || tile.country == country || !uses_theater_diplomacy(board) ||
           countries_hostile(board, country, *tile.country);
}

inline bool tile_hostile_to(const CombatSnapshot& board, int country, const CombatTileSnapshot& tile) {
    return tile.force_country() && countries_hostile(board, country, *tile.force_country());
}

} // namespace ew4::rules
