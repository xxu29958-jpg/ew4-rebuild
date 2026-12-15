// Observe a hypothetical local pass at a single visible tile. The tactical
// build stops before returning a choice. Nothing gets submitted.
#define main unused183
#include "parents52-capture.cpp"
#undef main
struct EndLocal183 {};
int main(int argc,char** argv) try{
    if(argc!=3)return 2;
    auto bytes=tools::read_file(fs::path(argv[2]));
    if(sha(bytes)!="a7f3094efeffdf5bc361e34bb1bfaeba56d5588e9f6a666f2cea52975c6079a1")return 3;
    const fs::path assets=argv[1];
    std::istringstream catalog(read_file_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    auto g=persistence::decode_game_save(bytes,read_file_text(assets/"content-id.txt"),defs).state;
    if(g.turn.current_country!=23||!computer_turn(g.position,23)||g.ai.submitted||g.battle.player_won)return 4;
    (void)runtime::advance_computer_play(g,defs,AiPolicy::enhanced);
    return 5;
}catch(const EndLocal183&){return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
