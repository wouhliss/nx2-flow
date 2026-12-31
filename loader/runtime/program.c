// A collection's programs. A title may be made of several programs (Super Mario 3D All-Stars: its menu, 0, and its games, 1 to 3).
// Its menu starts a game with nn::oe::ExecuteProgram(number, parameter), by which the console ends the program and starts the
// other one of the same title. Here the title is the one this was started over, which has no such program. So what is asked is
// written to sdmc:/nx2-flow/next-program.txt and the title is started again (svc.c): nx2-flow, opened over it, reads the file and
// starts that program at once. The parameter is given to it as the console would (TryPopLaunchParameter).
//   next-program.txt: the game's file, the program's number, when (seconds, the console's clock), the parameter in hexadecimal
#ifdef NX2_LOADER
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <time.h>

#include "nx2.h"
#include "program.h"
void nx2_log(const char *fmt, ...);

#define NEXT_FILE "sdmc:/nx2-flow/next-program.txt"
#define PARAM_MAX 0x100
extern int nx2_nsp_program;  // (nsp.c: the program opened; -1 the largest)

static char from[1024];
static u8 given[PARAM_MAX];
static u32 given_size;
static int given_taken;

static u8 asked[PARAM_MAX];
static u32 asked_size;
static u64 asked_index;
static volatile int asking;  // 1: to be written; 2: written; -1: it couldn't be

void nx2_program_given(int index, const char *hex) {
    nx2_nsp_program = index;
    given_size = 0;
    for (; hex && hex[0] && hex[1] && given_size < PARAM_MAX; hex += 2) {
        const char two[3] = {hex[0], hex[1], 0};
        char *end;
        given[given_size] = (u8)strtoul(two, &end, 16);
        if (*end) {
            given_size = 0;
            break;
        }
        given_size++;
    }
}
void nx2_program_path(const char *named) { snprintf(from, sizeof from, "%s", named ? named : ""); }

// (from here to nx2_program_ask: on the game's threads, so no C library that needs a thread of the host's)
typedef u32 (*ExecuteFn)(int, const void *, u64);
static ExecuteFn real_execute;
static u32 execute(int index, const void *param, u64 size) {
    asked_size = param && size <= PARAM_MAX ? (u32)size : 0;
    for (u32 k = 0; k < asked_size; k++) asked[k] = ((const u8 *)param)[k];
    nx2_log("[program] the game asks for program %d of its title, with %u bytes\n", (s64)index, size);
    return real_execute(index, param, size);  // (its request to the system is seen in svc.c)
}
typedef bool (*PopFn)(u64 *, void *, u64);
static PopFn real_pop;
static u64 (*real_language)(void);  // (nn::settings::LanguageCode: 8 letters)
static bool pop(u64 *size, void *out, u64 room) {
    if (!__atomic_exchange_n(&given_taken, 1, __ATOMIC_ACQ_REL)) {
        if (!given_size && nx2_nsp_program > 0) {
            // (a game started without its menu: Super Mario 3D All-Stars' would have given the language and two volumes, as rom32.c has it)
            const u64 language = real_language ? real_language() : 0x53552D6E65ull;  // ("en-US")
            const u32 one = 0x3F800000u;
            memcpy(given, &language, 8), memcpy(given + 8, &one, 4), memcpy(given + 12, &one, 4);
            given_size = 16;
        }
        if (given_size && size && out && room >= given_size) {
            memcpy(out, given, given_size);
            *size = given_size;
            nx2_log("[program] the game is given its launch parameter, %u bytes\n", (u64)given_size);
            return true;
        }
    }
    return real_pop(size, out, room);
}
void *nx2_program_override(const char *name) {
    if (nx2_nsp_program < 0 || strncmp(name, "_ZN2nn2oe", 9)) return NULL;
    if (!strcmp(name, "_ZN2nn2oe14ExecuteProgramEiPKvm")) {
        real_execute = (ExecuteFn)nx2_symbol(name);
        return real_execute ? execute : NULL;
    }
    if (!strcmp(name, "_ZN2nn2oe21TryPopLaunchParameterEPmPvm")) {
        real_pop = (PopFn)nx2_symbol(name);
        real_language = (u64 (*)(void))nx2_symbol("_ZN2nn2oe18GetDesiredLanguageEv");
        return real_pop ? pop : NULL;
    }
    return NULL;
}
int nx2_program_ask(u64 index) {
    if (nx2_nsp_program < 0 || !from[0] || index > 0xFF) return 0;
    asked_index = index;
    __atomic_store_n(&asking, 1, __ATOMIC_RELEASE);
    for (int k = 0; k < 300 && __atomic_load_n(&asking, __ATOMIC_ACQUIRE) == 1; k++) svcSleepThread(10000000);
    return __atomic_load_n(&asking, __ATOMIC_ACQUIRE) == 2;
}
void nx2_program_step(void) {
    if (__atomic_load_n(&asking, __ATOMIC_ACQUIRE) != 1) return;
    FILE *f = fopen(NEXT_FILE, "wb");
    int ok = f != NULL;
    if (f) {
        fprintf(f, "%s\n%u\n%lld\n", from, (unsigned)asked_index, (long long)time(NULL));
        for (u32 k = 0; k < asked_size; k++) fprintf(f, "%02x", asked[k]);
        fputc('\n', f);
        ok = !ferror(f);
        if (fclose(f)) ok = 0;
    }
    if (!ok) remove(NEXT_FILE);
    __atomic_store_n(&asking, ok ? 2 : -1, __ATOMIC_RELEASE);
}
#endif
