from pathlib import Path
import subprocess,sys
repo,here,out=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
p=(here/'transfer75.cpp').read_text(encoding='utf8')
p=edit(p,'int main(int argc,char**argv) try {','#include "joint_execution_record.hpp"\n\nint main(int argc,char**argv) try {')
p=edit(p,'    if(argc!=2','    if(argc!=3')
p=edit(p,'        const auto stop=Clock::now();',r'''        const auto stop=Clock::now();
        const auto log=fs::path(argv[2])/key;
        if(!fs::create_directory(log))throw std::logic_error("present");
        ew4::tools::JointExecutionRecord record(log);
        record.predicted(t);
        for(const auto& c:t.candidates){
            if (!c.counter_unit_id && !c.counter_path.empty())throw std::logic_error("residual path");
        }''')
with (out/'consumer.cpp').open('x',encoding='utf8',newline='\n')as f:f.write(p)
with (out/'old.cpp').open('xb')as f:f.write(subprocess.check_output(
    ['git','-C',repo,'show','88d7192b6d2fc085dc18f0a156fbc9bf0baefc43:src/rules/theater_forward_model.cpp']))
