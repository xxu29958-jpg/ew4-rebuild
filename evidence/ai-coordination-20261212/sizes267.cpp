#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/theater_scsa.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
using namespace ew4::rules;
using namespace ew4::rules::theater_search;

int main(int argc,char** argv) {
    if(argc!=4)return 2;
    namespace fs = std::filesystem;
    const fs::path assets(argv[1]);
    const auto read=[&](const char* p) {
        std::ifstream f(assets/p,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f),{});
    };
    std::istringstream in(read("combat-catalog.txt"));
    const auto d=content::read_combat_catalog(in).definitions;
    auto raw=tools::read_file(fs::path(argv[2]));
    auto v=persistence::decode_game_save(raw,read("content-id.txt"),d);
    auto enc=persistence::encode_game_save(v.state,1,d,{});
    if(v.format_version!=29 || enc!=tools::read_file(fs::path(argv[3])) ||
       raw!=persistence::encode_game_save(v.state,v.generation,d,v.viewport))return 3;
    std::cout<<sizeof(AbstractSubFront)<<' '<<sizeof(SimSubFront)<<' '<<sizeof(SectorData)<<' '
             <<sizeof(AbstractSectorState)<<' '<<sizeof(AbstractTheaterWorld)<<' '<<sizeof(ReachabilityCache)<<' '
             <<v.generation<<' '<<bool(v.viewport)<<' '<<raw.size()<<' '<<enc.size()<<'\n';
}
