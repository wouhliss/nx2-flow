// The small files a game opens as it starts, kept together in one file of its folder (<folder>/boot-cache.bin; game.c).
//
// An unpacked game's romfs/ may hold tens of thousands of loose files, and the card takes some 13 ms to find and open each one:
// a game that opened 1000 of them before its first picture waited 12.8 s for that, and 1.2 s for their bytes (a console's log,
// 2026-12-31). So what a first start opened is copied, once the game has settled, one file after another into one file that is
// opened once; the next starts read those bytes there. Everything here is without the C library's state: the look-up runs on the
// game's threads.
//
// The file: BootHead, `count` BootEntry in the order of `at`, then the files' bytes. `at` is where the file's path begins in the
// list of paths made at each start (Rom.loose), which is the same list as long as the key is.
#pragma once
#include <stdint.h>
#include <string.h>

#define BOOT_FILES 4096                 // files kept, at most
#define BOOT_FILE_MAX (16ull << 20)     // a larger one stays where it is: opening it is little beside reading it
#define BOOT_BYTES (256ull << 20)       // all of them together, at most
typedef struct {
    char magic[8];
    uint64_t key, total;  // (total: the whole file's size)
    uint32_t count, zero;
} BootHead;
typedef struct {
    uint64_t at, size, pos, modified;  // (pos: where its bytes are here; modified: the card's time of the file, 0 not known)
} BootEntry;
#define BOOT_MAGIC "NX2BOOT1"

// a key of the files' paths and sizes: 8 bytes at a time, as the paths come to several MB
static inline uint64_t boot_mix(uint64_t h, uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
}
static inline uint64_t boot_mix_bytes(uint64_t h, const void *data, uint64_t size) {
    const unsigned char *b = data;
    uint64_t v;
    for (; size >= 8; size -= 8, b += 8) memcpy(&v, b, 8), h = boot_mix(h, v);
    v = 0;
    memcpy(&v, b, size);
    return boot_mix(boot_mix(h, v), size);
}
static inline int boot_head_ok(const BootHead *h, uint64_t key, uint64_t file_size) {
    return !memcmp(h->magic, BOOT_MAGIC, 8) && h->key == key && h->total == file_size && h->count && h->count <= BOOT_FILES &&
           file_size >= sizeof *h + (uint64_t)h->count * sizeof(BootEntry);
}
// (every entry inside the file and in order: the look-up below relies on both)
static inline int boot_entries_ok(const BootEntry *e, uint32_t count, uint64_t total) {
    const uint64_t first = sizeof(BootHead) + (uint64_t)count * sizeof *e;
    for (uint32_t k = 0; k < count; k++)
        if (e[k].pos < first || e[k].pos > total || e[k].size > total - e[k].pos || (k && e[k].at <= e[k - 1].at)) return 0;
    return 1;
}
// the entry of the file whose path is at `at`, when the bytes asked for are all in it
static inline const BootEntry *boot_find(const BootEntry *e, uint32_t count, uint64_t at, uint64_t offset, uint64_t size) {
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (e[mid].at < at) lo = mid + 1;
        else hi = mid;
    }
    if (lo == count || e[lo].at != at || offset > e[lo].size || size > e[lo].size - offset) return NULL;
    return &e[lo];
}
// one more file opened: kept in the order of `at`, once each. 0: not kept (there already, too large, or no room)
static inline int boot_note(BootEntry *e, uint32_t *count, uint64_t *bytes, uint64_t at, uint64_t size) {
    if (*count >= BOOT_FILES || size > BOOT_FILE_MAX || *bytes + size > BOOT_BYTES) return 0;
    uint32_t lo = 0, hi = *count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (e[mid].at < at) lo = mid + 1;
        else hi = mid;
    }
    if (lo < *count && e[lo].at == at) return 0;
    for (uint32_t k = *count; k > lo; k--) e[k] = e[k - 1];  // (no memmove: this runs on the game's threads)
    e[lo].at = at, e[lo].size = size, e[lo].pos = 0, e[lo].modified = 0;
    ++*count, *bytes += size;
    return 1;
}
