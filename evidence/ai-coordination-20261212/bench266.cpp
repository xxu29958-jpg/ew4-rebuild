// Playback of recorded vectors only. No search, rules, or save input here.
#include "rules/calibrated_combat_model.hpp"
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace ew4::rules;
using Bits=std::array<unsigned,5>;
struct Input {
    char kind{};
    CombatFeatureVector features{};
    Bits expected{};
};
unsigned bits(float x) { return std::bit_cast<unsigned>(x); }

template<bool selected>
Bits read(const CalibratedCombatModel& m, const Input& in) {
    if constexpr (selected) {
        if(in.kind=='F') {
            const auto a=m.predict_subfront(in.features);
            return {bits(a.p_siege_capture),bits(a.p_front_hold),bits(a.friendly_attrition_mean),
                    bits(a.enemy_attrition_mean),bits(a.predictive_sigma)};
        }
        if(in.kind=='U') {
            const auto a=m.predict_urgency(in.features);
            return {bits(a.p_siege_capture),bits(a.friendly_attrition_mean)};
        }
        const auto a=m.predict_withdrawal(in.features);
        return {bits(a.mean),bits(a.epistemic_std)};
    } else {
        const auto a=m.predict_all(in.features);
        if(in.kind=='F')
            return {bits(a.p_siege_capture),bits(a.p_front_hold),bits(a.friendly_attrition_mean),
                    bits(a.enemy_attrition_mean),bits(a.combined_epistemic_sigma())};
        if(in.kind=='U')return {bits(a.p_siege_capture),bits(a.friendly_attrition_mean)};
        return {bits(a.withdrawal_survival_mean),bits(a.withdrawal_survival_epistemic_std)};
    }
}
template<bool selected>
void measure(const std::vector<Input>& set,int index,int repetitions) {
    using Clock=std::chrono::steady_clock;
    const auto& m=default_calibrated_combat_model();
    const auto start=Clock::now();
    std::uint64_t total=0;
    for(int k=0;k<repetitions;++k)
        for(const auto& x:set) {
            const auto y=read<selected>(m,x);
            if(y!=x.expected) throw std::runtime_error("bits");
            total+=y[0]+y[1]+y[2]+y[3]+y[4];
        }
    const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    std::cout<<index<<' '<<selected<<' '<<set.size()<<' '<<repetitions<<' '<<ns<<' '<<total<<'\n';
}
} // namespace

int main(int argc,char**argv) try {
    if(argc<2)return 2;
    std::vector<Input> set;
    for(int i=1;i<argc;++i) {
        std::ifstream in(argv[i]);
        std::string raw;
        while(std::getline(in,raw)) {
            std::istringstream s(raw);
            Input v;
            s>>v.kind;
            if(v.kind=='P'||v.kind=='C')continue;
            if(v.kind!='F'&&v.kind!='W'&&v.kind!='U')throw std::runtime_error("record");
            s>>std::hex;
            for(auto& x:v.features.x) {
                unsigned u{};
                s>>u;
                x=std::bit_cast<float>(u);
            }
            for(int j=0;j<(v.kind=='F'?5:2);++j)s>>v.expected[static_cast<std::size_t>(j)];
            std::string rest;
            if(!s||s>>rest)throw std::runtime_error("arity");
            set.push_back(v);
        }
        if(!in.eof())throw std::runtime_error("input");
    }
    if(set.empty())return 2;
    std::cout<<"sizes "<<sizeof(CalibratedCombatModel)<<' '<<sizeof(CalibratedCombatPrediction)<<' '
             <<sizeof(SubfrontPrediction)<<' '<<sizeof(UrgencyPrediction)<<' '<<sizeof(RidgePrediction)<<'\n';
    measure<false>(set,-1,1);
    measure<true>(set,-1,1);
    for(int j=0;j<12;++j) {
        if(j%2==0)measure<false>(set,j,4);
        measure<true>(set,j,4);
        if(j%2!=0)measure<false>(set,j,4);
    }
    return 0;
} catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 1; }
