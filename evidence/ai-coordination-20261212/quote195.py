"""Add only a passive quote observer. Stop before the second purchase is executed."""
from pathlib import Path
import sys
report,repo,dest=map(Path,sys.argv[1:4])
sys.path[:0]=[str(report)]
from arms152 import create
from make145 import edit
if not (dest/"orders152.cpp").exists():create(repo,report,dest)
s=(dest/"orders152.cpp").read_text(encoding="utf8")
m=(repo/"src/rules/ai_front_economy.cpp").read_text(encoding="utf8")
s=edit(s,"int main(int argc",'''void capture195(int tile,int card,int sector,int anchor,int distance,int priority,int score,int best,int balance) {
    row("Q",tile,card,sector,anchor,distance,priority,score,best,balance);
}
int main(int argc''')
s=edit(s,'            if(result.status==AiTickStatus::country_advanced)', '''            if(tick==3)break;
            if(result.status==AiTickStatus::country_advanced)''')
s=edit(s,'        ensure(first && queued==applied+rejected', '''        ensure(tick==3 && first && queued==2 && applied==1 && !rejected && g.ai.submitted, "boundary");
        if(tick==3)continue;
        ensure(first && queued==applied+rejected''')
x='''            if (score > best) {
                best = score;
                plan = AiPlan{card, tile, tile, tile, AiPlanKind::card};'''
n=m.index("std::optional<AiPlan> front_recruitment")
m=m[:n]+edit(m[n:],x,'''            ::capture195(tile,card,sec,anchor_target,best_dist,anchor_prio,score,best,sec_funds.money);
'''+x)
m='void capture195(int,int,int,int,int,int,int,int,int);\n'+m
for f,data in (("quotes.cpp",s),("recruit.cpp",m)):
    path=dest/f
    if path.exists():assert path.read_text(encoding="utf-8")==data
    else:path.open("x",encoding="utf-8",newline="\n").write(data)
