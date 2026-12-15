#pragma once
#include <iostream>
#include <stdexcept>
#include <string>
namespace projection149 {
struct Stop {};
inline std::string key;
template<class... T> void out(const char* kind,const T&... values) {
    std::cout<<kind<<'\t'<<key;
    ((std::cout<<'\t'<<values),...);
    std::cout<<'\n';
}
}
