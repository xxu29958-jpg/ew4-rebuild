"""Make temporary observation units. Supply repo, existing evidence directory and a new scratch directory."""
from pathlib import Path
import sys


def edit(s, a, b):
    if s.count(a) != 1:
        raise ValueError("source anchor drift: " + a[:64])
    return s.replace(a, b)


def install(source, template, target):
    here = Path(__file__).resolve().parent
    target.mkdir(exist_ok=True)
    head = '#include "hook145.hpp"\n'
    src = source / "src/rules"

    def write(name, data):
        with (target / name).open("x", encoding="utf-8", newline="\n") as f:
            f.write(data)

    joint = (src / "theater_joint_tree.cpp").read_text(encoding="utf-8")
    joint = edit(joint, "    PreparedDecision prepared(board, defs, battle, country, config);",
                 """    auto experiment = config;
    experiment.max_node_budget = audit145::sink.generate(config.max_node_budget);
    PreparedDecision prepared(board, defs, battle, country, experiment);""")
    write("joint145.cpp", head + joint)

    surge = (src / "theater_joint_surge.cpp").read_text(encoding="utf-8")
    steps = [
        'note_operator(view.country, "u_considered");',
        "const auto lead = lead_directive(base);",
        "if (lead->mission != FrontMission::advance || !is_vis_hostile_occupied_land_city(view, t)) continue;",
        "if (board.grid.distance(v.tile, t) != 1 || !available(v)) continue;",
        "!available(e)) continue;",
    ]
    for i, at in enumerate(steps):
        surge = edit(surge, at, at + f"\n        audit145::sink.count({i});")
    for i, at in enumerate(["if (++attempts > 24) return {};", "if (!proof && i.prep) {",
                            'note_operator(view.country, "u_forecast");'], 5):
        if surge.count(at) != 2:
            raise ValueError("proposal source drift")
        surge = surge.replace(at, at + f"\n                    audit145::sink.count({i});")
    write("surge145.cpp", head + surge)

    body = (src / "theater_ismcts.cpp").read_text(encoding="utf-8")
    body = edit(body, "const JointSearchConfig &config, size_t canonical_count, JointDecisionTrace &trace,",
                "const JointSearchConfig &generation, size_t canonical_count, JointDecisionTrace &trace,")
    body = edit(body, "    if (trace.nodes_evaluated >= std::min(2048, config.max_node_budget)) {",
                """    auto config = generation;
    auto& tx = audit145::sink;
    config.max_node_budget = tx.evaluate(generation.max_node_budget);
    if (trace.nodes_evaluated >= std::min(2048, config.max_node_budget)) {""")
    at = "        search::schedule_portfolio(limits,"
    body = edit(body, at, """        limits.max_node_budget = tx.route(config.max_node_budget);
""" + at)
    at = "    ew4::search::run(model, limits, canonical_count, trace);"
    body = edit(body, at, """    limits.max_node_budget = config.max_node_budget;
    if (tx.armed) {
        if (++tx.runs != 1 || tx.calls != 1 || !CandidateDecision::active(country))
            throw std::logic_error("unexpected active search");
        tx.prefix = static_cast<int>(canonical_count);
        tx.stage = limits.staged;
        tx.screen = limits.screen_mode;
        tx.probe = limits.probe_index;
        audit145::Observed observed;
        static_cast<JointDecisionTrace&>(observed) = std::move(trace);
        ew4::search::run(model, limits, canonical_count, observed);
        trace = std::move(static_cast<JointDecisionTrace&>(observed));
        return;
    }
""" + at)
    write("search145.cpp", head + body)

    probe = (template / "transfer75.cpp").read_text(encoding="utf-8")
    at = "int main(int argc,char**argv) try {"
    probe = edit(probe, at, '#include "dump145.hpp"\n\n' + at)
    probe = edit(probe, "if(argc!=2", "if(argc!=5")
    at = "    const fs::path assets=argv[1];"
    probe = edit(probe, at, """    const int budget=std::stoi(argv[2]), variant=std::stoi(argv[3]);
    std::ofstream detail(argv[4]);
    if(!detail)return 3;
""" + at)
    probe = edit(probe, r"\tsettled\tns\n", r"\tsettled\tns\texport_ns\n")
    at = "        const auto start=Clock::now();"
    probe = edit(probe, at, "        audit145::sink.start(budget,variant);\n" + at)
    probe = edit(probe, "        if(t.nodes_evaluated>96)", """        audit145::sink.armed=false;
        audit145::dump(detail,key,t,g.position,seat);
        const auto exported=Clock::now();
        if(t.nodes_evaluated>budget)""")
    at = "std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<std::endl;"
    probe = edit(probe, at, r"""std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count()<<'\t'
                 <<std::chrono::duration_cast<std::chrono::nanoseconds>(exported-stop).count()<<std::endl;""")
    if not all((here / n).is_file() for n in ["hook145.hpp", "dump145.hpp"]):
        raise ValueError("missing audit headers")
    write("probe145.cpp", probe)


if __name__ == "__main__":
    install(*map(Path, sys.argv[1:]))
