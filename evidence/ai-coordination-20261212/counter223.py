"""Compile short counterexample controls in an isolated directory with MSVC.
Args: project root, new scratch directory, optional separate test file.
The source tree and game libraries are never written.
"""

from pathlib import Path
import subprocess
import shutil
import sys

if not __debug__:
    raise RuntimeError("assertions required")
root, dest = map(Path, sys.argv[1:3])
test = Path(sys.argv[3]) if len(sys.argv) == 4 else root / "tests/portfolio_test.cpp"
if root.resolve() in dest.resolve().parents:
    raise ValueError("use separate scratch directory")
sample = (
    test.read_text("utf8").split("int main(")[0]
    + """
int main() try {
    residual_draws();
    interrupted_draw();
    last_paid_quote();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\\n';
    return 1;
}
"""
)
variants = {
    "control": None,
    "missed_read": ("TerminalCost terminal(false, charge_limit < final_limit);", "TerminalCost terminal;"),
    "charged_confirmation": (
        "auto rxs = cursor < final_limit ? responses()",
        "auto rxs = cursor < charge_limit ? responses()",
    ),
    "partial_revisit": ("next_draw != static_cast<int>(dets.size()) ||", ""),
    "no_reserve": ("final_limit - unseen - 1 : final_limit;", "final_limit : final_limit;"),
    "count_alias": ("int unseen = final_width;", "int unseen = static_cast<int>(finalists.size());"),
}
for name, edit in variants.items():
    d = dest / name
    d.mkdir(parents=True)
    shutil.copytree(root / "src/search", d / "search")
    header = d / "search/panel_search.hpp"
    if edit:
        src = header.read_text("utf8")
        before, after = edit
        assert src.count(before) == 1
        header.write_text(src.replace(before, after), encoding="utf8", newline="\n")
    (d / "trial.cpp").write_text(sample, encoding="utf8", newline="\n")
    compile = subprocess.run(
        ["cl.exe", "/nologo", "/std:c++20", "/EHsc", "/DNDEBUG", "/utf-8", "/Isearch", "trial.cpp"],
        cwd=d,
        capture_output=True,
        timeout=90,
    )
    if compile.returncode:
        raise RuntimeError((name, compile.stdout[-600:]))
    proc = subprocess.run([d.resolve() / "trial.exe"], cwd=d, capture_output=True, timeout=30)
    print(name, proc.returncode, proc.stderr.decode("utf8").strip(), flush=True)
    assert proc.returncode == int(bool(edit)) and (not edit or proc.stderr)
