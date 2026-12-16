"""Create an isolated first-tick intervention host from the 239 observer."""
from hashlib import sha256
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from make145 import edit

source, dest = map(Path, sys.argv[1:3])
s = source.read_text(encoding="utf8")
if sha256(s.encode()).hexdigest() != "e0d9f4ce4a91221e438c460174ddcb480a15561ebd92bf31a0c755ef76d43660":
    raise ValueError("wrong replay host")
s = edit(s, "int measured_step = 0;", 'int measured_step = 0;\n#include "pulse242.hpp"')
anchor = "        if (mode == \"resume-world\") {"
s = edit(s, anchor, anchor + """
            require(argc==15,"need a single intervention record");
            pulse.country=std::stoi(argv[9]);
            pulse.cap=std::stoi(argv[10]);
            pulse.route=std::stoi(argv[11]);
            pulse.bits=std::stoi(argv[12]);
            pulse.expected=std::stoi(argv[13]);
            pulse.paid=std::stoi(argv[14]);
            decision_observer=&pulse;
            argc=9;""")
at = "                      read_policy(argv[5]),read_policy(argv[6]),argv[8],last_round,tuning,changes);"
s = edit(s, at, at + """
            require(pulse.fired==(pulse.country>=0),"missing pulse");
            decision_observer=nullptr;""")
s = edit(s, """            const auto tick = runtime::advance_computer_play(game, catalog.definitions,
                current.relationship_group == friendly_group ? human_policy : opposition);""",
         r"""            const bool test=planning && pulse.country==acting_country && !pulse.fired;
            std::optional<CombatDefinitions> local;
            if(test) {
                audit145::sink.start(pulse.cap,pulse.route);
                meters241::finish=pulse.route==3?pulse.cap:0;
                if(pulse.bits!=3) {
                    local=catalog.definitions;
                    auto& op=local->ai_ablation.operator_trial;
                    op.seat=acting_country;
                    op.override_operators=true;
                    op.mask=static_cast<unsigned>(pulse.bits);
                }
            }
            static std::pair<int,int> previous{-1,-1};
            const std::pair<int,int> now{actor_round,acting_country};
            if(previous!=now) {
                Trial242::snapshot('b',game.position,actor_round,acting_country);
                previous=now;
            }
            const auto tick = runtime::advance_computer_play(game, local?*local:catalog.definitions,
                current.relationship_group == friendly_group ? human_policy : opposition);
            if(test) {
                require(pulse.fired,"expected first review");
                audit145::sink.armed=false;
                meters241::finish=0;
            }
            if (game.battle.round!=actor_round || game.turn.current_country!=acting_country)
                Trial242::snapshot('e',game.position,actor_round,acting_country);""")
s = edit(s, 'if (label=="meter_nodes") require(value>=0 && value<=96, "node limit");', r'''const bool controlled = audit145::sink.armed && seat==pulse.country;
        if (label=="meter_nodes") require(value>=0 && value<=(controlled?pulse.cap:96), "node limit");''')
s = edit(s, 'if (label=="meter_bits") require(value==3, "inactive operators");',
         'if (label=="meter_bits") require(value==(controlled?pulse.bits:3), "operator mask");')
with dest.open("x", encoding="utf8", newline="\n") as f:
    f.write('#include "hook145.hpp"\n#include "meters241.hpp"\n' + s)
