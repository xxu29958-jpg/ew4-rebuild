// Compare the recorded pair's initial saves with the original pre-command
// checkpoint under the public save codec. A viewport is not simulation state.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace ew4;
std::string read_data(const fs::path& path) {
    const auto data=tools::read_file(path);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}

int main(int argc,char** argv) try {
    if (argc!=3) throw std::runtime_error("assets track");
    const fs::path assets(argv[1]),folder(argv[2]);
    const auto content_id=read_data(assets/"content-id.txt");
    std::istringstream catalog(read_data(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    std::string tag,file;
    while(std::cin>>tag && std::getline(std::cin>>std::ws,file)) {
        const auto original=tools::read_file(file);
        const auto state=persistence::decode_game_save(original,content_id,defs);
        const auto first=tools::read_file(folder/(tag+"-0")/"initial.ew4save");
        if(first!=tools::read_file(folder/(tag+"-3")/"initial.ew4save"))
            throw std::runtime_error("pair mismatch");
        const auto loaded=persistence::decode_game_save(first,content_id,defs);
        if(!(loaded.state==state.state) ||
           persistence::encode_game_save(state.state,loaded.generation,defs,loaded.viewport)!=first)
            throw std::runtime_error("state change");
        std::cout<<tag<<' '<<state.format_version<<' '<<loaded.format_version<<' '
                 <<(original==first)<<' '<<(loaded.generation==state.generation)<<' '
                 <<(loaded.viewport==state.viewport)<<'\n';
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
