"""Emit observer copies only. Link them in place of their static archive members."""
from pathlib import Path
import sys

root, out = map(Path, sys.argv[1:3])
out.mkdir(parents=True, exist_ok=False)

def edit(body, old, new):
    if body.count(old) != 1:
        raise ValueError(old)
    return body.replace(old, new)


def emit(file, code):
    with (out / file).open('x', encoding='utf8', newline='\n') as f:
        f.write(code.rstrip() + '\n')


def read(file):
    return '#include "liability251.hpp"\n' + (root / 'src/rules' / file).read_text('utf8')


body = read("ai_influence.cpp")
needle = "        if (remain.money < 55 || remain.industry < 25) continue;"
body = edit(body, needle, """        const int old_sec = site_sector(position, tile_id);
        const auto was = balance_after_card(sector_funds(position,country,old_sec),card,price);
        const bool take = audit251::consider(0,position,country,card,tile_id,old_sec,sec,
                was.money >= 55 && was.industry >= 25, remain.money >= 55 && remain.industry >= 25);
        if (!take) continue;""")
emit('ai_influence.cpp', body)
body = read("ai_plan.cpp")
for advisor in (False, True):
    indent = ' ' * (20 if advisor else 12)
    guard = 'protect_psec_budget' if advisor else 'protect_budget'
    head = '\n' + indent + "const auto [site, payer] = production_account(position, definitions, country, *plan);\n"
    start = body.index(head) + len(head)
    end = body.index('\n', body.index('));', body.index(guard + ' = !abundant', start)))
    original = body[start:end]
    clone = original.replace('payer', 'prior').replace(guard + ' = ', 'const bool blocked = ')
    block = '\n'.join('    ' + line for line in clone.split('\n'))
    # Local scope is a lambda in order to shadow nothing in the production branch.
    mark = '1' if advisor else '2'
    inserted = indent + """const int prior = plan->card == 46 ? payer : site_sector(position,site);
""" + indent + 'const bool was_blocked = [&]() {\n' + block + '\n' + indent + '    return blocked;\n' + indent + '}();\n'
    inserted += original + '\n' + indent + guard + ' = !audit251::consider(' + mark + ',position,country,plan->card,site,prior,payer,!was_blocked,!' + guard + ');'
    body = body[:start] + inserted + body[end:]
emit("ai_plan.cpp", body)

# The optional world observer changes one planning call only. The initial
# platform/advisor state is identical within a pair and new receipts are local.
if len(sys.argv) == 4:
    world = (root / "tools/playthrough.cpp").read_text('utf8')
    world = edit(world, "        ++steps;\n        if (trace) trace->step", r"""        ++steps;
        audit251::tick=steps;
        audit251::mode=pulse251 && steps==1;
        audit251::flipped=false;
        if (trace) trace->step""")
    world = edit(world, "            if (trace) trace->ai_tick(tick,game.ai);", r"""            if(steps==1) require(planning && audit251::flipped,"Expected conflict on the first decision");
            if (trace) trace->ai_tick(tick,game.ai);""")
    world = edit(world, '        if (mode == "resume-world") {', r"""        if (mode == "resume-world") {
            require(argc==10 && (std::string_view(argv[9])=="0" || std::string_view(argv[9])=="1"),"Need pulse 0/1");
            pulse251=*argv[9]=='1';
            argc=9;""")
    emit('pulse251.cpp', '#include "liability251.hpp"\nstatic bool pulse251=false;\n' + world)
