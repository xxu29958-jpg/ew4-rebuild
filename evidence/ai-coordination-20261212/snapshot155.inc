// Recover only the missing switch cost on completed draws. No new search or command.
    if (!CandidateDecision::active(country) || limits.max_node_budget != 96)
        throw std::logic_error("wrong route");
    using namespace projection149;
    out("T",country,round,trace.info_set_hash,trace.candidates.size(),canonical_count);
    const auto seen = model.observed();
    int count = 0;
    if (!(std::cin >> count) || count <= 0 || count>96) throw std::runtime_error("missing count");
    for(int j=0;j<count;++j) {
        int index=-1, sample=-1;
        if(!(std::cin >> index >> sample)||index<0||sample<0) throw std::runtime_error("missing draw");
        auto c = trace.candidates.at(index);
        if (c.id!=index || !model.legal(c)) throw std::runtime_error("wrong candidate");
        auto det = model.draw(seen,sample);
        TheaterModel::Notes notes;
        auto [post,score] = model.play(det,c,notes);
        out("C",index,sample,score,c.switch_penalty);
    }
    throw projection149::Stop{};
