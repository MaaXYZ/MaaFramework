#pragma once

#include <cstddef>
#include <cstdint>

#include "Common/Conf.h"
#include "MaaBackendApi/MaaBackendApi.h"

MAA_RES_NS_BEGIN

// A backend is out-of-tree native code, so everything it writes into a MaaBackendOutputBuffer (rank, each dimension,
// element_count) is untrusted input: it is used to size a fixed int64 array, to index float data and to bound CTC
// decode loops. These helpers check a reported tensor before any host-side copy or decode trusts it.
//
// The rule is deliberately stricter than "does not crash": a shape that does not describe the buffer it comes with is
// a broken result, not something to guess around, because decoding it produces plausible-looking garbage text.

// Product of `rank` positive dimensions, capped by the ABI's fixed shape array. Rejects a rank that would read past
// MaaBackendOutputBuffer::shape, non-positive dimensions and an overflowing product.
inline bool backend_dims_product(const int64_t* shape, size_t rank, size_t& out_count)
{
    if (shape == nullptr || rank > MAA_BACKEND_MAX_OUTPUT_RANK) {
        return false;
    }

    size_t total = 1;
    for (size_t i = 0; i < rank; ++i) {
        // A positive int64 always fits in size_t, so the only per-dimension rejects are the sign and, below, the
        // product. (Comparing against static_cast<int64_t>(SIZE_MAX) would not work: SIZE_MAX wraps to -1 there and
        // would reject every shape, which is exactly how a valid { 1, 3, 32, 32 } classifier input failed CI.)
        if (shape[i] <= 0) {
            return false;
        }
        const size_t dim = static_cast<size_t>(shape[i]);
        if (total > SIZE_MAX / dim) {
            return false;
        }
        total *= dim;
    }

    out_count = total;
    return true;
}

inline bool backend_rank_valid(size_t rank)
{
    return rank <= MAA_BACKEND_MAX_OUTPUT_RANK;
}

// 64 Mi floats (256 MB) is far above every model MaaFW ships today - the largest is a { 1, 48, 18001 } OCR rec
// tensor - while still refusing a shape that no real allocation could back. Without it a backend could report
// { 1, 2147483647 } and make the host copy or reserve gigabytes.
inline constexpr size_t kBackendMaxOutputElements = 64ull * 1024ull * 1024ull;

// Checks that an output buffer a backend just filled describes itself: a rank inside the ABI array, positive
// dimensions, a size the host is willing to copy and a data block that really holds product(shape) floats. The
// reported element_count may be larger than the shape (a backend may keep a bigger allocation alive), never smaller.
inline bool backend_output_consistent(const MaaBackendOutputBuffer& buf, size_t& out_count)
{
    if (!backend_dims_product(buf.shape, buf.rank, out_count)) {
        return false;
    }
    if (out_count > kBackendMaxOutputElements) {
        return false;
    }
    if (out_count == 0) {
        return buf.data == nullptr || buf.element_count == 0;
    }
    return buf.data != nullptr && buf.element_count >= out_count;
}

MAA_RES_NS_END
