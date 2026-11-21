#pragma once
#include <span>
#include <vector>

namespace ew4::presentation {
struct Point { float x, y; };
struct PathTile { Point center; bool open_water; int pass_side; };
struct MotionSample { Point at; float roll; };
struct ShotMotion { std::vector<MotionSample> samples; int flight_ms; };
inline constexpr int path_substeps = 8;

Point map_center(int tile, int columns);
std::vector<MotionSample> movement_track(std::span<const PathTile> path, float bend);
ShotMotion shot_track(Point from, Point to, bool hit, bool broadside);
} // namespace ew4::presentation
