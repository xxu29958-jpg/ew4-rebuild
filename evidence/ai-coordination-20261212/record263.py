"""Run only on a separate host build. Preserve the regular game and budgets."""
from pathlib import Path
import subprocess
import sys
from shutil import copyfile

a,d=map(Path,sys.argv[1:3])
here=Path(__file__).resolve().parent
prior=Path(sys.argv[3]) if len(sys.argv)>3 else here
sys.path.insert(0,str(prior))
from pulse254 import change
d.mkdir()
subprocess.run([sys.executable,'-B','-I','-S','-X','utf8',prior/'observe262.py',a,d/'old',prior],check=True)


def emit(tag,t):
    with (d/tag).open('x',encoding='utf8',newline='\n')as out:out.write(t)


def old(name):
    return (d/'old'/name).read_text('utf8')


copyfile(here/'uptake263.hpp',d/'uptake263.hpp')
t=(prior/'receipt262.hpp').read_text('utf8')
t=change(t,'inline std::vector<Review> paid;',"""inline int selected_record=-1;
inline std::vector<Review> paid;""")
t=change(t,'    v.bind(ctx,g);','    if(!stream)return;\n    v.bind(ctx,g);')
t=change(t,'        witness=&v;','        selected_record=int(&v-paid.data());\n        witness=&v;')
emit('receipt262.hpp',t)
h=old('readback254.hpp')
h=change(h,'#include "receipt262.hpp"','#include "uptake263.hpp"')
h=change(h,'        observe262::check(b,definitions,seat,obs,action);',
'''        (void)definitions;
        uptake263::spent(b,action);''')
emit('readback254.hpp',h)

t=change(old('tactics.cpp'),'    observe262::start();','    uptake263::start();')
t=change(t,'    readback254::sequence(ctx,best,n_units,country,position);',
'''    uptake263::selected_index=observe262::selected_record;
    uptake263::frontier(ctx,best);
    readback254::sequence(ctx,best,n_units,country,position);''')
t=change(t,'            return plan;\n        }\n    }\n\n    // All cluster units',
'''            return uptake263::issue(ctx,best,position,definitions,country,order,vis,u_slot,*plan);
        }
    }

    // All cluster units''')
t=change(t,'            return AiPlan{-1, lead_request.source, lead_request.source, -1, AiPlanKind::move_or_wait};',
'''            return uptake263::issue(ctx,best,position,definitions,country,order,vis,0,
                                    AiPlan{-1,lead_request.source,lead_request.source,-1,AiPlanKind::move_or_wait});''')
emit('tactics.cpp',t)
t=change(old('rollout.cpp'),'#include "receipt262.hpp"','#include "uptake263.hpp"')
t=change(t,'    if (field.weight_sum) rank_wavefront_leaf(field, g, leaf);',
'''    if (field.weight_sum) rank_wavefront_leaf(field, g, leaf);
    uptake263::complete(g,s1);''')
emit('rollout.cpp',t)
p=(a/'tools/playthrough.cpp').read_text('utf8')
p=change(p,'        if (mode == "resume-world") {',
r'''        if (mode == "resume-world") {
            require(argc==12,"Specify mode, fresh extra directory and saved comparison or dash");
            uptake263::init(argv[10],std::stoi(argv[9]),argv[11]);
            readback254::live=true;
            decision_observer=&readback254::observer;
            argc=9;''')
p=change(p,'            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,advisor_seed,',
    '            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,campaign_seed.value_or(advisor_seed),')
p=change(p,'argv[8],last_round,tuning,changes);','argv[8],last_round,tuning,changes);\n            uptake263::finish();')
p=change(p,'        ++steps;\n        if (trace) trace->step',r'''        ++steps;
        uptake263::transfer(game.turn.current_country,game.battle.round,steps);
        if (trace) trace->step''')
p=change(p,'            const auto tick = runtime::advance_computer_play(game, catalog.definitions,',r'''            std::optional<runtime::GameState> shadow263;
            if(!uptake263::arm && uptake263::recorded!=3 && !uptake263::prior.empty() &&
               planning && !game.ai.followup)shadow263=game;
            const auto tick = runtime::advance_computer_play(game, catalog.definitions,''')
p=change(p,'            if (trace) trace->ai_tick(tick,game.ai);',r'''            if(uptake263::caught){
                require(shadow263.has_value() && game.ai.submitted,"no pre-decision copy");
                const auto key=uptake263::name(uptake263::caught);
                const auto cut=uptake263::folder/(key+".ew4save");
                tools::write_checkpoint(cut,*shadow263,catalog.definitions);
                const auto probe=persistence::decode_game_save(tools::read_file(cut),shadow263->content_id,catalog.definitions);
                require(probe.state==*shadow263,"saved cut did not round trip");
            }
            if(uptake263::arm && steps==1)
                require(uptake263::compared && game.ai.submitted,"missing initial paid alternative");
            if (trace) trace->ai_tick(tick,game.ai);''')
emit('play.cpp','#include "readback254.hpp"\n'+p)
