// For the experimental replay host only. Never change the board in a callback.
struct Trial242 final : DecisionObserver {
    int country=-1, cap=96, route=0, bits=3, expected=-1, paid=-1;
    bool fired=false;
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_candidate(int, int, bool, bool) override {}
    void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
    static std::uint64_t actor(const CombatSnapshot& p, int tile) {
        if (tile<0 || tile>=p.grid.tile_count()) return 0;
        const auto& u=p.tiles[tile].unit;
        return u?u->identity:0;
    }
    void before_action(const CombatSnapshot& b,int seat,std::string_view kind,int from,int to) override {
        std::cerr<<"A\t"<<measured_step<<'\t'<<seat<<'\t'<<kind<<'\t'<<from<<'\t'<<to<<'\t'
                 <<actor(b,from)<<'\t'<<actor(b,to)<<'\n';
    }
    void opportunity(const CombatSnapshot& b, const CombatDefinitions&, int seat, const PlanObservation& o,
                     const std::optional<AiPlan>& plan) override {
        const auto order=o.order.value_or(FrontOrder{});
        std::cerr<<"L\t"<<measured_step<<'\t'<<seat<<'\t'<<o.source<<'\t'<<o.planner_owner<<'\t'
                 <<o.sector_directive<<'\t'<<order.sector<<'\t'<<order.target<<'\t'<<int(order.mission)<<'\t'
                 <<o.anchor<<'\t'<<actor(b,o.anchor)<<'\t'<<(plan?plan->source:-1)<<'\t'
                 <<(plan?plan->destination:-1)<<'\t'<<(plan?plan->intermediate:-1)<<'\n';
    }
    static void snapshot(char when, const CombatSnapshot& b,int turn,int seat) {
        const auto& n=b.countries.at(seat);
        std::cerr<<"M\t"<<when<<'\t'<<measured_step<<'\t'<<turn<<'\t'<<seat<<'\t'
                 <<n.front.sector<<'\t'<<n.front.target<<'\t'<<int(n.front.mission)<<'\t'
                 <<n.front.reserve_unit<<'\t'<<n.resources.money<<'\t'<<n.resources.industry<<'\t'
                 <<n.resources.food<<'\t'<<n.theater_directives.size()<<'\n';
        for (const auto& [sector,d]:n.theater_directives) {
            std::cerr<<"J\t"<<sector<<'\t'<<d.target<<'\t'<<int(d.mission)<<'\t'<<d.committed_round<<'\t'
                     <<d.reviewed_round<<'\t'<<d.priority<<'\t'<<d.budget_floor.money<<'\t'
                     <<d.budget_floor.industry<<'\t'<<d.budget_floor.food;
            for(auto id:d.assigned_reserves) {
                auto dep=d.reserve_departures.find(id);
                std::cerr<<'\t'<<id<<','<<(dep==d.reserve_departures.end()?-1:dep->second);
            }
            std::cerr<<'\n';
        }
        for(int tile:formation_tiles(b,seat)) {
            const auto& u=*b.tiles[tile].unit;
            std::cerr<<"Y\t"<<u.identity<<'\t'<<tile<<'\t'<<u.command_sector<<'\t'<<u.movement<<'\t'
                     <<u.strength<<'\t'<<u.definition_index<<'\n';
        }
    }
    void national_review(const JointDecisionTrace& d,const CombatSnapshot& b) override {
        const auto choice=d.chosen();
        if (audit145::sink.armed) {
            if (d.country!=country || fired || paid!=d.nodes_evaluated || expected!=d.chosen_candidate_id ||
                audit145::sink.calls!=1 || audit145::sink.runs!=1)
                throw std::logic_error("unexpected intervention");
            fired=true;
        } else if(d.nodes_evaluated>96) throw std::logic_error("cap");
        std::cerr<<"Q\t"<<measured_step<<'\t'<<d.country<<'\t'<<d.info_set_hash<<'\t'
                 <<d.chosen_candidate_id<<'\t'<<d.nodes_evaluated<<'\t'<<(choice?choice->label:"-")<<'\t'
                 <<(choice?choice->total_score:0)<<'\t'<<audit145::sink.armed<<'\n';
        if (choice && choice->surge) {
            const auto& u=*choice->surge;
            std::cerr<<"U\t"<<measured_step<<'\t'<<u.country<<'\t'<<u.target<<'\t'<<u.approach<<'\t'
                     <<u.defender<<'\t'<<u.vanguard<<'\t'<<u.reserve<<'\t'<<u.prep<<'\n';
        }
        snapshot('n',b,d.round,d.country);
    }
};
Trial242 pulse;
