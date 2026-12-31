// The loose files kept open for several threads (loader/runtime/openfiles.h): each thread reads the file it asked for, none is
// closed while it is read, no file is open twice, and two opens go on at the same time.
//   gcc -g -O1 -fsanitize=thread -pthread
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>

#include <stdint.h>
#define OF_FILE struct { unsigned long is; int open; }
static int opening, together, opens;
static void nap(long ns) { nanosleep(&(struct timespec){0, ns}, NULL); }
#define OF_SLEEP(ns) nap(ns)
#define OF_OPEN(rom, at, f) test_open(rom, at, &(f)->is, &(f)->open)
#define OF_CLOSE(f) (assert((f)->open), (f)->open = 0)
static uint32_t test_open(uint32_t rom, uint64_t at, unsigned long *is, int *open) {
    assert(!*open);
    if (__atomic_add_fetch(&opening, 1, __ATOMIC_RELAXED) > 1) __atomic_store_n(&together, 1, __ATOMIC_RELAXED);
    nap(200000);
    __atomic_fetch_sub(&opening, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opens, 1, __ATOMIC_RELAXED);
    if (at % 50 == 49) return 0x202;  // (one that isn't there)
    *is = (unsigned long)(at * 10 + rom), *open = 1;
    return 0;
}
#include "../runtime/openfiles.h"

static OpenFiles table;
static void *reads(void *arg) {
    unsigned long seed = (unsigned long)(size_t)arg;
    for (int k = 0; k < 400; k++) {
        seed = seed * 1103515245 + 12345;
        const uint32_t rom = seed >> 16 & 1;
        const uint64_t at = (seed >> 20) % 60;
        int slot, opened;
        const uint32_t rc = of_acquire(&table, rom, at, &slot, &opened);
        assert((at % 50 == 49) == (rc == 0x202));
        if (rc) continue;
        for (int n = 0; n < 3; n++) {
            assert(table.slot[slot].file.open && table.slot[slot].file.is == at * 10 + rom);
            if (k % 7 == 0) nap(1000);
        }
        of_release(&table, slot);
    }
    return NULL;
}
int main(void) {
    pthread_t t[8];
    for (long k = 0; k < 8; k++) pthread_create(&t[k], NULL, reads, (void *)(k + 1));
    for (int k = 0; k < 8; k++) pthread_join(t[k], NULL);
    for (int k = 0; k < OPEN_FILES; k++) {
        assert(!table.slot[k].users && table.slot[k].state != OF_BUSY);
        for (int j = 0; j < k; j++)
            assert(table.slot[k].state != OF_READY || table.slot[j].state != OF_READY || table.slot[k].at != table.slot[j].at || table.slot[k].rom != table.slot[j].rom);
    }
    assert(together);
    // a file read again right after isn't opened again
    int slot, opened;
    const int before = opens;
    assert(!of_acquire(&table, 0, 1000, &slot, &opened) && opened), of_release(&table, slot);
    assert(!of_acquire(&table, 0, 1000, &slot, &opened) && !opened), of_release(&table, slot);
    assert(opens == before + 1);
    puts("openfiles: ok");
    return 0;
}
