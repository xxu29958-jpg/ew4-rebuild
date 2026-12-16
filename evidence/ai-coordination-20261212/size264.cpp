#include "rules/ai_oep_internal.hpp"
#include <iostream>
int main(){
 using namespace ew4::rules::oep_detail;
 std::cout << sizeof(SimTile)<<' '<<sizeof(SimUnit)<<' '<<sizeof(LocalClusterState)<<' '<<sizeof(ClusterContext)<<'\n';
}
