// Read-only comparison of two independent V29 checkpoints. Verify the game
// state and re-encode with the other viewport. No round is advanced.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace {
std::string read(const fs::path& p) {
    const auto bytes = ew4::tools::read_file(p);
    return std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size());
}
}
int main(int argc,char** argv) try {
    if (argc!=4) throw std::runtime_error("Expected assets and two V29 files");
    const fs::path assets=argv[1];
    const auto id=read(assets/"content-id.txt");
    std::istringstream in(read(assets/"combat-catalog.txt"));
    const auto defs=ew4::content::read_combat_catalog(in).definitions;
    using namespace ew4::persistence;
    const auto a=ew4::tools::read_file(argv[2]), b=ew4::tools::read_file(argv[3]);
    const auto x=decode_game_save(a,id,defs), y=decode_game_save(b,id,defs);
    if (x.format_version!=29 || y.format_version!=29 || x.generation!=y.generation ||
        x.state!=y.state || !x.viewport || !y.viewport ||
        encode_game_save(x.state,x.generation,defs,x.viewport)!=a ||
        encode_game_save(y.state,y.generation,defs,y.viewport)!=b ||
        encode_game_save(x.state,x.generation,defs,y.viewport)!=b ||
        encode_game_save(y.state,y.generation,defs,x.viewport)!=a)
        throw std::runtime_error("Snapshots differ beyond viewport");
    std::cout<<"generation\tsame_bytes\tstate\tswap_xy_scale\told_x\told_y\told_scale\tnew_x\tnew_y\tnew_scale\n"
             <<x.generation<<'\t'<<(a==b)<<"\t1\t1"<<std::setprecision(9);
    for (const auto& view : {*x.viewport,*y.viewport})
        std::cout<<'\t'<<view.x<<'\t'<<view.y<<'\t'<<view.scale;
    std::cout<<'\n';
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
