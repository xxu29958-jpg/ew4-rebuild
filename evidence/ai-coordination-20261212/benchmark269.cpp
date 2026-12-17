// Replay the observed sector maps and incoming prefixes. No game simulation.
#include "rules/theater_sector_key.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <tuple>

using ew4::rules::belief_detail::SectorMapFold;
using Map = std::vector<std::uint8_t>;
struct Entry {
    std::size_t map;
    std::uint64_t prefix, expected;
};
static std::uint64_t raw(std::uint64_t h,const Map& items){
    for(std::uint64_t v:items)h^=v+UINT64_C(0x9e3779b97f4a7c15)+(h<<6)+(h>>2);
    return h;
}

int main(){
    std::vector<Map> states(1);
    std::vector<Entry> uses;
    std::string cat;
    while(std::cin>>cat){
        if(cat=="R"){
            Entry entry{states.size()-1,0,0};
            if(!(std::cin>>entry.prefix>>entry.expected))throw std::runtime_error("incomplete prefix");
            uses.push_back(entry);
        }else if(cat=="D"){
            std::string value;
            if(!(std::cin>>value) || value.size()%2)throw std::runtime_error("unreadable map");
            auto& bytes=states.emplace_back();
            for(std::size_t i=0;i<value.size();i+=2)
                bytes.push_back(static_cast<std::uint8_t>(std::stoul(value.substr(i,2),nullptr,16)));
        }else throw std::runtime_error("unknown receipt");
    }
    if(uses.empty())throw std::runtime_error("no records");
    std::cout<<states.size()-1<<' '<<uses.size()<<' '<<sizeof(SectorMapFold)<<'\n';
    for(int rep=-1;rep<12;++rep){
        for(int j=0;j<2;++j){
            const bool memo=j!=((rep+1)%2);
            std::uint64_t key=0;
            const auto before=std::chrono::steady_clock::now();
            {
                SectorMapFold fold;
                for(const auto& trial:uses){
                    const auto& bytes=states[trial.map];
                    const auto val=memo?fold.append(trial.prefix,bytes):raw(trial.prefix,bytes);
                    if(val!=trial.expected)throw std::runtime_error("result");
                    key=(key*31)+val;
                }
            }
            const auto after=std::chrono::steady_clock::now();
            auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(after-before).count();
            std::cout<<rep<<' '<<int(memo)<<' '<<ns<<' '<<key<<'\n';
        }
    }
}
