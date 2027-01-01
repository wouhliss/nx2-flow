// The stand-in for the SDK's nn::jit (runtime/jit.c), on a PC (x86-64): a code generator loaded from an NRO, and the code it makes
// run from where the game is told it is, with a loader service that keeps a view of the code and with one that doesn't.
// `make jittest` in menu/ builds and runs it:  jit_test <jit_plugin.so>
#define NX2_JIT_PC
#define _GNU_SOURCE
#include <elf.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;
static void nx2_log(const char *f, ...) { (void)f; }
static const char *crashed;
static void nx2_crash(const char *why) { crashed = why; }
static void nx2_exit(void) { printf("FAILED: the game was ended: %s\n", crashed), _exit(1); }
static void svcSleepThread(s64 ns) { usleep((useconds_t)(ns / 1000)); }
static void armDCacheFlush(void *at, u64 size) { (void)at, (void)size; }
static void armICacheInvalidate(void *at, u64 size) { (void)at, (void)size; }
// the loader service: the code is a copy that can be run, and its pages are out of reach meanwhile
static int has_view, mapped, sent, remapped;
static u64 code_place(u64 size) { return (u64)mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); }
static u32 code_map(u64 at, u64 from, u64 size, int undo) {
    if (undo == !mapped) return 1;
    if (undo) {
        mprotect((void *)from, size, PROT_READ | PROT_WRITE), mprotect((void *)at, size, PROT_NONE), remapped++;
    } else {
        mprotect((void *)at, size, PROT_READ | PROT_WRITE), __builtin_memcpy((void *)at, (void *)from, size);
        mprotect((void *)at, size, PROT_READ | PROT_EXEC), mprotect((void *)from, size, PROT_NONE);
    }
    mapped = !undo;
    return 0;
}
static u32 code_view(u64 at, u64 size) { return (void)at, (void)size, has_view ? 0 : 0xA0A; }
static u32 code_send(u64 at, u64 offset, const void *bytes, u64 size) {
    const u64 page = (at + offset) & ~0xFFFull, end = (at + offset + size + 0xFFF) & ~0xFFFull;
    mprotect((void *)page, end - page, PROT_READ | PROT_WRITE), __builtin_memcpy((void *)(at + offset), bytes, size);
    mprotect((void *)page, end - page, PROT_READ | PROT_EXEC), sent++;
    return 0;
}
static u32 nx2_ro_map(u8 *nro, u64 size, u8 *bss, u64 bss_size, u64 *at) {
    u8 *p = mmap(NULL, size + bss_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    __builtin_memcpy(p, nro, size), __builtin_memcpy(p + size, bss, bss_size);
    *at = (u64)p;
    free(nro), free(bss);  // (the service has them: out of reach from here on)
    return 0;
}
#include "../runtime/jit.c"

static int bad;
static void check(int ok, const char *what) {
    if (!ok) bad++, printf("FAILED: %s\n", what);
}
// the library as an NRO: its parts where they are loaded, the header's numbers, and MOD0 after them
static u8 *nro_of(const char *path, u64 *size) {
    static u8 so[1 << 20];
    FILE *f = fopen(path, "rb");
    if (!f || !fread(so, 1, sizeof so, f)) puts("no plugin"), _exit(1);
    fclose(f);
    const Elf64_Ehdr *e = (const Elf64_Ehdr *)so;
    const Elf64_Phdr *p = (const Elf64_Phdr *)(so + e->e_phoff);
    u64 end = 0, filled = 0, dynamic = 0;
    for (int k = 0; k < e->e_phnum; k++) {
        if (p[k].p_type == PT_DYNAMIC) dynamic = p[k].p_vaddr;
        if (p[k].p_type != PT_LOAD) continue;
        if (p[k].p_vaddr + p[k].p_memsz > end) end = p[k].p_vaddr + p[k].p_memsz, filled = p[k].p_vaddr + p[k].p_filesz;
    }
    (void)filled;
    const u64 mod = (end + 0xFFF) & ~0xFFFull;  // (the bss is in the file, and another follows)
    u8 *nro = calloc(1, *size = mod + 0x1000);
    for (int k = 0; k < e->e_phnum; k++)
        if (p[k].p_type == PT_LOAD) memcpy(nro + p[k].p_vaddr, so + p[k].p_offset, p[k].p_filesz);
    memset(nro, 0, 0x80);
    *(u32 *)(nro + 4) = (u32)mod, *(u32 *)(nro + 0x10) = 0x304F524E, *(u32 *)(nro + 0x18) = (u32)*size, *(u32 *)(nro + 0x38) = 0x123;
    *(u32 *)(nro + mod) = 0x30444F4D, *(s32 *)(nro + mod + 4) = (s32)((s64)dynamic - (s64)mod);
    return nro;
}
static volatile int stop;
static void *log_thread(void *none) {
    while (!stop) nx2_jit_step(), usleep(1000);
    return none;
}

static void game(u8 *nro, u64 nro_size, int view) {
    enum { CODE = 0x800000, DATA = 0x200000, STATE = 0x200000 };
    memset(&jit, 0, sizeof jit), memset(&elf, 0, sizeof elf), asked = 0;
    has_view = view, mapped = sent = remapped = 0;
    u8 *work = mmap(NULL, CODE + DATA + STATE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    static u8 nrr[0x80] = "NRR0";
    const u64 sizes[2] = {CODE, DATA}, files[5] = {(u64)nrr, sizeof nrr, (u64)nro, nro_size, STATE};
    void *(*by)(const char *) = nx2_jit_override;
    u32 (*create)(void **, const u64 *, const u64 *, u8 *, u64) =
        by("_ZN2nn3jit20CreateJitEnvironmentEPNS0_9JitHandleERKNS0_27JitEnvironmentConfigurationERKNS0_13JitPluginInfoEPvm");
    JitInfo (*info)(void *) = by("_ZN2nn3jit21GetJitEnvironmentInfoENS0_9JitHandleE");
    int (*control)(void *, u64, const void *, u64, void *, u64) = by("_ZN2nn3jit7ControlENS0_9JitHandleEmPKvmPvm");
    int (*generate)(JitRange *, JitRange *, void *, u64, const void *, u64, const JitRange *, const JitRange *, const void *, u64, void *, u64) =
        by("_ZN2nn3jit12GenerateCodeEPNS0_9CodeRangeES2_NS0_9JitHandleEmPKvmRKS1_S7_S5_mPvm");
    void (*destroy)(void *) = by("_ZN2nn3jit21DestroyJitEnvironmentENS0_9JitHandleE");
    check(by("_ZN2nn3jit10InitializeEv") && by("_ZN2nn3jit8FinalizeEv") && !by("_ZN2nn2oe5OtherEv") && !by("_ZN2nn3jit5OtherEv"), "what is answered");
    void *h = NULL;
    check(!create(&h, sizes, files, work, CODE + DATA + STATE) && h, "the place to make code in");
    const JitInfo at = info(h);
    check(at.code && at.code_size == CODE && at.data == (u64)work + CODE && at.data_size == DATA, "where it is, as the game is told");
    u64 told = 0;
    check(!control(h, 0, "x", 1, &told, 8) && told == at.code, "the plugin: started once, its addresses set, told where the code runs");
    check(control(h, 5, "x", 1, &told, 8) == -1, "its refusal handed on");
    int (*made[3])(void);
    for (u32 k = 0; k < 3; k++) {
        const JitRange in = {k * 0x1FF8, CODE - k * 0x1FF8}, none = {0};  // (the second across two pages)
        JitRange code, data;
        const u32 number = 0x01020304 + k;
        char out[4];
        check(!generate(&code, &data, h, 4, NULL, 0, &in, &none, &number, 4, out, 4) && code.offset == in.offset && code.size == 6 && !data.size && !memcmp(out, "made", 4),
              "code made");
        made[k] = (int (*)(void))(at.code + code.offset);
    }
    for (u32 k = 0; k < 3; k++) check(made[k]() == (int)(0x01020304 + k), "code run, the earlier ones too");
    check(view ? sent == 3 && !remapped : !sent && remapped == 3, "sent as the loader service can");
    destroy(h);
    memset(work, 1, CODE);  // (the game's memory again)
    munmap(work, CODE + DATA + STATE);
}
int main(int argc, char **argv) {
    if (argc != 2) return 1;
    pthread_t t;
    pthread_create(&t, NULL, log_thread, NULL);
    u64 size = 0;
    u8 *nro = nro_of(argv[1], &size);
    game(nro, size, 1);
    game(nro, size, 0);
    stop = 1, pthread_join(t, NULL);
    free(nro);
    return printf(bad ? "jit: %d failed\n" : "jit: all held\n", bad), bad != 0;
}
