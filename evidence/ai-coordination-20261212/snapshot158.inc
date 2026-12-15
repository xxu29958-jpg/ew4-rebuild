// Necessary inputs for the two branches that can vary a sampled state.
// No drawing, state advancement, or candidate simulation.
    using namespace projection149;
    if(!CandidateDecision::active(country) || !limits.staged || limits.max_node_budget!=96)
        throw std::logic_error("unexpected search mode");
    const auto seen=model.observed();
    int lost=0, sites=0, anchors=0, external=0;
    for(const auto& contact:belief.vanished_contacts)lost+=!contact.distribution.empty();
    for(const auto& pair:belief.hostile_strategies){
        for(const auto& [index,front]:pair.second.fronts) {
            const auto* block=seen.find(index);
            if (!block || block->player_owned) continue;
            sites+=static_cast<int>(front.unseen_sites.size());
            anchors+=front.unseen_anchor>=0;
            external+=!front.unseen_sites.empty()||front.unseen_anchor>=0;
        }
    }
    out("T",country,round,trace.info_set_hash,trace.candidates.size(),canonical_count,
        lost,sites,anchors,external,belief.hostile_strategies.size());
    throw projection149::Stop{};
