// Diagnostic replay on independent local buffers after the winner was chosen.
    // Observe prefixes using the actual game rollout and live conversion.
    const auto cell53=[&](int k){return k<0?-1:ctx.initial_state.tiles[k].world_tile;};
    const auto side53=[&](int k){return k<0?-1:int(ctx.initial_state.tiles[k].occupant_side);};
    OepGenome prefix53=best;
    prefix53.action_idx.fill(0);
    int skipped53=0,lead53=0;
    for(int j53=0;j53<n_units;++j53) {
        const auto slot53=best.order[j53];
        if(ctx.actions[slot53][0].kind!=OepActionKind::wait)throw std::logic_error("nonzero wait");
        const auto& a53=ctx.actions[slot53][best.action_idx[slot53]];
        if(a53.kind==OepActionKind::wait)continue;
        const int src53=ctx.friendly_world_tiles[slot53];
        const int land53=cell53(a53.landing_idx);
        const auto& available53=ctx.legal_vacant_world_landings[slot53];
        const auto plan53=action_to_live_plan(ctx,position,definitions,country,vis,slot53,a53);
        prefix53.action_idx[slot53]=best.action_idx[slot53];
        LocalClusterState after53{};
        const auto metrics53=simulate_ply1_genome(ctx,prefix53,after53);
        const auto& now53=after53.friendlies[slot53];
        const int first53=plan53&&!lead53;
        if(first53)lead53=1;
        const auto uid53=position.tiles[src53].unit?position.tiles[src53].unit->identity:0;
        const bool seen53=land53>=0 && is_tile_directly_visible(position,vis,land53);
        const auto occ53=seen53 && position.tiles[land53].unit?position.tiles[land53].unit->identity:0;
        std::clog<<case52<<'\t'<<country<<'\t'<<seed<<'\t'<<best.signature<<'\t'<<best.rank_key<<'\t'
            <<best.ply1_score<<'\t'<<j53<<'\t'<<uid53<<'\t'<<src53<<'\t'<<int(a53.kind)<<'\t'<<land53<<'\t'
            <<cell53(a53.target_idx)<<'\t'<<cell53(a53.via_tile_idx)<<'\t'<<a53.requires_vacant_landing<<'\t'
            <<a53.surge_entry<<'\t'<<commands_unit(position,country,src53)<<'\t'<<seen53<<'\t'
            <<occ53<<'\t'<<side53(a53.landing_idx)<<'\t'<<side53(a53.via_tile_idx)<<'\t'
            <<(std::find(available53.begin(),available53.end(),land53)!=available53.end())<<'\t'
            <<bool(plan53)<<'\t'<<first53<<'\t'<<(metrics53.illegal_wait_degrades-skipped53)<<'\t'
            <<cell53(now53.tile_idx)<<'\t'<<now53.alive<<'\t'<<metrics53.score<<'\t'
            <<(order?order->target:-1)<<'\t'<<int(ctx.initial_state.friendly_count)<<'\n';
        skipped53=metrics53.illegal_wait_degrades;
    }
