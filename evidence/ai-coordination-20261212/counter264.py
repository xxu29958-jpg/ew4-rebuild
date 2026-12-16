"""Keep each paid exposure set fixed. Requote a reward without rerunning a horizon."""
from pathlib import Path
import sys
here=Path(__file__).resolve().parent
build,prior=map(Path,sys.argv[1:3])
sys.path.insert(0,str(prior))
from pulse254 import change


def emit(name,t):
    with (build/name).open('x',encoding='utf8',newline='\n')as f:f.write(t)


t=(here/'drive264.cpp').read_text('utf8')
t=change(t,'int main(int argc,char**argv) try {','bool billed264=false;\nint main(int argc,char**argv) try {')
t=change(t,'    if(argc!=3)return 2;','''    if(argc!=4)return 2;
    billed264=std::stoi(argv[3])!=0;''')
t=change(t,'    while(std::cin>>key','    int last=0;\n    while(std::cin>>last>>key')
t=change(t,'        while(eligible()){','        while(eligible() && tick<last){')
emit('choice.cpp',t)
t=(build/'rollout.cpp').read_text("utf8")
t=change(t,'    double score = objective_value(ctx, s1) - objective_value(ctx, s0);',
r'''    struct Both {
        double before,after;
        void operator+=(double x) {before+=x; after+=x;}
        void operator-=(double x) {before-=x; after-=x;}
    };
    const auto initial264=objective_value(ctx,s1)-objective_value(ctx,s0);
    Both score{initial264,initial264};''')
t=change(t,'            score += static_cast<double>(rec) * 1.4 * ctx.w_def;',r'''            const int gross=std::min(int(f1.max_strength-f1.strength),int(t1.supply_value));
            score.before+=static_cast<double>(gross)*1.4*ctx.w_def;
            score.after+=static_cast<double>(rec)*1.4*ctx.w_def;''')
t=change(t,'    m.score = static_cast<int>(std::lround(score));',r'''    before264=static_cast<int>(std::lround(score.before));
    after264=static_cast<int>(std::lround(score.after));
    m.score=billed264?after264:before264;
    std::cout<<"X "<<audit253::tick<<' '<<observe262::paid.size()<<' '<<before264<<' '<<after264;
    for (int i=0;i<n;++i) {
        const int u=g.order[i];
        const auto& a=ctx.actions[u][g.action_idx[u]];
        if(a.kind==OepActionKind::wait)continue;
        const int bi=std::clamp<int>(g.blitz_idx[u],0,std::max(0,int(ctx.blitz_counts[u])-1));
        const auto& b=ctx.blitz_options[u][bi];
        std::cout<<' '<<u<<','<<int(a.kind)<<','<<int(a.landing_idx)<<','<<int(a.target_idx)
                 <<','<<int(a.via_tile_idx)<<','<<a.surge_entry<<','<<a.requires_vacant_landing
                 <<','<<int(b.kind)<<','<<int(b.dest_idx)<<','<<int(b.via_tile_idx);
    }
    std::cout<<'\n';''')
token='    if (field.weight_sum) rank_wavefront_leaf(field, g, leaf);'
t=change(t,token,token+r'''
    if(g.ply1_score!=(billed264?after264:before264)||observe262::paid.empty()||s1!=observe262::outcomes.back()
        ||std::abs(g.total_score)>1000000)std::terminate();
    const auto convert=[&](int base)->std::int64_t {
        const int total=g.total_score+(base-g.ply1_score);
        return field.weight_sum?wavefront_key(field,total,g.potential_delta):std::int64_t(total);
    };
    std::cout<<"V "<<audit253::tick<<' '<<observe262::paid.size()-1<<' '<<g.rank_key<<' '
             <<convert(before264)<<' '<<convert(after264)<<' '<<g.ply2_delta<<' '<<g.ply3_gain
             <<' '<<g.total_score<<' '<<g.has_ply2<<' '<<g.has_ply3<<' '<<g.potential_delta<<'\n';''')
emit("both.cpp","extern bool billed264;\nstatic int before264=0,after264=0;\n"+t)
