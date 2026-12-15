    // Reference the same public root that is already used by the non-panel evaluator.
    if (!CandidateDecision::active(country) || limits.max_node_budget != 96)
        throw std::logic_error("wrong route");
    using namespace projection149;
    out("T",country,round,trace.info_set_hash,trace.candidates.size(),canonical_count);
    const auto observed=model.observed();
    const auto nominal=model.draw(observed,0);
    int n=-1;
    if (!(std::cin>>n)||n<1||2*n>96)throw std::runtime_error("count");
    for(int k=0;k<n;++k){
        int slot=-1;
        if (!(std::cin>>slot)||slot<0)throw std::runtime_error("slot");
        auto plan=trace.candidates.at(slot);
        if(plan.id!=slot||!model.legal(plan))throw std::runtime_error("feasibility");
        auto unsampled=plan;
        const auto view=model.screen(unsampled);
        TheaterModel::Notes notes;
        const auto first=model.play(nominal,plan,notes).second;
        out("C",slot,first,plan.switch_penalty,unsampled.switch_penalty,view.post_action_eval);
    }
    throw projection149::Stop{};
