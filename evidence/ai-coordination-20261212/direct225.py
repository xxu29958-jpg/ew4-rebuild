"""Generate the paired visit instrument and an optional separate, full-rule witness."""

from pathlib import Path
import shutil
import sys

if not __debug__:
    raise RuntimeError("checks required")
src, dest = map(Path, sys.argv[1:3])
here = Path(__file__).resolve().parent
probe = (here / "capture200.cpp").read_text("utf8")
probe = probe.replace("#ifdef EW4_EXTENSION_TRACE", "#if 1")
field = r"""<< v.pending_layer << '\n';"""
assert probe.count(field) == 1
probe = probe.replace(field, r"""<< v.pending_layer << '\t' << v.attempt.reused_steps << '\n';""")
dest.mkdir(exist_ok=True)
if len(sys.argv) > 3:
    if sys.argv[3] != "reference":
        raise ValueError("unknown mode")
    # Reuse all three equality checks from the paid-composition review.
    sys.path.insert(0, str(here))
    from witness215 import instrument

    for rel in (
        "algorithms/ordered_terms.hpp",
        "rules/theater_forward_model.hpp",
        "rules/theater_forward_internal.hpp",
        "rules/theater_forward_model.cpp",
    ):
        target = dest / "src" / rel
        target.parent.mkdir(exist_ok=True, parents=True)
        if target.exists():
            raise FileExistsError(target)
        shutil.copyfile(src / "src" / rel, target)
    instrument(dest)
    file = dest / "src/rules/theater_forward_model.cpp"
    witness = file.read_text("utf8")
    needle = 'std::cout << "AUDIT'
    assert witness.count(needle) == 1
    file.write_text(witness.replace(needle, 'std::cerr << "AUDIT'), "utf8", newline="\n")
    marker = "        observation::pending.emplace_back();"
    assert probe.count(marker) == 1
    probe = probe.replace(
        marker,
        marker
        + r"""
        std::cerr << "DECISION\n";""",
    )
with (dest / "probe.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(probe)
