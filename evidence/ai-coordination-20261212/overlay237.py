"""Build an isolated planner translation unit for the conditional experiment."""
from hashlib import sha256
from pathlib import Path
import sys


def replay(source):
    original = (source/"src/rules/ai_plan.cpp").read_text("utf8")
    if sha256(original.encode()).hexdigest() != "3e6f9c8ff06264330938f9cb110bee980b8354773622f5d8693ece4aeaa6202f":
        raise ValueError("expected the planner at the introducing commit")
    lines = original.splitlines(True)
    lines[993:995] = ["            return last_purchase(order);\n"]
    lines[795:797] = ["            if (position.city_industry && world_command) return last_purchase(psec_order);\n"]
    lines[711:715] = ["            return last_purchase(order);\n"]
    lines[584:584] = """    const auto last_purchase = [&](const FrontOrder& mandate) -> std::optional<AiPlan> {
        if (!world_command) return {};
        if (auto prior = recover_field_army(position,definitions,battle,country,bounds,vis)) return prior;
        return service::evaluate(position,definitions,country,battle.round,mandate,vis);
    };
""".splitlines(True)
    lines[7:7] = ['#include "rules/ai_service.hpp"\n']
    data = "".join(lines)
    if sha256(data.encode()).hexdigest() != "48b46e6cec68ae0f591638b89d74459c6d61c6db246d069fdf3bf65832ae74ae":
        raise ValueError("incorrect reconstruction")
    return data


if __name__ == "__main__":
    code = replay(Path(sys.argv[1]))
    with Path(sys.argv[2]).open("x", encoding="utf8", newline="\n") as f:
        f.write(code)
