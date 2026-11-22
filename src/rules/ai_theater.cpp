#include "rules/ai_theater.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_garrison.hpp"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <limits>
#include <set>
#include <string_view>

namespace ew4::rules {
CampaignStyle campaign_style(const CombatCountrySnapshot& nation) {
    if (nation.morale_pressure>0) return CampaignStyle::provisioning;
    const int army=nation.reform_level(ReformTrack::army_org), navy=nation.reform_level(ReformTrack::navy_transport);
    const int works=nation.reform_level(ReformTrack::ordnance_fort), food=nation.reform_level(ReformTrack::admin_mob);
    const int high=std::max({army,navy,works,food});
    if (high>0 && (army==high)+(navy==high)+(works==high)+(food==high)==1) {
        if (army==high) return CampaignStyle::field;
        if (navy==high) return CampaignStyle::maritime;
        if (works==high) return CampaignStyle::strongholds;
        return CampaignStyle::provisioning;
    }
    // Opening preferences follow the scenario's declared campaigns. Reforms
    // and actual shortages above take precedence for any country.
    const std::string_view tag=nation.name;
    if (tag=="gbr" || tag=="ned" || tag=="por" || tag=="spa" || tag=="den" || tag=="jap" ||
        tag=="nap" || tag=="pie" || tag=="alg" || tag=="vnm") return CampaignStyle::maritime;
    if (tag=="aus" || tag=="swe" || tag=="che" || tag=="kor" || tag=="pap" || tag=="hai" ||
        tag=="sax" || tag=="mar") return CampaignStyle::strongholds;
    if (tag=="chi" || tag=="rus" || tag=="bav" || tag=="egy" || tag=="sia" || tag=="usa")
        return CampaignStyle::provisioning;
    return CampaignStyle::field;
}

bool theater_target_live(const CombatSnapshot& board,int country,const TheaterOperation& op) {
    const auto& site=board.tiles.at(op.target);
    if (!site.construction) return false;
    if (op.mission==FrontMission::defend) return site.country==country;
    return hostile(board.countries.at(country).relationship_group,group_of(board,site));
}

static void old_detail(const CombatSnapshot& board,const CombatDefinitions& defs,int country,
                          int round,const FrontOrder& previous,FrontOrder& national,
                          const std::vector<TheaterOperation>& candidates) {
    const auto& nation=board.countries.at(country);
    std::set<std::uint64_t> busy{0,national.reserve_unit,national.expedition_ship,national.expedition_transport};
    std::set<int> sectors{national.sector};
    if (candidates.empty()) return;
    std::vector<int> available;
    for (int tile : nation.territory_order) {
        const auto& site=board.tiles[tile];
        if (!site.unit || site.terrain_id==1) continue;
        const auto& u=*site.unit;
        const auto category=defs.armies.at(u.definition_index).category;
        if (busy.contains(u.identity) || category==ArmyCategory::navy || category==ArmyCategory::fort ||
            u.behavior<0 || u.behavior>2 || u.behavior_round>0 || u.morale==-3 ||
            2LL*u.strength<u.maximum_strength || reserve_ai_garrison(board,defs,tile,true)) continue;
        available.push_back(tile);
    }
    for (auto op : candidates) {
        if (sectors.contains(op.sector) || board.grid.distance(op.target,national.target)<9 ||
            op.target==national.reserve_city) continue;
        const auto prior=std::find_if(previous.operations.begin(),previous.operations.end(),[&](const auto& old) {
            return old.target==op.target && old.mission==op.mission;
        });
        int line_score=std::numeric_limits<int>::min(), wing_score=line_score;
        for (bool wing : {false,true}) {
            for (int tile : available) {
                const auto& site=board.tiles[tile];
                const auto& u=*site.unit;
                if (busy.contains(u.identity) || u.identity==op.line) continue;
                const auto& army=defs.armies.at(u.definition_index);
                const int distance=board.grid.distance(tile,op.target);
                if (distance>8 || distance+3>=board.grid.distance(tile,national.target)) continue;
                const bool same=prior!=previous.operations.end() && u.identity==(wing?prior->wing:prior->line);
                const int score=8*same - 3*distance + (wing ? army.movement : 4*army.maximum_range);
                int& best=wing ? wing_score : line_score;
                if (score<=best) continue;
                best=score;
                (wing ? op.wing : op.line)=u.identity;
            }
        }
        if (!op.line || !op.wing) continue;
        op.issued_round=prior==previous.operations.end() ? round : prior->issued_round;
        national.operations.push_back(op);
        sectors.insert(op.sector);
        busy.insert(op.line);
        busy.insert(op.wing);
    }
}

static void new_detail(const CombatSnapshot& board,const CombatDefinitions& defs,int country,
                          int round,const FrontOrder& previous,FrontOrder& national,
                          const std::vector<TheaterOperation>& candidates) {
    const auto& nation=board.countries.at(country);
    std::set<std::uint64_t> busy{0,national.reserve_unit,national.expedition_ship,national.expedition_transport};
    std::vector<int> assigned_targets{national.target};
    if (candidates.empty()) return;
    std::vector<int> available;
    for (int tile : nation.territory_order) {
        const auto& site=board.tiles[tile];
        if (!site.unit || site.terrain_id==1) continue;
        const auto& u=*site.unit;
        const auto category=defs.armies.at(u.definition_index).category;
        if (busy.contains(u.identity) || category==ArmyCategory::navy || category==ArmyCategory::fort ||
            u.behavior<0 || u.behavior>2 || u.behavior_round>0 || u.morale==-3 ||
            2LL*u.strength<u.maximum_strength || reserve_ai_garrison(board,defs,tile,true)) continue;
        available.push_back(tile);
    }
    for (auto op : candidates) {
        if (op.target==national.reserve_city || std::any_of(assigned_targets.begin(),assigned_targets.end(),[&](int other) {
            return board.grid.distance(op.target,other)<5;
        })) continue;
        const auto prior=std::find_if(previous.operations.begin(),previous.operations.end(),[&](const auto& old) {
            return old.target==op.target && old.mission==op.mission;
        });
        int line_score=std::numeric_limits<int>::min(), wing_score=line_score;
        for (bool wing : {false,true}) {
            for (int tile : available) {
                const auto& site=board.tiles[tile];
                const auto& u=*site.unit;
                if (busy.contains(u.identity) || u.identity==op.line) continue;
                const auto& army=defs.armies.at(u.definition_index);
                const int distance=board.grid.distance(tile,op.target);
                if (distance>8 || std::any_of(assigned_targets.begin(),assigned_targets.end(),[&](int other) {
                    return distance+2>=board.grid.distance(tile,other);
                })) continue;
                const bool same=prior!=previous.operations.end() && u.identity==(wing?prior->wing:prior->line);
                const int score=8*same - 3*distance + (wing ? army.movement : 4*army.maximum_range);
                int& best=wing ? wing_score : line_score;
                if (score<=best) continue;
                best=score;
                (wing ? op.wing : op.line)=u.identity;
            }
        }
        if (!op.line || !op.wing) continue;
        op.issued_round=prior==previous.operations.end() ? round : prior->issued_round;
        national.operations.push_back(op);
        assigned_targets.push_back(op.target);
        busy.insert(op.line);
        busy.insert(op.wing);
    }
}

void detail_theater_forces(const CombatSnapshot& board,const CombatDefinitions& defs,int country,
                          int round,const FrontOrder& previous,FrontOrder& national,
                          const std::vector<TheaterOperation>& candidates) {
    // Austria and its enemies are varied independently. Its allies and neutrals
    // keep the baseline implementation. This selector exists only in this experiment.
#ifdef _MSC_VER
    char selection[3]{};
    std::size_t count=0;
    if (getenv_s(&count,selection,sizeof(selection),"EW4_THEATER_COMPARISON") || count!=3)
        throw std::invalid_argument("Expected two policy bits");
#else
    const auto* selection=std::getenv("EW4_THEATER_COMPARISON");
    if (!selection || std::string_view(selection).size()!=2) throw std::invalid_argument("Expected two policy bits");
#endif
    const bool changed=country==2 ? selection[0]=='1' :
        hostile(board.countries.at(2).relationship_group,board.countries.at(country).relationship_group) && selection[1]=='1';
    (changed ? new_detail : old_detail)(board,defs,country,round,previous,national,candidates);
}
}
