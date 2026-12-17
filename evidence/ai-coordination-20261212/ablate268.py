"""Local comparison of the existing active reconnaissance switch for one controller."""
from pathlib import Path
import sys


def create(root):
    text=(root/'controller.cpp').read_text('utf8')
    for token,mod in (('const auto d=content::read_combat_catalog(file).definitions;',
                       'auto d=content::read_combat_catalog(file).definitions;'),
                      ('        audit268::start(seat,key);',
                       '''        audit268::start(seat,key);
        d.ai_ablation.only_country=seat;
        d.ai_ablation.disable_active_recon=true;''')):
        if text.count(token)!=1:raise ValueError(token)
        text=text.replace(token,mod)
    with (root/'mute.cpp').open('x',encoding='utf8',newline='\n')as out:out.write(text)


if __name__=='__main__':create(Path(sys.argv[1]))
