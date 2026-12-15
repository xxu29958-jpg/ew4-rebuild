"""Attach conditional export after a normal, timed national decision."""
from pathlib import Path
import sys

def build(folder, out):
    text = (folder / "transfer75.cpp").read_text(encoding="utf8")
    for a,b in (
        ("#include <bit>", '#include <bit>\n#include "search/conditional_table.hpp"'),
        ("if(argc!=2", "if(argc!=3"),
        ("        if(t.nodes_evaluated>96)", """        if(key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string::npos)
            throw std::invalid_argument("bad key");
        const auto root=fs::path(argv[2])/(key+".tsv");
        if(fs::exists(root))throw std::runtime_error("duplicate");
        std::ofstream stream(root);
        ew4::search::write_conditional_header(stream);
        ew4::search::write_conditional_rows(stream,t,t.round,t.country,t.info_set_hash);
        if(!stream.flush())throw std::runtime_error("table");
        if(t.nodes_evaluated>96)""")):
        assert text.count(a) == 1, a
        text = text.replace(a,b)
    out.open("x",encoding="utf8",newline="\n").write(text)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    build(Path(__file__).resolve().parent, Path(sys.argv[1]))
