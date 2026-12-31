// The card's loose files that are kept open, for the game's threads that read them (game.c, loose_read).
//
// One lock used to be held for as long as a file was looked for and read: a thread that opened a file (13 ms on a card, in a
// folder of thousands) held every other thread's reads meanwhile, although the game had asked for them at once. Here the lock
// is held only to look at the table: each file is opened, and read, with the others going on.
// No C library: this runs on the game's threads. What opens and closes a file is given by the includer (OF_OPEN, OF_CLOSE,
// OF_SLEEP), so that a test can run it on a computer (loader/tests/openfiles_test.c).
#pragma once
#include <stdint.h>

#define OPEN_FILES 32
enum { OF_FREE, OF_BUSY, OF_READY };  // (busy: being opened, or the one before it closed, by one thread)
typedef struct {
    OF_FILE file;
    uint64_t at, age;
    uint32_t rom, users, state;
} OpenFile;
typedef struct {
    OpenFile slot[OPEN_FILES];
    uint64_t clock;
    uint32_t lock;
} OpenFiles;

static inline void of_lock(OpenFiles *t) {
    uint32_t spins = 0;
    while (__atomic_exchange_n(&t->lock, 1u, __ATOMIC_ACQUIRE)) OF_SLEEP(spins < 16 ? 0 : 100000), spins++;
}
static inline void of_unlock(OpenFiles *t) { __atomic_store_n(&t->lock, 0u, __ATOMIC_RELEASE); }

// the file `at` of image `rom`, open, and not closed before of_release: its place in *slot. 0, or what opening it said.
// *opened: 1 when this call opened it.
static inline uint32_t of_acquire(OpenFiles *t, uint32_t rom, uint64_t at, int *slot, int *opened) {
    *opened = 0;
    for (;;) {
        int found = -1, place = -1, wait = 0;
        of_lock(t);
        for (int k = 0; k < OPEN_FILES; k++) {
            OpenFile *f = &t->slot[k];
            if (f->state != OF_FREE && f->rom == rom && f->at == at) found = k;
            if (f->state == OF_BUSY || (f->state == OF_READY && f->users)) continue;
            if (place < 0 || (t->slot[place].state != OF_FREE && (f->state == OF_FREE || f->age < t->slot[place].age))) place = k;
        }
        if (found >= 0 && t->slot[found].state == OF_READY) {
            t->slot[found].users++, t->slot[found].age = ++t->clock;
            of_unlock(t);
            *slot = found;
            return 0;
        }
        if (found >= 0 || place < 0) wait = 1;  // (another thread is opening it; or every one is being read)
        if (wait) {
            of_unlock(t);
            OF_SLEEP(100000);
            continue;
        }
        OpenFile *f = &t->slot[place];
        const int shut = f->state == OF_READY;
        f->state = OF_BUSY, f->rom = rom, f->at = at;
        of_unlock(t);
        if (shut) OF_CLOSE(&f->file);
        const uint32_t rc = OF_OPEN(rom, at, &f->file);
        of_lock(t);
        f->state = rc ? OF_FREE : OF_READY, f->users = rc ? 0 : 1, f->age = ++t->clock;
        of_unlock(t);
        *slot = place, *opened = 1;
        return rc;
    }
}
static inline void of_release(OpenFiles *t, int slot) {
    of_lock(t);
    t->slot[slot].users--;
    of_unlock(t);
}
