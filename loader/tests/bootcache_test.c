// The file that keeps what a game opens as it starts (loader/runtime/bootcache.h).
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/bootcache.h"
#include "../runtime/loose_names.h"

static BootEntry e[BOOT_FILES];
int main(void) {
    uint32_t n = 0;
    uint64_t bytes = 0;
    // noted in any order, once each, kept in order
    const uint64_t at[] = {500, 20, 900, 20, 0, 501, 500};
    int kept = 0;
    for (unsigned k = 0; k < 7; k++) kept += boot_note(e, &n, &bytes, at[k], at[k] + 1);
    assert(kept == 5 && n == 5 && bytes == 501 + 21 + 901 + 1 + 502);
    for (uint32_t k = 1; k < n; k++) assert(e[k].at > e[k - 1].at);
    assert(!boot_note(e, &n, &bytes, 7, BOOT_FILE_MAX + 1) && n == 5);
    uint64_t full = BOOT_BYTES;
    assert(!boot_note(e, &n, &full, 7, 1));
    // laid out as the writer does, and checked as the reader does
    uint64_t pos = sizeof(BootHead) + n * sizeof *e;
    for (uint32_t k = 0; k < n; k++) e[k].pos = pos, pos += e[k].size;
    BootHead h = {.key = 42, .total = pos, .count = n};
    memcpy(h.magic, BOOT_MAGIC, 8);
    assert(boot_head_ok(&h, 42, pos) && !boot_head_ok(&h, 43, pos) && !boot_head_ok(&h, 42, pos - 1));  // (other files; cut short)
    assert(boot_entries_ok(e, n, pos));
    // looked up: whole, a part, and what isn't all there
    assert(boot_find(e, n, 500, 0, 501) == &e[2] && boot_find(e, n, 500, 500, 1) == &e[2]);
    assert(!boot_find(e, n, 500, 500, 2) && !boot_find(e, n, 500, UINT64_MAX, 2) && !boot_find(e, n, 499, 0, 1) && !boot_find(e, n, 1000, 0, 1));
    assert(boot_find(e, n, 0, 0, 1) == &e[0] && boot_find(e, n, 900, 0, 901) == &e[4] && !boot_find(e, 0, 0, 0, 1));
    // damaged tables
    BootEntry bad = e[1];
    e[1].size = UINT64_MAX;
    assert(!boot_entries_ok(e, n, pos));
    e[1] = bad, e[1].pos = 3;
    assert(!boot_entries_ok(e, n, pos));
    e[1] = bad, e[1].at = e[2].at;
    assert(!boot_entries_ok(e, n, pos));
    e[1] = bad;
    h.count = BOOT_FILES + 1;
    assert(!boot_head_ok(&h, 42, pos));
    // no more than there is room for
    n = 0, bytes = 0;
    for (uint64_t k = 0; k < BOOT_FILES + 10; k++) boot_note(e, &n, &bytes, (k * 7919) % 100003, 8);
    assert(n == BOOT_FILES);
    for (uint32_t k = 1; k < n; k++) assert(e[k].at > e[k - 1].at);
    // the key: any byte, and the length
    char a[32] = "/games/x/romfs/a.bin", b[32] = "/games/x/romfs/a.bin";
    assert(boot_mix_bytes(1, a, 20) == boot_mix_bytes(1, b, 20) && boot_mix_bytes(1, a, 20) != boot_mix_bytes(1, b, 21));
    for (int k = 0; k < 20; k++) b[k] ^= 1, assert(boot_mix_bytes(1, a, 20) != boot_mix_bytes(1, b, 20)), b[k] ^= 1;
    // the files that are no game's, and names near them that may be
    assert(loose_name_foreign(".listing") && loose_name_foreign(".DS_Store") && loose_name_foreign("._main.bin") && loose_name_foreign("Thumbs.db"));
    assert(!loose_name_foreign("listing") && !loose_name_foreign(".listing.bin") && !loose_name_foreign(".anna") && !loose_name_foreign("_x") && !loose_name_foreign("."));
    puts("bootcache: ok");
    return 0;
}
