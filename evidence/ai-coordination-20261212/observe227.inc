#include "rules/ai_oep_internal.hpp"
// Offline recording only. Checks the meaning of a proof key independently
// of whether the planner actually requested another expensive extension.
#include <iostream>
#include <map>
#include <sstream>
#include <vector>
#include <stdexcept>

extern std::string label227;
namespace audit227 {
using namespace ew4::rules::oep_detail;
inline std::ostringstream trace;
inline void begin(const std::string& key) {label227=key;trace.str("");trace.clear();}
inline void end(){std::cerr<<trace.str();}
template<class... Args> void row(const char* tag,const Args&... args){
    trace<<label227<<'\t'<<tag;
    ((trace<<'\t'<<args),...);
    trace<<'\n';
}

inline void record(const ClusterContext& c,const OepGenome& g,const char* tag){
    const auto ordered=evaluation_key(c,g,OepIdentity::genome);
    const auto key=evaluation_key(c,g,OepIdentity::reply);
    trace<<label227<<'\t'<<tag<<'\t'<<g.signature<<'\t'<<g.rank_key<<'\t'<<g.ply1_score
         <<'\t'<<g.ply2_delta<<'\t'<<g.ply3_gain<<'\t'<<g.has_ply2<<'\t'<<g.has_ply3<<'\t'
         <<g.total_score<<'\t'<<g.potential_delta;
    for (const auto& ids : {ordered,key}) {
        trace<<'\t';
        for (int j=0;j<c.initial_state.friendly_count;++j) trace<<ids[j]<<',';
    }
    trace<<'\n';
}
inline bool same(const OepGenome& a,const OepGenome& b){
    return a.ply1_score==b.ply1_score && a.ply2_delta==b.ply2_delta && a.ply3_gain==b.ply3_gain &&
           a.has_ply2==b.has_ply2 && a.has_ply3==b.has_ply3 && a.total_score==b.total_score &&
           a.rank_key==b.rank_key && a.potential_delta==b.potential_delta;
}

struct Entry {
    LocalClusterState board;
    OepGenome value;
};

// The reference computation is never returned to the search. Only the
// offline observer allocates these states. Re-evaluate each nominal need,
// not any hypothetical move that never entered this decision.
struct Witness {
    std::vector<OepGenome> calls;
    void check(const ClusterContext& ctx,const OepEvaluationCache& scores) const {
        std::map<OepEvaluationKey,Entry> seen;
        int repeats=0;
        for(int i=-scores.count;i<static_cast<int>(calls.size());++i) {
            auto g=i<0?scores.deep[-1-i].result:calls.at(i);
            const auto key=evaluation_key(ctx,g,OepIdentity::reply);
            const auto prev=g;
            LocalClusterState state{};
            g.ply1_score=simulate_ply1_genome(ctx,g,state).score;
            evaluate_flexible_horizon(ctx,g,state,true,nullptr);
            if (i<0 && !same(g,prev)) throw std::logic_error("receipt returned a different evaluation");
            if (const auto f=seen.find(key);f!=seen.end()) {
                if(i<0 || !same(g,f->second.value) || !(state==f->second.board))
                    throw std::logic_error("unproven equivalence");
                ++repeats;
            } else {
                if(i>=0) throw std::logic_error("missing proof");
                seen.emplace(key,Entry{state,g});
            }
        }
        row("proof",seen.size(),repeats);
    }
};
}
