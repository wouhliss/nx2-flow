// nn::jit, for a game that makes code as it runs (Super Mario 64 of Super Mario 3D All-Stars, an N64 emulator).
//
// On its console the system's service "jit:u" does it: it loads the game's own code generator (a "plugin", an NRO of the game's
// files) in a process of its own, maps the memory the game gives for code there to be written and in the game to be run, and calls
// the plugin for each request. The title a game is started over isn't given that service, so the SDK's whole interface to it is
// answered here, and the plugin runs in this program, on the thread that asks.
//
// The memory for code: a homebrew program on a Switch 2 may not map code itself. kaiHEN's loader service ("ldr:ro", the session this
// program is handed: whole.c) does it for homebrew emulators, and it is asked the same here (libkaihen/JIT.md, its jit.c, ISC):
//   65010  pages of the heap become code at an address: run there, and out of reach where they were
//   65013  the service keeps a view of that code it can write
//   65014  bytes are copied into it through that view
//   65011  all of it undone
// So the plugin writes in a buffer of ordinary memory (it is told of two addresses, one to write at and one the code will run at:
// the console's service has two as well), and the stretch it says it made is then sent to where it runs. A kaiHEN without the view
// (65013) has the pages given back, written and made code again at each request.
//
// The game sets 384 MB aside for code and uses some 15: the first JIT_WINDOW of it is made code, and the next as much is the buffer
// the plugin writes in, so nothing is taken from elsewhere.
//
// How the interface is laid out and how a plugin is started are as in nxnative's hle_jit.c (MIT, Copyright (c) 2026 nxnative
// contributors: https://github.com/seedds/nxnative/pull/193) and switchbrew's page on the JIT services.
//
// The game's threads run most of this: no C library there (log.c), so what needs it is done by the log's thread (nx2_jit_step).
#if defined(__SWITCH2__) || defined(NX2_JIT_PC)
#include <stdlib.h>
#include <string.h>
#ifndef NX2_JIT_PC
#include <switch.h>

#include "nx2.h"
#endif
#include "spinlock.h"

#define JIT_WINDOW (64ull << 20)
#define JIT_PAGE 0x1000ull

typedef struct {
    u64 offset, size;
} JitRange;  // (nn::jit::CodeRange)
typedef struct {
    JitRange user_code, user_data, state, code, data;  // (address and size: as the game has them; the plugin's own memory; to write at)
} JitPlaces;
typedef u64 (*JitGenerate)(int *ret, JitRange *code_out, JitRange *data_out, JitPlaces *places, u64 command, const void *in, u64 in_size,
                           const JitRange *code_in, const JitRange *data_in, const void *data, u64 data_size, void *out, u64 out_size);
typedef u64 (*JitControl)(int *ret, JitPlaces *places, u64 command, const void *in, u64 in_size, void *out, u64 out_size);

// What the game has as its handle. The first five as the SDK's own (GetJitEnvironmentInfo gives the four after the first).
static struct {
    void *service;
    u64 code, code_size, data, data_size;
    JitPlaces places;
    JitGenerate generate;
    JitControl control;
    u8 *source;    // the pages the code is in
    u64 window;    // how much of the game's memory for code is made code
    int view;      // the service keeps a view of it
    u32 lock;
    u32 calls, bytes;
} jit;

// what the log's thread is asked to do, and how it went
static const u8 *volatile plugin_file;
static u64 plugin_base;
static volatile int asked;  // 1: to be done; 2: done; -1: it couldn't be
static const char *failed = "";

#ifndef NX2_JIT_PC
static int ro_session(Service *ro) {
    const Handle session = smGetServiceOverride(smEncodeName("ldr:ro"));
    if (session == INVALID_HANDLE) return 0;
    serviceCreate(ro, session);
    ro->own_handle = 0;
    return 1;
}
static u32 code_map(u64 at, u64 from, u64 size, int undo) {
    Service ro;
    if (!ro_session(&ro)) return ~0u;
    const struct {
        u64 pid, at, from, size;
    } in = {0, at, from, size};
    return serviceDispatchIn(&ro, undo ? 65011 : 65010, in, .in_send_pid = true);
}
static u32 code_view(u64 at, u64 size) {
    Service ro;
    if (!ro_session(&ro)) return ~0u;
    const struct {
        u64 pid, at, size;
    } in = {0, at, size};
    struct {  // (KaihenJitAliasInfo: where the service has it, and with what access)
        u64 address;
        u32 type, perm, attr, none;
    } out = {0};
    return serviceDispatchInOut(&ro, 65013, in, out, .in_send_pid = true);
}
static u32 code_send(u64 at, u64 offset, const void *bytes, u64 size) {
    Service ro;
    if (!ro_session(&ro)) return ~0u;
    const struct {
        u64 pid, at, offset, size;
    } in = {0, at, offset, size};
    return serviceDispatchIn(&ro, 65014, in, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In}, .buffers = {{bytes, size}}, .in_send_pid = true);
}
static u64 code_place(u64 size) {  // (the C library's side: virtmem has a lock of libnx's)
    virtmemLock();
    void *const at = virtmemFindCodeMemory(size, JIT_PAGE);
    if (at) virtmemAddReservation(at, size);
    virtmemUnlock();
    return (u64)at;
}
#endif

static void jit_fail(const char *why) {
    nx2_log("[jit] %s: the game can't go on\n", why);
    nx2_crash(why);
    nx2_exit();
}

// ---------------------------------------------------------------- the plugin
#if defined(__aarch64__)
enum { REL_RELATIVE = 1027, REL_GLOBAL = 1025, REL_JUMP = 1026, REL_ABSOLUTE = 257 };
#else
enum { REL_RELATIVE = 8, REL_GLOBAL = 6, REL_JUMP = 7, REL_ABSOLUTE = 1 };  // (the test's, on a PC)
#endif
static struct {
    const u8 *symbols;
    const char *names;
    const u32 *hash;
    u64 init;
} elf;
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return (u64)le32(p) | (u64)le32(p + 4) << 32; }

// Its image, where it is mapped: its table of symbols found, and its addresses set. It is bound to nothing but itself, as on the
// console: what it needs of others it asks for by name (nnjitpluginResolveBasicSymbols).
static const char *plugin_bind(u64 base) {
    const u8 *img = (const u8 *)base;
    const u64 mod = le32(img + 4);
    if (le32(img + mod) != 0x30444F4D) return "the game's code generator has no MOD0 header";
    u64 rela[2] = {0}, bytes[2] = {0};
    for (const u8 *d = img + mod + (s64)(s32)le32(img + mod + 4); le64(d); d += 16) {
        const u64 v = le64(d + 8);
        switch (le64(d)) {
        case 5: elf.names = (const char *)img + v; break;
        case 6: elf.symbols = img + v; break;
        case 4: elf.hash = (const u32 *)(img + v); break;
        case 12: elf.init = v; break;
        case 7: rela[0] = v; break;
        case 8: bytes[0] = v; break;
        case 23: rela[1] = v; break;
        case 2: bytes[1] = v; break;
        case 36: return "the game's code generator has relocations of a kind not read here (RELR)";
        default: break;
        }
    }
    if (!elf.names || !elf.symbols || !elf.hash) return "the game's code generator has no table of symbols";
    u32 set = 0;
    for (int t = 0; t < 2; t++)
        for (u64 k = 0; rela[t] && k + 24 <= bytes[t]; k += 24) {
            const u8 *r = img + rela[t] + k;
            const u32 type = le32(r + 8), symbol = le32(r + 12);
            const u64 addend = le64(r + 16);
            u64 v = base + addend;
            if (type != REL_RELATIVE) {
                if (type != REL_GLOBAL && type != REL_JUMP && type != REL_ABSOLUTE) return "the game's code generator has a relocation of an unknown kind";
                const u8 *s = elf.symbols + 24ull * symbol;
                const int defined = s[6] | s[7];
                if (!defined && s[4] >> 4 != 2) {
                    nx2_log("[jit] the plugin asks for %s, outside itself\n", elf.names + le32(s));
                    return "the game's code generator needs a function that isn't in it";
                }
                v = defined ? base + le64(s + 8) + (type == REL_JUMP ? 0 : addend) : 0;
            }
            *(u64 *)(base + le64(r)) = v;
            set++;
        }
    nx2_log("[jit] the plugin is at %x: %u addresses set\n", base, (u64)set);
    return NULL;
}
static void *plugin_symbol(const char *name) {
    for (u32 k = 1; k < elf.hash[1]; k++) {  // (DT_HASH: its second word is how many symbols there are)
        const u8 *s = elf.symbols + 24ull * k;
        const char *a = elf.names + le32(s), *b = name;
        if (!(s[6] | s[7])) continue;
        while (*a && *a == *b) a++, b++;
        if (!*a && !*b) return (void *)(plugin_base + le64(s + 8));
    }
    return NULL;
}

// (the log's thread: the memory made code, and the plugin put in memory as the game's other modules are, by the loader service)
static const char *set_up(void) {
    const u8 *file = plugin_file;
    jit.code = code_place(jit.window);
    if (!jit.code) return "there is no place for the code the game makes";
    const u32 rc = code_map(jit.code, (u64)jit.source, jit.window, 0);
    nx2_log("[jit] %u MB of the game's memory made code at %x: %x%s\n", jit.window >> 20, jit.code, (u64)rc, rc ? " (REFUSED)" : "");
    if (rc) return "kaiHEN's loader service refused to map the code the game makes (JIT): a newer kaiHEN may do it";
    const u32 rv = code_view(jit.code, jit.window);
    jit.view = !rv;
    nx2_log("[jit] the loader service's view of it, to write it: %x%s\n", (u64)rv, rv ? " (none: the pages are given back and made code again at each request)" : "");
    const u64 size = (le32(file + 0x18) + JIT_PAGE - 1) & ~(JIT_PAGE - 1);
    const u64 bss = ((u64)le32(file + 0x38) + JIT_PAGE - 1) & ~(JIT_PAGE - 1), bss_size = bss ? bss : JIT_PAGE;
    u8 *nro = aligned_alloc(JIT_PAGE, size), *zeros = aligned_alloc(JIT_PAGE, bss_size);
    if (!nro || !zeros) {
        free(nro), free(zeros);
        return "there is no memory left for the game's code generator";
    }
    memset(nro, 0, size), memcpy(nro, file, le32(file + 0x18)), memset(zeros, 0, bss_size);
    const u32 rn = nx2_ro_map(nro, size, zeros, bss_size, &plugin_base);
    nx2_log("[jit] the game's code generator, %u KB: mapped at %x: %x\n", size >> 10, plugin_base, (u64)rn);
    if (rn) return "the loader service refused the game's code generator";  // (its memory stays: what was done with it isn't known)
    return plugin_bind(plugin_base);
}
void nx2_jit_step(void) {  // (log.c's thread, at each of its rounds)
    if (__atomic_load_n(&asked, __ATOMIC_ACQUIRE) != 1) return;
    const char *why = set_up();
    if (why) failed = why;
    __atomic_store_n(&asked, why ? -1 : 2, __ATOMIC_RELEASE);
}

// what the plugin may ask for, by name
static void plugin_panic(const char *said) {
    nx2_log("[jit] the plugin gives up: %s\n", said ? said : "");
    jit_fail("the game's code generator stopped itself");
}
static void plugin_abort(const char *what, const char *function, const char *file, int line) {
    nx2_log("[jit] the plugin gives up: %s in %s (%s, line %d)\n", what ? what : "", function ? function : "", file ? file : "", (s64)line);
    jit_fail("the game's code generator stopped itself");
}
static void plugin_default(const char *function, const char *file, int line) { plugin_abort("a case it doesn't know", function, file, line); }
static void *plugin_asks(const char *name) {
    static const struct {
        const char *name;
        void *with;
    } given[] = {
        {"memcpy", (void *)memcpy},
        {"memmove", (void *)memmove},
        {"memset", (void *)memset},
        {"PanicForPlugin", (void *)plugin_panic},
        {"_ZN2nn4diag6detail9AbortImplEPKcS3_S3_i", (void *)plugin_abort},
        {"_ZN2nn6detail21UnexpectedDefaultImplEPKcS2_i", (void *)plugin_default},
    };
    for (u32 k = 0; name && k < sizeof given / sizeof *given; k++)
        if (!strcmp(name, given[k].name)) return given[k].with;
    nx2_log("[jit] the plugin asks for %s: not given\n", name ? name : "");
    return NULL;
}

// ---------------------------------------------------------------- the SDK's interface (on the game's threads)
static void jit_initialize(void) { nx2_log("[jit] the game makes code as it runs: answered by the loader, through kaiHEN\n"); }
static void jit_finalize(void) {}

// (sizes: the memory for code and for data; files: the plugin's NRR and NRO, and the size of the memory it keeps its state in; work:
// the three, one after another)
static u32 jit_create(void **out, const u64 *sizes, const u64 *files, u8 *work, u64 work_size) {
    const u64 code = sizes[0], data = sizes[1], state = files[4];
    nx2_log("[jit] %u KB for code, %u KB for data, %u KB for the plugin, of the game's %u KB\n", code >> 10, data >> 10, state >> 10, work_size >> 10);
    const u8 *nro = NULL;
    for (int k = 0; k < 2; k++) {
        const u8 *b = (const u8 *)files[2 * k];
        if (b && files[2 * k + 1] >= 0x80 && le32(b + 0x10) == 0x304F524E && le32(b + 0x18) <= files[2 * k + 1]) nro = b;
    }
    if (!nro) jit_fail("the game's code generator isn't in what the game gave");
    if (((u64)work | code | data | state) & (JIT_PAGE - 1) || code > work_size || data > work_size - code || state > work_size - code - data || !code)
        jit_fail("the game's memory for the code it makes isn't as expected");
    if (jit.service) jit_fail("the game asks for a second place to make code in");
    jit.window = code / 2 < JIT_WINDOW ? code / 2 & ~(JIT_PAGE - 1) : JIT_WINDOW;
    jit.source = work;
    jit.code_size = code, jit.data = (u64)(work + code), jit.data_size = data;
    plugin_file = nro;
    __atomic_store_n(&asked, 1, __ATOMIC_RELEASE);
    for (int k = 0; k < 3000 && __atomic_load_n(&asked, __ATOMIC_ACQUIRE) == 1; k++) svcSleepThread(10000000);
    const int done = __atomic_load_n(&asked, __ATOMIC_ACQUIRE);
    if (done != 2) jit_fail(done == 1 ? "the loader didn't get to what the game's code generator needs" : failed);
    jit.places = (JitPlaces){{jit.code, code}, {jit.data, data}, {jit.data + data, state}, {(u64)work + jit.window, code}, {jit.data, data}};

    void *const version = plugin_symbol("nnjitpluginGetVersion"), *const resolve = plugin_symbol("nnjitpluginResolveBasicSymbols"),
         *const diagnostics = plugin_symbol("nnjitpluginSetupDiagnostics"), *const configure = plugin_symbol("nnjitpluginConfigure"),
         *const prepared = plugin_symbol("nnjitpluginOnPrepared");
    jit.generate = (JitGenerate)plugin_symbol("nnjitpluginGenerateCode");
    jit.control = (JitControl)plugin_symbol("nnjitpluginControl");
    if (!version || !configure || !prepared || !jit.generate || !jit.control) jit_fail("the game's code generator lacks a function it should have");
    if (elf.init) ((void (*)(void))(plugin_base + elf.init))();
    const u64 made_for = ((u64(*)(void))version)();
    if ((u32)made_for > 1) jit_fail("the game's code generator is of a later kind than is known here");
    void *helper = (void *)plugin_asks;
    if (resolve) ((void (*)(void *))resolve)(helper);
    if (diagnostics) ((void (*)(u32, void **))diagnostics)(0, &helper);
    u32 modes[2] = {0};
    ((void (*)(u32 *))configure)(modes);
    ((void (*)(JitPlaces *))prepared)(&jit.places);
    jit.service = &jit;
    *out = &jit;
    nx2_log("[jit] the plugin is ready: it writes at %x what runs at %x\n", jit.places.code.offset, jit.code);
    return 0;
}

static void jit_destroy(void *handle) {
    (void)handle;
    nx2_log("[jit] the game is done with making code: %u requests\n", (u64)jit.calls);
    if (jit.service) code_map(jit.code, (u64)jit.source, jit.window, 1);  // (its memory is the game's again)
    jit.service = NULL;
}

typedef struct {
    u64 code, code_size, data, data_size;
} JitInfo;
static JitInfo jit_info(void *handle) {
    (void)handle;
    return (JitInfo){jit.code, jit.code_size, jit.data, jit.data_size};
}

static int jit_control(void *handle, u64 command, const void *in, u64 in_size, void *out, u64 out_size) {
    (void)handle;
    int ret = -1;
    nx2_spin_lock(&jit.lock);
    const u64 bad = jit.control(&ret, &jit.places, command, in, in_size, out, out_size);
    nx2_spin_unlock(&jit.lock);
    nx2_log("[jit] control %u, %u bytes: %d\n", command, in_size, (s64)ret);
    if (bad) jit_fail("the game's code generator refused what the game told it");
    return ret;
}

// what the plugin made, sent to where it runs
static u32 publish(const JitRange *r) {
    const u8 *made = (const u8 *)jit.places.code.offset + r->offset;
    u32 rc;
    if (jit.view) {
        rc = code_send(jit.code, r->offset, made, r->size);
    } else {
        rc = code_map(jit.code, (u64)jit.source, jit.window, 1);
        if (!rc) {
            memcpy(jit.source + r->offset, made, r->size);
            armDCacheFlush(jit.source + r->offset, r->size);
            rc = code_map(jit.code, (u64)jit.source, jit.window, 0);
        }
    }
    if (!rc) armICacheInvalidate((void *)(jit.code + r->offset), r->size);
    return rc;
}

static int jit_generate(JitRange *code_out, JitRange *data_out, void *handle, u64 command, const void *in, u64 in_size, const JitRange *code_in,
                        const JitRange *data_in, const void *data, u64 data_size, void *out, u64 out_size) {
    (void)handle;
    u64 given[4] = {0};  // (at most 32 bytes, with zeros after them, as the SDK sends them)
    for (u32 k = 0; data && k < data_size && k < sizeof given; k++) ((u8 *)given)[k] = ((const u8 *)data)[k];
    JitRange code = {0}, more = {0};
    int ret = -1;
    u32 rc = 0;
    nx2_spin_lock(&jit.lock);
    const u64 bad = jit.generate(&ret, &code, &more, &jit.places, command, in, in_size, code_in, data_in, given, data_size, out, out_size);
    const int fits = code.offset <= jit.window && code.size <= jit.window - code.offset;
    if (!bad && !ret && code.size && fits) rc = publish(&code);
    const u32 count = ++jit.calls;
    nx2_spin_unlock(&jit.lock);
    if (count <= 16 || !(count & (count - 1)) || bad || ret || rc || !fits)
        nx2_log("[jit] request %u, command %u: %u bytes in; %x bytes of code at %x, answer %d, sent: %x\n", (u64)count, command, in_size, code.size, code.offset,
                (s64)ret, (u64)rc);
    if (bad) jit_fail("the game's code generator refused a request of the game's");
    if (!fits) jit_fail("the game makes more code than was made room for");
    if (rc) jit_fail("kaiHEN's loader service refused the code the game made (JIT)");
    if (code_out) *code_out = code;
    if (data_out) *data_out = more;
    return ret;
}

void *nx2_jit_override(const char *name) {
    static const struct {
        const char *name;
        void *with;
    } calls[] = {
        {"_ZN2nn3jit10InitializeEv", (void *)jit_initialize},
        {"_ZN2nn3jit8FinalizeEv", (void *)jit_finalize},
        {"_ZN2nn3jit20CreateJitEnvironmentEPNS0_9JitHandleERKNS0_27JitEnvironmentConfigurationERKNS0_13JitPluginInfoEPvm", (void *)jit_create},
        {"_ZN2nn3jit21DestroyJitEnvironmentENS0_9JitHandleE", (void *)jit_destroy},
        {"_ZN2nn3jit21GetJitEnvironmentInfoENS0_9JitHandleE", (void *)jit_info},
        {"_ZN2nn3jit7ControlENS0_9JitHandleEmPKvmPvm", (void *)jit_control},
        {"_ZN2nn3jit12GenerateCodeEPNS0_9CodeRangeES2_NS0_9JitHandleEmPKvmRKS1_S7_S5_mPvm", (void *)jit_generate},
    };
    if (strncmp(name, "_ZN2nn3jit", 10)) return NULL;
    for (u32 k = 0; k < sizeof calls / sizeof *calls; k++)
        if (!strcmp(name, calls[k].name)) return calls[k].with;
    nx2_log("[jit] the game uses %s, which isn't answered here\n", name);
    return NULL;
}
#endif
