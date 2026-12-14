"""Resolve sibling dependencies without importing or executing the selected source."""
import ast
from pathlib import PurePosixPath
import re
import sys


def local_cpp(text, names):
    result = set()
    for line in text.replace("\\\n", "").splitlines():
        directive = re.match(r'^\s*#\s*(?:include(?:_next)?|import)\b(.*)', line)
        if not directive:
            continue
        operand = directive[1].strip()
        if re.fullmatch(r'<[a-zA-Z_0-9]+>(?:\s*//.*)?', operand):
            continue
        sibling = re.fullmatch(r'"([a-zA-Z_0-9]+\.hpp)"(?:\s*//.*)?', operand)
        if not sibling or sibling[1] not in names:
            raise ValueError("expected a standard header or a local sibling: " + operand)
        result.add(sibling[1])
    return result


def local_py(text, names):
    result = set()
    for node in ast.walk(ast.parse(text)):
        if isinstance(node, ast.ImportFrom) and node.level:
            modules = [node.module] if node.module else [a.name for a in node.names]
            if node.level != 1 or any(m + ".py" not in names for m in modules):
                raise ValueError("import outside strategy_lab")
            result.update(m + ".py" for m in modules)
        elif isinstance(node, (ast.Import, ast.ImportFrom)):
            modules = [node.module] if isinstance(node, ast.ImportFrom) else [a.name for a in node.names]
            for m in modules:
                if m.split(".")[0] not in sys.stdlib_module_names:
                    raise ValueError("nonstandard Python dependency: " + m)
    return result


def closure(edges, source, package):
    need = set()
    work = [source, "__init__.py"] if package else [source]
    while work:
        name = work.pop()
        if name not in edges:
            raise ValueError("missing dependency: " + name)
        if name not in need:
            need.add(name)
            work.extend(edges[name])
    return sorted(need)


def select(files, components):
    """Files are committed or verified kit bytes. Public names exclude src/ and tools/."""
    paths = {}
    graph = {}
    entries = (("algorithms", "src/algorithms/", ".hpp"),
               ("search", "src/search/", ".hpp"),
               ("strategy_lab", "tools/strategy_lab/", ".py"))
    for directory, prefix, suffix in entries:
        names = {p[len(prefix):] for p in files if p.startswith(prefix) and p.endswith(suffix)}
        python = suffix == ".py"
        parse = local_py if python else local_cpp
        for name in names:
            if not re.fullmatch(r"[a-z0-9_]+", PurePosixPath(name).stem) or "/" in name:
                raise ValueError("unexpected component path")
            key = directory + "/" + name
            paths[key] = prefix + name
            refs = parse(files[paths[key]].decode("utf8"), names)
            if python and name != "__init__.py":
                refs.add("__init__.py")
            graph[key] = {directory + "/" + ref for ref in refs}
    # The C++ generator writes an include into a string rather than importing
    # the implementation. Include its target in the transferable set.
    if "strategy_lab/cpp_export.py" in graph:
        graph["strategy_lab/cpp_export.py"].add("algorithms/bayesian.hpp")
    roots = sorted(set(components) if components else set(paths))
    if not roots or not all(name in paths for name in roots):
        raise ValueError(f"empty or unknown selection: {sorted(set(roots) - paths.keys())}")
    needed = set()
    for root in roots:
        needed.update(closure(graph, root, False))
    result = {paths[key]: files[paths[key]] for key in sorted(needed)}
    if any(key.startswith("src/") for key in result):
        cmake = "cmake/StrategyLab.cmake"
        result[cmake] = files[cmake]
    return roots, result
