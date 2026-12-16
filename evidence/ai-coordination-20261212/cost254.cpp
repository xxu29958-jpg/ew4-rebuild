// Primitive timing only. No simulation, planner, AI state, or global clock in a decision.
#include "algorithms/ordered_terms.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

using Tape=ew4::algorithms::OrderedTerms;
using Book=ew4::algorithms::SinglePayments;
using Claim=Book::Claim;
using Row=std::vector<Claim>;

double fill(const Row& row,Tape* tape){
    Tape::Sum v(-1.5,tape,row.size());
    int k=0;
    for (const auto& c:row){
        v.begin(k++);
        v+=0.1*k;
        if(c.key>=0)v.add_claim(c.key,c.maximum,c.credit,2.25);
        else v+=c.credit+2.25;
        v.add_product(-0.02,c.maximum);
    }
    return v.finish();
}
void check(bool ok){if (!ok)throw std::runtime_error("invalid replay");}
static void test(std::mt19937& rng) {
    const auto sample=[&](){
        const auto ceiling=double(10+rng()%90);
        return Claim{int(rng()%15)-1,ceiling,ceiling*double(rng()%65)/64};
    };
    for(int i=0;i<4096;++i){
        Row left(1+rng()%35),right(left.size());
        for(auto& c:left)c=sample();
        for(auto& c:right)c=sample();
        if(i%2==0){
            right=left;
            for(auto& c:right)c.key=sample().key;
        }
        Tape a,b,next;
        fill(left,&a);fill(right,&b);
        for(int j=0;j<3;++j){
            const int k=int(rng()%left.size());
            left[k]=right[k];
            const auto expect=fill(left,nullptr);
            check(a.substitute(k,b)==expect);
            check(a.replay(*b.block(k),next)==expect);
            a=std::move(next);
        }
    }
}
template<bool old>
double cost(const std::vector<Row>& rows,int count) {
    double out=0;
    for(int i=0;i<count;++i){
        const auto& row=rows[i%rows.size()];
        if constexpr(old){
            double v=-1.5;
            int k=0;
            for(const auto& c:row) {
                v+=0.1*(++k);
                v+=c.credit+2.25;
                v+=-0.02*c.maximum;
            }
            out+=v;
        } else out+=fill(row,nullptr);
    }
    return out;
}
int main(){
    using Clock=std::chrono::steady_clock;
    std::mt19937 rng(254);
    test(rng);
    std::cout<<"sizes "<<sizeof(Claim)<<' '<<sizeof(Book)<<' '<<sizeof(Tape::Sum)<<' '<<sizeof(Tape)<<'\n';
    const int count=100000;
    for(const int distinct:{0,1,2,6,8,9,16}){
        std::vector<Row> rows(107,Row(16));
        for(auto& row:rows)
            for(int k=0;k<16;++k)
                row[k]={!distinct?-1:k%distinct,80.,double(rng()%80+1)};
        for(int i=0;i<12;++i){
            const auto start=Clock::now();
            const auto v=i%4==0||i%4==3?cost<true>(rows,count):cost<false>(rows,count);
            const auto d=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            std::cout<<"time "<<distinct<<' '<<i<<' '<<count<<' '<<d<<' '<<v<<'\n';
        }
    }
}
