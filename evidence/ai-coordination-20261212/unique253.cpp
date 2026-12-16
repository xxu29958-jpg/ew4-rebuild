// Compare recorded decisions by all encoded gameplay fields, omitting
// only codec metadata. Buckets propose matches. The final test is exact.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include <filesystem>
#include <iostream>
#include <sstream>
#include <map>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace ew4;
std::string read_data(const fs::path& path) {
    const auto data=tools::read_file(path);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("assets");
    const fs::path assets(argv[1]);
    const auto content_id=read_data(assets/"content-id.txt");
    std::istringstream catalog(read_data(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    std::map<std::uint64_t,std::vector<std::pair<std::string,fs::path>>> known;
    const auto decode=[&](const fs::path& f) {
        return persistence::decode_game_save(tools::read_file(f),content_id,defs).state;
    };
    std::string tag,file;
    while(std::cin>>tag && std::getline(std::cin>>std::ws,file)) {
        const auto state=decode(file);
        const auto normalized=persistence::encode_game_save(state,1,defs);
        std::uint64_t sum=0;
        for(auto v:normalized)sum=sum*UINT64_C(1099511628211)+std::uint64_t(v);
        auto& bucket=known[sum];
        std::string repr=tag;
        for(const auto& [key,location]:bucket) {
            if(decode(location)==state) {
                repr=key;
                break;
            }
        }
        if(repr==tag)bucket.emplace_back(tag,file);
        std::cout<<tag<<' '<<repr<<'\n';
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
