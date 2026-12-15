from pathlib import Path
import sys
q=Path(sys.argv[1])
src=q/'subset/src/search'
src.mkdir(parents=True)
s=(q/"src/search/adversary.hpp").read_text("utf8")
key="        if (record) {"
extra=r'''        if (!record && !current_.empty()) {
            for (auto it = first; it != paid_.end(); ++it) {
                if (it->group == group &&
                    std::includes(it->requests.begin(), it->requests.end(), current_.begin(), current_.end())) {
                    std::cout << "SUBSET\t" << it->requests.size() << '\t' << current_.size() << '\n';
                    return true;
                }
            }
        }
'''
assert s.count(key)==1
with (src/'adversary.hpp').open("x",encoding="utf8",newline="\n")as f:
 f.write(s.replace(key,extra+key))
