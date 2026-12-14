"""Extract a one-decision diagnostic. Only writes to a fresh scratch folder.
Use with sources from 1364ccb. Compile three units with enabled rules.
For the separate exhaustive diagnostic, link root.cpp and cert.cpp only.
Bit 1 admits a detour with an occupied direct route, bit 2 requires the
conditional path for a follow-up, bit 4 checks additional vacant moves.
"""
from pathlib import Path
import sys

root=Path(sys.argv[1]).resolve(strict=True)
out=Path(sys.argv[2]).resolve()
if out.is_relative_to(root):
    raise ValueError("scratch output only")
out.mkdir()
rules=root/'src/rules'
obs=Path(__file__).resolve().parent
driver=(obs/'steps99.cpp').read_text(encoding='utf8')
def change(s,a,b):
    if s.count(a)!=1:raise ValueError(a)
    return s.replace(a,b)
def save(file,text):
    with (out/file).open('x',encoding='utf8',newline='\n')as f:f.write(text)
driver=change(driver,"int main(int argc","int mask120 = 0;\nint main(int argc")
driver=change(driver,"const int limit=std::stoi(argv[2]);","""const int limit=1;
    mask120=std::stoi(argv[2]);
    if (mask120<0 || mask120>7) return 2;
    operator_counter=[](int seat, std::string_view name, std::int64_t n){
        if (name.starts_with("oep_vacant") || name.starts_with("g_"))
            std::cerr<<"OP\\t"<<seat<<'\\t'<<name<<'\\t'<<n<<'\\n';
    };""")
driver=change(driver,"const auto initial=g;","""const auto initial=g;
        for (const auto& [country,s]:g.position.countries)
            std::cerr<<"SEAT\\t"<<country<<'\\t'<<s.name<<'\\t'<<s.army_country_name<<'\\n';""")
save("root.cpp",driver)
def unit(name):
    return '#include <iostream>\nextern int mask120;\n'+(rules/('ai_oep_'+name+'.cpp')).read_text(encoding='utf8')
portfolio=change(unit('portfolio'),'ctx.theater_rollout && enemy_blockers == 1 &&',
                 '(mask120 & 1) && ctx.theater_rollout && enemy_blockers == 1 &&')
portfolio=change(portfolio,'{OepActionKind::move_only, cl.local_idx, -1, cl.via_idx};',
                 '{OepActionKind::move_only, cl.local_idx, -1, static_cast<std::int8_t>((mask120 & 2) ? cl.via_idx : -1)};')
save("portfolio.cpp",portfolio)
tactics=change(unit('tactics'),'if (reclaim && !selected_fixture_seed)',
   r'''std::cerr<<"DECISION\t"<<seed<<'\t'<<n_units<<'\t'<<pop_size<<'\t'<<gens<<'\t'
                 <<saved_first<<'\t'<<previous.complete_reuses()<<'\n';
        const auto trace120=[&](const char* stage,const OepGenome& plan){
            std::cerr<<stage<<'\t'<<plan.ply1_score<<'\t'<<plan.ply2_delta<<'\t'<<plan.ply3_gain<<'\t'
                     <<plan.total_score<<'\t'<<plan.potential_delta<<'\t'<<plan.rank_key<<'\t'
                     <<plan.has_ply2<<'\t'<<plan.has_ply3;
            const auto world=[&](int index){return index<0 ? -1 : ctx.initial_state.tiles[index].world_tile;};
            for (int k=0;k<n_units;++k) {
                const int slot=plan.order[k];
                const auto& a=ctx.actions[slot][plan.action_idx[slot]];
                const auto& b=ctx.blitz_options[slot][plan.blitz_idx[slot]];
                std::cerr<<'\t'<<ctx.friendly_world_tiles[slot]<<','<<int(a.kind)<<','<<world(a.landing_idx)
                         <<','<<world(a.target_idx)<<','<<world(a.via_tile_idx)<<','<<int(b.kind)
                         <<','<<world(b.dest_idx)<<','<<world(b.via_tile_idx);
            }
            std::cerr<<'\n';
        };
        trace120("PRIOR",pop[0]);
        if ((mask120 & 4) && reclaim && !selected_fixture_seed)''')
tactics=change(tactics,'previous.complete_reuses(), pop[0], scratch_s1, diagnostics);',
   'previous.complete_reuses(), pop[0], scratch_s1, diagnostics);\n        trace120("FINAL",pop[0]);')
save("tactics.cpp",tactics)

# Independent exhaustive diagnostic. Use with mask 7 and the archived step-11 cut.
observer=(obs/'release120-prefix.inc').read_text(encoding='utf8')
body=unit('clearance')
needle='const auto saved = entry;'
body=change(body,needle,needle+'\n        check_prefix120(ctx,f,trial.index,trial.action.landing_idx,visible);')
save("cert.cpp",observer+'\n'+body)
