#pragma once
#include <span>
#include <vector>

namespace ew4::presentation {
struct Point { float x, y; };
struct PathTile { Point center; bool open_water; int pass_side; bool port_berth = false; };
struct MotionSample { Point at; float roll; };
enum class ShotKind : int { artillery = 0, broadside = 1, fort = 2 };
struct ShotMotion {
    std::vector<MotionSample> samples;
    int flight_ms;
    float recoil = 1.0f;
};
inline constexpr int path_substeps = 8;

Point map_center(int tile, int columns);
// Hull is the committed army type (14..17 for warships), or -1 on land.
std::vector<MotionSample> movement_track(std::span<const PathTile> path, int hull);
ShotMotion shot_track(Point from, Point to, bool hit, ShotKind kind);
ShotMotion shot_track(Point from, Point to, bool hit, bool broadside);
} // namespace ew4::presentation
