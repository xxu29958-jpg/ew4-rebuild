#include "runtime/campaign_progress.hpp"
#include "runtime/career_state.hpp"
#include "runtime/new_game.hpp"
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "persistence/save_store.hpp"
#include "file_bytes.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace ew4::runtime;
namespace fs = std::filesystem;
void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}
CampaignCatalog catalog() {
    CampaignCatalog data{"completion-test", {}};
    for (int line = 0; line < 6; ++line)
        for (int mission = 0; mission < 3; ++mission) {
            CampaignScenario scenario{};
            scenario.line = line;
            scenario.mission = mission;
            scenario.originally_hidden = mission == 2;
            data.scenarios[std::to_string(line)+"-"+std::to_string(mission)] = std::move(scenario);
        }
    return data;
}
CareerState career(int line = 0) {
    CareerState state;
    state.campaign = CampaignProgress{"completion-test", {}};
    state.campaign_result = CampaignResult{9,5,0,50};
    state.active_campaign_file = std::to_string(line)+"-1";
    state.badges = 20;
    headquarters(state).medals = 100;
    return state;
}
void basic() {
    const auto data = catalog();
    // Independently transcribed SceneComplete rows, including the displayed
    // refresh count even when the actual refresh balance is already capped.
    constexpr CampaignCompletionReward rows[]{{0,1,1},{50,0,1},{50,0,1},{0,1,1},{50,0,1},{0,1,1}};
    for (int line = 0; line < 6; ++line) {
        auto state = career(line);
        const auto before = state;
        require(campaign_completion_available(state,data) && state==before,"Eligibility changed state");
        auto expected = before;
        expected.campaign->completion_claimed[line] = true;
        expected.campaign_result->completion = rows[line];
        expected.badges += rows[line].badges;
        headquarters(expected).medals += rows[line].medals;
        headquarters(expected).refresh_progress = 150;
        require(complete_campaign_line(state,data) && state==expected,"First completion differs from original row");
        require(!complete_campaign_line(state,data) && state==expected,"Duplicate acknowledgement paid twice");
        state.campaign_result->completion.reset();
        expected.campaign_result->completion = CampaignCompletionReward{};
        require(complete_campaign_line(state,data) && state==expected,"Replay must show zero additional rewards");
    }
    auto state = career();
    state.active_campaign_file = "0-0";
    auto before = state;
    require(!complete_campaign_line(state,data) && state==before,"Nonfinal mission paid a completion bonus");
    state.active_campaign_file = "0-2";
    state.campaign->lines[0][2].hidden = false;
    before = state;
    require(!complete_campaign_line(state,data) && state==before,"Optional hidden mission replaced the normal finale");
    state = career();
    state.campaign_result->stars = 0;
    before = state;
    require(!complete_campaign_line(state,data) && state==before,"Defeat paid a completion bonus");
    state = career();
    headquarters(state).refresh_progress = 450;
    require(complete_campaign_line(state,data) && headquarters(state).refresh_progress==450 &&
            state.campaign_result->completion->refreshes==1,"Refresh cap or displayed award differs");
    std::cout << "PASS: six line rewards, duplicate/replay, normal/hidden finale, defeat, full-state neutrality and refresh cap\n";
}
void reference(const char *path) {
    std::ifstream input(path);
    std::string tag;
    int version;
    require(bool(input>>tag>>version) && tag=="EW4-COMPLETION" && version==1,"Original completion header");
    const auto data = catalog();
    int flags=0, refreshes=0;
    while (input>>tag && tag!="END") {
        auto state = career();
        if (tag=="FLAG") {
            int line,repeat,before,after;
            require(bool(input>>line>>repeat>>before>>after) && repeat>=0 && repeat<=1,"Original flag input");
            state = career(line);
            state.campaign->completion_claimed.at(line) = before!=0;
            require(complete_campaign_line(state,data) && state.campaign->completion_claimed.at(line)==(after!=0),
                    "Original flag state mismatch");
            require((state.campaign_result->completion->refreshes==0)==(before!=0),"Duplicate reward guard mismatch");
            ++flags;
        } else if (tag=="REFRESH") {
            int before,count,after;
            require(bool(input>>before>>count>>after) && count==1,"Original refresh input");
            headquarters(state).refresh_progress = before;
            require(complete_campaign_line(state,data) && headquarters(state).refresh_progress==after,
                    "Original refresh endpoint mismatch");
            ++refreshes;
        } else throw std::runtime_error("Unknown original row");
    }
    require(tag=="END" && flags==12 && refreshes==9 && !(input>>tag),"Incomplete original observations");
    std::cout << "PASS: 12 original flag observations and 9 original refresh endpoint observations\n";
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    require(bool(input),"Missing qualification input");
    std::ostringstream output; output<<input.rdbuf(); return output.str();
}
struct Inputs {
    fs::path assets;
    ew4::content::CombatCatalog combat;
    CampaignCatalog campaigns;
    explicit Inputs(const fs::path &path) : assets(path) {
        std::istringstream definitions(text(path/"combat-catalog.txt"));
        combat = ew4::content::read_combat_catalog(definitions);
        std::istringstream campaign_data(text(path/"campaigns.txt"));
        campaigns = read_campaign_catalog(campaign_data,text(path/"campaign-content-id.txt"));
    }
    ew4::persistence::SavedCareer read(const fs::path &path) const {
        return ew4::persistence::decode_career_save(ew4::tools::read_file(path),text(assets/"content-id.txt"),
                    text(assets/"profile-content-id.txt"),combat.definitions);
    }
    void write(const fs::path &path,const CareerState &state) const {
        require(!fs::exists(path),"Do not overwrite fixture evidence");
        const auto bytes=ew4::persistence::encode_career_save(state,1,combat.definitions);
        std::ofstream output(path,std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
        output.close();
        require(bool(output),"Fixture write failed");
        require(read(path).state==state,"Completion save changed state");
    }
};
void fixtures(const Inputs &data,const fs::path &legacy,const fs::path &output) {
    using namespace ew4;
    require(!fs::exists(output) && fs::create_directories(output),"Fixture directory must be new");
    const auto prior=data.read(legacy);
    require(prior.format_version==9,"Expected existing qualified v9 input");
    const auto migration=output/"migration";
    fs::create_directory(migration);
    fs::copy_file(legacy,migration/"slot-a.ew4save");
    persistence::save_career(migration,prior.state,data.combat.definitions,prior.generation);
    const auto restored=persistence::load_career(migration,prior.state.content_id,prior.state.profile_content_id,
                                                data.combat.definitions);
    require(restored.saved && restored.saved->format_version==10 && restored.saved->state==prior.state,
            "Existing career changed during completion format upgrade");
    require(tools::read_file(migration/("format-v9-generation-"+std::to_string(prior.generation)+".ew4save"))==
                tools::read_file(legacy),"Original v9 bytes not preserved");
    for(int line=0;line<2;++line) {
        std::string file;
        int final=-1;
        for(const auto &[name,entry]:data.campaigns.scenarios)
            if(entry.line==line && !entry.originally_hidden && !entry.alternate && entry.mission>final) {
                file=name;final=entry.mission;
            }
        require(final>=0,"Missing real normal finale");
        auto state=prior.state;
        state.campaign->lines[line][final].unlocked=true;
        state.campaign->lines[line][final].hidden=false;
        state.campaign->lines[line][final].best_stars=0;
        state.campaign->completion_claimed[line]=false;
        const auto battle=reference::read_battle_data(tools::read_file(data.assets/file),reference::PayloadKind::scenario);
        const auto world=reference::read_world_map(tools::read_file(data.assets/(battle.header.map_id()==1?"europe.bin":"america.bin")));
        auto game=new_game(battle,world,data.combat,state.content_id,1,-1,1729);
        start_campaign_battle(state,std::move(game),file+"-completion63",data.campaigns,file);
        state.battle->battle.player_won=true;
        state.battle->battle.round=data.campaigns.scenarios.at(file).five_star_round;
        state.battle->turn.prompt=rules::TurnPrompt::none;
        state.battle->turn.dialogue.reset();
        require(settle_campaign_battle(state,data.campaigns),"Controlled finale settlement failed");
        data.write(output/("line-"+std::to_string(line)+"-pending.ew4save"),state);
        require(complete_campaign_line(state,data.campaigns),"Controlled finale completion failed");
        data.write(output/("line-"+std::to_string(line)+"-complete.ew4save"),state);
        state.campaign_result->completion.reset();
        state.campaign_result->previous_best=5;
        state.campaign_result->awarded_medals=0;
        data.write(output/("line-"+std::to_string(line)+"-repeat.ew4save"),state);
        std::cout<<"Controlled finale fixture: "<<file<<"; not natural campaign completion\n";
    }
    std::cout<<"PASS: v9 original-byte backup, full-state v10 migration, controlled first/repeat fixtures\n";
}
int main(int argc,char **argv) {
    try {
        if(argc==5 && std::string(argv[1])=="--fixtures") fixtures(Inputs(argv[2]),argv[3],argv[4]);
        else if(argc==6 && std::string(argv[1])=="--compare") {
            const Inputs data(argv[2]);
            auto expected=data.read(argv[3]).state;
            const std::string action=argv[5];
            require(action=="same" || action=="entry" || action=="complete" || action=="entry-complete","Unknown expected action");
            if(action=="entry" || action=="entry-complete") {
                // Native resume reapplies the saved campaign technology before
                // drawing music; controlled raw BTL fixtures use that same path.
                synchronize_campaign_technology(expected,data.campaigns);
                prepare_battle_entry_random(*expected.battle);
                restore_battle_entry_units(*expected.battle,data.combat.definitions);
                select_battle_music(*expected.battle);
            }
            if(action=="complete" || action=="entry-complete")
                require(complete_campaign_line(expected,data.campaigns),"Expected completion rejected");
            require(expected==data.read(argv[4]).state,"Full career differs from completion action replay");
            std::cout<<"PASS: complete career matches "<<action<<", including bank, flags, receipt, battle and both random streams\n";
        } else {
            basic();
            if (argc==3 && std::string(argv[1])=="--reference") reference(argv[2]);
            else require(argc==1,"Expected --reference, --fixtures or --compare");
        }
    } catch (const std::exception &error) { std::cerr<<error.what()<<'\n'; return 1; }
}
