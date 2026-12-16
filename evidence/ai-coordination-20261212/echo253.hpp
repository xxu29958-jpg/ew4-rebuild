#pragma once
// Only for copies compiled by shift253.py. None of these fields reach gameplay.
#include <array>
#include <iostream>
namespace audit253 {
inline int mask=0, tick=0;
inline std::array<unsigned,20> counts{};
inline bool simultaneous(){return (mask & 1)!=0;}
inline bool preserve(){return (mask & 2)!=0;}
inline bool reverse(){return (mask & 4)!=0;}
inline void emit() {
    std::cout<<"Q "<<tick;
    for(auto n:counts)std::cout<<' '<<n;
    std::cout<<'\n';
}
}
