// SPDX-License-Identifier: GPL-2.0-or-later
// One block of at most 64 KiB made a raw LZ4 block (the format's own rules: github.com/lz4/lz4, doc/lz4_Block_format.md), for the
// NUP files the menu writes (docs/nup-lz4b.md). Matches are looked for along a chain of the places with the same four bytes, as LZ4's
// HC does: slower to write than its plain way and smaller, and as fast to read.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace Lz4Pack {

constexpr std::size_t kBlock = 0x10000;

struct Room { // (a thread's own)
    std::int32_t head[1 << 14];
    std::int32_t before[kBlock];
};

/// The block's size in `out`, or 0 when it doesn't fit in `most` bytes (it is then kept as it is).
inline std::size_t Pack(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t most, Room& room) {
    constexpr int kTries = 24;
    if (n > kBlock) {
        return 0;
    }
    const auto r32 = [&](std::size_t at) {
        std::uint32_t v;
        std::memcpy(&v, in + at, 4);
        return v;
    };
    const auto hash = [](std::uint32_t v) { return v * 2654435761u >> 18; };
    std::size_t o = 0;
    const auto length = [&](std::size_t left) { // (what a nibble of 15 leaves)
        for (; left >= 255; left -= 255) {
            out[o++] = 255;
        }
        out[o++] = static_cast<std::uint8_t>(left);
    };
    const auto put = [&](std::size_t from, std::size_t literals, std::size_t match, std::size_t offset) { // (match 0: the last)
        if (o + 1 + literals + literals / 255 + 1 + 2 + match / 255 + 1 > most) {
            return false;
        }
        const std::size_t more = match ? match - 4 : 0;
        out[o++] = static_cast<std::uint8_t>(std::min<std::size_t>(literals, 15) << 4 | std::min<std::size_t>(more, 15));
        if (literals >= 15) {
            length(literals - 15);
        }
        std::memcpy(out + o, in + from, literals);
        o += literals;
        if (match) {
            out[o++] = static_cast<std::uint8_t>(offset);
            out[o++] = static_cast<std::uint8_t>(offset >> 8);
            if (more >= 15) {
                length(more - 15);
            }
        }
        return true;
    };
    std::size_t anchor = 0;
    if (n > 12) {
        std::fill(std::begin(room.head), std::end(room.head), -1);
        // (the last match starts 12 bytes before the end at the latest, and the last 5 are never of a match)
        const std::size_t last = n - 12, end = n - 5;
        const auto note = [&](std::size_t at) {
            std::int32_t& head = room.head[hash(r32(at))];
            room.before[at] = head;
            head = static_cast<std::int32_t>(at);
        };
        std::size_t misses = 0;
        for (std::size_t at = 0; at <= last;) {
            std::size_t best = 0, from = 0;
            const std::uint32_t four = r32(at);
            std::int32_t c = room.head[hash(four)];
            for (int k = 0; k < kTries && c >= 0; ++k, c = room.before[c]) {
                const std::size_t cand = static_cast<std::size_t>(c);
                if (r32(cand) != four || (best && in[cand + best] != in[at + best])) {
                    continue;
                }
                std::size_t len = 4;
                while (at + len < end && in[cand + len] == in[at + len]) {
                    ++len;
                }
                if (len > best) {
                    best = len, from = cand;
                    if (at + len >= end) {
                        break;
                    }
                }
            }
            note(at);
            if (!best) {
                at += 1 + (misses++ >> 6); // (data that doesn't shrink is gone through faster and faster)
                continue;
            }
            misses = 0;
            if (!put(anchor, at - anchor, best, at - from)) {
                return 0;
            }
            const std::size_t next = at + best;
            for (std::size_t k = at + 1; k < next && k <= last; ++k) {
                note(k);
            }
            anchor = at = next;
        }
    }
    return put(anchor, n - anchor, 0, 0) ? o : 0;
}

} // namespace Lz4Pack
