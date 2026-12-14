"""Export fixed-size Bayesian predictors to C++ aggregates without a runtime dependency."""
import math
import re
from typing import Sequence

from .bayesian import LaplaceLogisticModel, EmpiricalBayesRidgeModel


def fmt_f32(val: float) -> str:
    """Format finite float32 literal with explicit 'f' suffix (/W4 /WX & -Wpedantic safe)."""
    if not math.isfinite(val) or abs(val) > 3.40282346e38:
        raise ValueError("parameter is not a finite float32")
    if abs(val) < 1e-35:
        return "0.0f"
    s = f"{val:.8g}"
    if "e" not in s and "E" not in s and "." not in s:
        s += ".0"
    return s + "f"


def format_cpp_array(values: Sequence[float], indent: str = "        ", per_line: int = 6) -> str:
    lines: list[str] = []
    n = len(values)
    for start in range(0, n, per_line):
        chunk = [fmt_f32(v) for v in values[start:start + per_line]]
        comma = "," if (start + per_line) < n else ""
        lines.append(indent + ", ".join(chunk) + comma)
    return "\n".join(lines)


def check_head(model, dim, *, binary):
    kind = LaplaceLogisticModel if binary else EmpiricalBayesRidgeModel
    if not isinstance(model, kind) or model.feature_indices != list(range(dim - 1)):
        raise ValueError("wrong head type or deployment feature order")
    if len(model.weights) != dim or len(model.cholesky_lower_packed) != dim * (dim + 1) // 2:
        raise ValueError("wrong fitted dimensions")
    if model.fitted:
        if binary and model.temperature <= 0:
            raise ValueError("nonpositive calibration temperature")
        if not binary and model.noise_variance < 0:
            raise ValueError("negative variance")


def head_assignments(name, model, dim, *, binary):
    """Assign model.<name> in a caller-provided aggregate. Preserve defaults on missing heads."""
    if not re.fullmatch(r"[a-zA-Z][a-zA-Z0-9_]*", name) or dim < 1:
        raise ValueError("invalid C++ member or design dimension")
    packed = dim * (dim + 1) // 2
    if model is not None:
        check_head(model, dim, binary=binary)
    fitted = model is not None and model.fitted
    weights = model.weights if fitted else [0.0] * dim
    chol = model.cholesky_lower_packed if fitted else [0.0] * packed
    scalars = ({"temperature": 1.0, "l2_lambda": 1.0} if binary else
               {"noise_variance": 0.04, "alpha": 1.0, "beta": 25.0})
    prefix = f"    model.{name}."
    result = [prefix + "fitted = " + ("true" if fitted else "false") + ";"]
    for field, fallback in scalars.items():
        value = getattr(model, field) if fitted else fallback
        result.append(prefix + field + " = " + fmt_f32(value) + ";")
    for field, data in (("weights", weights), ("cholesky_lower_packed", chol)):
        result.append(prefix + field + " = {{\n" + format_cpp_array(data) + "\n    }};")
    return "\n".join(result)


def predictor_header(task, norm, models, *, schema, training_sha256, namespace):
    """Generate an immutable, named C++ predictor. The consumer must check schema and feature order."""
    if not re.fullmatch(r"[a-zA-Z][a-zA-Z0-9_]*", namespace):
        raise ValueError("invalid C++ namespace")
    if not re.fullmatch(r"[0-9a-f]{64}", training_sha256):
        raise ValueError("missing dataset identity")
    if not all(re.fullmatch(r"[a-zA-Z0-9_.:-]+", name) for name in (schema, *task.features)):
        raise ValueError("invalid schema or feature name")
    n = len(task.features)
    means, stds = norm
    if len(means) != n or len(stds) != n or any(v <= 0 for v in stds):
        raise ValueError("invalid fitted transform")
    fields = [(h[0], kind) for heads, kind in ((task.binary, "Logistic"), (task.fractions, "Ridge"))
              for h in heads]
    if set(models) != {name for name, _ in fields} or not all(m and m.fitted for m in models.values()):
        raise ValueError("incomplete deployment model")
    names = ", ".join(f'"{name}"' for name in task.features)
    lines = [
        "#pragma once",
        '#include "bayesian.hpp"',
        "#include <string_view>",
        "",
        f"namespace {namespace} {{",
        f'inline constexpr std::string_view schema = "{schema}";',
        f'inline constexpr std::string_view training_sha256 = "{training_sha256}";',
        f"inline constexpr std::array<std::string_view, {n}> features{{{names}}};",
        "struct Predictor {",
        f"    std::array<float, {n}> means{{}};",
        f"    std::array<float, {n}> stds{{}};",
    ]
    for name, kind in fields:
        lines.append(f"    ew4::algorithms::Bayesian{kind}Head<{n + 1}> {name}{{}};")
    lines.extend([
        f"    auto design(const std::array<float, {n}>& raw) const noexcept {{",
        "        return ew4::algorithms::standardize(raw, means, stds);",
        "    }",
        "};",
        "inline constexpr Predictor predictor = [] {",
        "    Predictor model;",
        "    model.means = {{",
        format_cpp_array(means),
        "    }};",
        "    model.stds = {{",
        format_cpp_array(stds),
        "    }};",
    ])
    for name, kind in fields:
        lines.append(head_assignments(name, models[name], n + 1, binary=kind == "Logistic"))
    lines.extend(["    return model;", "}();", f"}} // namespace {namespace}", ""])
    return "\n".join(lines)
