if(tick==1096 || tick==1098 || tick==1115 || tick==1117 || tick==1172){
            require(seat==20 && g.battle.round==116 && !g.ai.submitted && !g.ai.followup,"unexpected decision");
            auto& country=b.countries.at(20);
            auto vis=compute_theater_visibility(b,defs,20);
            for(int site:{14029,14456}){
                const auto& cell=b.tiles.at(site);
                require(cell.country==20 && cell.construction,"missing Japanese site");
                const int sector=site_sector(b,site);
                const auto cash=sector_funds(b,20,sector);
                const auto order=country.theater_directives.find(sector);
                int adjacent=0;
                for(int j:b.grid.neighbors(site)) {
                    if(j>=0 && is_tile_directly_visible(b,vis,j) && b.tiles[j].unit && tile_hostile_to(b,20,b.tiles[j]))++adjacent;
                }
                std::ostringstream options;
                int count=0,offers=0,clocked=0;
                for(const auto& [id,card]:defs.cards){
                    if(card.kind!=CardKind::recruit || !can_place_card(b,defs,20,id,site))continue;
                    ++count;
                    if(country.card_cooldowns.at(id)>0)++clocked;
                    if(!can_play_card(b,defs,20,id,site))continue;
                    ++offers;options<<id<<',';
                }
                std::clog<<"quote\t"<<tick<<'\t'<<site<<'\t'<<sector<<'\t'<<commands_site(b,20,site)
                  <<'\t'<<(order==country.theater_directives.end()?-1:order->second.target)
                  <<'\t'<<cell.construction->level<<'\t'<<cell.construction->durability<<'\t'<<cell.fire
                  <<'\t'<<(cell.unit?cell.unit->identity:0)<<'\t'<<city_entry_threatened(b,defs,site,vis)
                  <<'\t'<<adjacent<<'\t'<<country.resources.money<<'\t'<<cash.money<<'\t'<<cash.industry
                  <<'\t'<<country.resources.food<<'\t'<<country.card_cooldowns.at(0)
                  <<'\t'<<can_place_card(b,defs,20,0,site)<<'\t'<<can_play_card(b,defs,20,0,site)
                  <<'\t'<<count<<'\t'<<clocked<<'\t'<<offers<<'\t'<<(offers?options.str():"-")<<'\n';
            }
        }
