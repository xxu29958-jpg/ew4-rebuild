"""After draw50-client.py, capture the review preceding the new U forecast."""
from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
s = src.read_text(encoding="utf8")


def insert(needle, text):
    global s
    assert s.count(needle) == 1
    s = s.replace(needle, text + "\n" + needle)


insert("namespace fs = std::filesystem;", r"""
static int step53 = 0;
static void note53(int seat, std::string_view name, std::int64_t amount) {
    if (name == "g_field" || name.starts_with("u_"))
        std::cerr << "OP\t" << step53 << '\t' << seat << '\t' << name << '\t' << amount << '\n';
}
""")
insert("    int tick=0, queued=", "    operator_counter = note53;")
insert("        const auto pending=g.ai.submitted;", """
        step53 = tick;
        std::optional<runtime::GameState> root53;
        if (g.battle.round == 2 && seat == 25 && !g.ai.submitted && !g.ai.followup && prompt == TurnPrompt::none)
            root53 = g;
""")
insert("        reviews+=w.reviewed;", r"""
        if (w.reviewed && root53) {
            const auto bytes53=persistence::encode_game_save(*root53, original.generation, defs, original.viewport);
            require(persistence::decode_game_save(bytes53,content,defs).state == *root53,"Review changed");
            const fs::path path53=output.parent_path() / "EGY2.ew4save";
            require(!fs::exists(path53), "Duplicate EGY review");
            std::ofstream tmp(path53,std::ios::binary);
            tmp.write(reinterpret_cast<const char*>(bytes53.data()),std::streamsize(bytes53.size()));
            require(bool(tmp),"Review save failed");
            std::cerr << "SAVED\t" << tick << '\t' << seat << '\n';
        }
""")
with out.open("x", encoding="utf8", newline="\n") as f:
    f.write(s)
