#pragma once

#include <algorithm>
#include <cstdint>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

// Geometry and backoff helpers shared by the screencap policy and its offline
// tests. Plain integers keep this header independent of OpenCV so the
// pure-function test target does not need to link the control unit.

inline bool orientation_flipped(int lhs_width, int lhs_height, int rhs_width, int rhs_height)
{
    return (lhs_width < lhs_height && rhs_width > rhs_height) || (lhs_width > lhs_height && rhs_width < rhs_height);
}

inline bool aspect_ratio_mismatched(int lhs_width, int lhs_height, int rhs_width, int rhs_height)
{
    if (lhs_width <= 0 || lhs_height <= 0 || rhs_width <= 0 || rhs_height <= 0) {
        return true;
    }

    const int64_t cross_a = static_cast<int64_t>(lhs_width) * static_cast<int64_t>(rhs_height);
    const int64_t cross_b = static_cast<int64_t>(lhs_height) * static_cast<int64_t>(rhs_width);
    const int64_t diff = cross_a > cross_b ? cross_a - cross_b : cross_b - cross_a;
    const int64_t scale = std::max(cross_a, cross_b);
    // 5% tolerance: absorbs integer rounding in smart-resolution scaling (<1%)
    // while catching foldable unfold/fold aspect shifts (>30%) and square unfold.
    return diff * 20 > scale;
}

// Frames to wait after the n-th consecutive failed refresh before trying again:
// gap(n) = min(2^(n-1) - 1, 31). The first retry is immediate (n == 1 -> 0) so
// a transient failure during an orientation animation self-heals on the next
// frame, while a persistent failure backs off to at most one attempt per 32
// frames instead of stalling every frame on a slow dumpLayout.
inline int size_refresh_gap_frames(int failures)
{
    if (failures <= 1) {
        return 0;
    }
    const int shift = std::min(failures - 1, 5);
    return (1 << shift) - 1;
}

MAA_CTRL_UNIT_NS_END
