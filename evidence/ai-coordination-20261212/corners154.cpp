#include "risk.hpp"
#include <algorithm>
#include <vector>
#include <iostream>
using namespace ew4::search;
int main(){
    auto print=[](std::vector<int> v,int fee=0){
        auto r=summarize_risk(v,{0.25,fee,0,0});
        std::cout<<r.expected_val<<' '<<r.worst_val<<' '<<r.total_score<<'\n';
        return r.total_score;
    };
    if(print({-3,2,2,2})!=-1 || print({-1,0,0,0})!=0) return 1;
    if(print({0,1,1,1},1)!=-1 || print({-1,0,0,0})!=0) return 2;
    if(print({-6,10,-6,10})!=0 || print({0,0,0,0})!=0 || print({-6,10,0,0})!=-1) return 3;
    if(print({57,47,127,57})!=66 || print({57,47,127,57,65,65,65,65})!=64 ||
       print({65,65,65,65,65,65,65,65})!=65) return 4;
    if(print({61,51,131,61,65,65,65,65})!=67) return 5;
    // The same physical distribution occurs with and without the first
    // task dimension fixed. Total mass 40, tested here without float costs.
    std::vector<int> stay(40,38), react(40,38);
    stay[0]=-10;
    std::fill_n(react.begin(),20,34);
    if(print(stay)!=35 || print(react)!=36) return 6;
    const auto first=summarize_risk(stay,{.25,0,0,0});
    const auto second=summarize_risk(react,{.25,0,0,0});
    if(first.expected_val!=36||first.worst_val!=33||
       second.expected_val!=36||second.worst_val!=34)return 7;
}
