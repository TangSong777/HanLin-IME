#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <tuple>
#include <vector>

namespace weasel {

inline std::optional<RECT> PlaceModeTip(const RECT& caret,
                                        const SIZE& size,
                                        const RECT& work_area,
                                        std::vector<RECT> obstacles,
                                        LONG gap,
                                        bool centered = false) {
  const LONG last_x = work_area.right - size.cx;
  const LONG last_y = work_area.bottom - size.cy;
  if (caret.bottom <= caret.top || size.cx <= 0 || size.cy <= 0 ||
      last_x < work_area.left || last_y < work_area.top)
    return std::nullopt;

  const LONG left = centered ? caret.left - size.cx / 2 : caret.left - gap - size.cx;
  const LONG below = centered ? caret.bottom - size.cy / 2 : caret.bottom + gap;
  const auto clamp_x = [&](LONG x) { return std::clamp(x, work_area.left, last_x); };
  const auto clamp_y = [&](LONG y) { return std::clamp(y, work_area.top, last_y); };

  // The mode icon follows the insertion caret itself. In the normal caret mode
  // keep its anchor below and to the left, and only move it when the work area
  // boundary leaves no complete rectangle there. Candidate windows must not
  // change this relationship or make the icon jump to another side.
  if (!centered) {
    LONG x = left;
    LONG y = below;
    if (x < work_area.left) x = caret.right + gap;
    if (x > last_x) x = last_x;
    if (y > last_y) y = caret.top - gap - size.cy;
    if (y < work_area.top) y = work_area.top;
    if (x >= work_area.left && y >= work_area.top && x <= last_x && y <= last_y)
      return RECT{x, y, x + size.cx, y + size.cy};
    return std::nullopt;
  }

  std::vector<LONG> xs{clamp_x(left), work_area.left, last_x};
  std::vector<LONG> ys{clamp_y(below), work_area.top, last_y};
  for (auto& obstacle : obstacles) {
    InflateRect(&obstacle, gap, gap);
    xs.push_back(clamp_x(obstacle.left - size.cx));
    xs.push_back(clamp_x(obstacle.right));
    ys.push_back(clamp_y(obstacle.top - size.cy));
    ys.push_back(clamp_y(obstacle.bottom));
  }

  std::optional<RECT> best;
  std::tuple<bool, bool, LONG, LONG> best_score;
  for (const LONG x : xs) {
    for (const LONG y : ys) {
      const RECT tip{x, y, x + size.cx, y + size.cy};
      if (std::any_of(obstacles.begin(), obstacles.end(), [&](const RECT& obstacle) {
            RECT overlap;
            return IntersectRect(&overlap, &tip, &obstacle) != FALSE;
          }))
        continue;
      const LONG vertical = std::abs(y - below);
      const auto score = std::make_tuple(!centered && y < below, !centered && x > left,
                                         std::abs(x - left) + vertical, vertical);
      if (!best || score < best_score) {
        best = tip;
        best_score = score;
      }
    }
  }
  return best;
}

}  // namespace weasel
