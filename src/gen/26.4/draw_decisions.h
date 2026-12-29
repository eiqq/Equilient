// dev/tools/oracle.sh DrawDecisions --generate
#pragma once

namespace mc::draw_data {
constexpr int faces[6][4] = {{1,3,7,5},{0,4,6,2},{0,2,3,1},{4,5,7,6},{2,6,7,3},{0,1,5,4},};
constexpr unsigned tint[3] = {0xff7777ffu,0xff77ff77u,0xffff7777u,};
constexpr unsigned edgeColor[12] = {0xff6a6ae5u,0xff6ae56au,0xffe56a6au,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,0xffe5e5e5u,};
struct Number { const char* text; int color; };
constexpr Number numbers[] = {{"-37",-1},{"-37",1193046},{"fixed",-1},{"",-1},};
}  // namespace mc::draw_data
