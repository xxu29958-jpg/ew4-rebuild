"""One new rotation after the completed episodes. Keep the first computer tick of each seat."""
from hashlib import sha256
from pathlib import Path
import sys

source, target = map(Path, sys.argv[1:])
code = source.read_text(encoding="utf8")
if sha256(code.encode()).hexdigest() != "e0d9f4ce4a91221e438c460174ddcb480a15561ebd92bf31a0c755ef76d43660":
    raise ValueError("expected the playback used in 239")
anchor = "            const bool planning = !game.ai.submitted;"
if code.count(anchor) != 1:
    raise ValueError("tick")
code = code.replace(anchor, anchor + r'''
            static std::set<int> seen;
            if (planning && record && seen.insert(acting_country).second) {
                const auto name = "seat-" + std::to_string(acting_country) + ".ew4save";
                record->checkpoint(game, catalog.definitions, name.c_str());
                std::cerr << "K\t" << game.battle.round << '\t' << acting_country << '\t'
                          << game.position.delegated_turn << '\t' << steps << '\n';
            }''')
with target.open("x", encoding="utf8", newline="\n") as f:
    f.write(code)
