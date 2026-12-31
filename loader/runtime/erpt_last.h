// The console's own record of a program it closed for an error: which error, and where the program was (its registers, its
// callers), read from the error reports' service. Used by the game loader (erpt.c, for crash.txt) and by the menu, for a game
// started through LayeredFS, which leaves no log of its own when it closes before its modules run (menu/source/lfs/lfs_run.c).
// It only reads: nothing of the system's is changed or removed.
#pragma once
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------- a report's fields (MessagePack: a map of names to values)
// A report also holds what tells one console from another (its serial number, its network's addresses). So only the fields whose
// names are of these are written; of the others only the names, where erpt_names asks for them (the menu's layered-restore.txt).
static int erpt_names;
static int erpt_wanted(const char *name, unsigned len) {
    static const char *const parts[] = {"Register", "Backtrace", "MappedAddr", "FaultAddr", "ProcessorState", "ProgramCounter", "LinkRegister",
                                        "StackPointer", "Exception", "AbortType", "AbortFlag", "ProgramId", "Aarch64", "Aarch32"};
    for (unsigned k = 0; k < sizeof parts / sizeof *parts; k++) {
        const unsigned n = (unsigned)strlen(parts[k]);
        for (unsigned at = 0; at + n <= len; at++)
            if (!memcmp(name + at, parts[k], n)) return 1;
    }
    return 0;
}
typedef struct {
    const unsigned char *b;
    unsigned at, size;
    int bad;
} ErptRead;
static unsigned long long erpt_be(ErptRead *r, unsigned n) {
    unsigned long long v = 0;
    if (r->bad || n > r->size - r->at) {
        r->bad = 1;
        return 0;
    }
    while (n--) v = v << 8 | r->b[r->at++];
    return v;
}
// what is next: 'u' a number (in *v), 's' text and 'b' bytes (*v of them, at r->at), 'a' a list and 'm' a map (*v entries), 'x' other
static char erpt_next(ErptRead *r, unsigned long long *v) {
    const unsigned c = (unsigned)erpt_be(r, 1);
    *v = 0;
    if (r->bad) return 'x';
    if (c < 0x80 || c >= 0xE0) return *v = c < 0x80 ? c : (unsigned long long)(long long)(signed char)c, 'u';
    if (c < 0x90) return *v = c & 15, 'm';
    if (c < 0xA0) return *v = c & 15, 'a';
    if (c < 0xC0) return *v = c & 31, 's';
    switch (c) {
    case 0xC2: case 0xC3: return *v = c & 1, 'u';
    case 0xC4: case 0xC5: case 0xC6: return *v = erpt_be(r, 1u << (c - 0xC4)), 'b';
    case 0xCA: r->at += 4; return 'x';
    case 0xCB: r->at += 8; return 'x';
    case 0xCC: case 0xCD: case 0xCE: case 0xCF: return *v = erpt_be(r, 1u << (c - 0xCC)), 'u';
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: return *v = erpt_be(r, 1u << (c - 0xD0)), 'u';
    case 0xD9: case 0xDA: case 0xDB: return *v = erpt_be(r, 1u << (c - 0xD9)), 's';
    case 0xDC: case 0xDD: return *v = erpt_be(r, 2u << (c - 0xDC)), 'a';
    case 0xDE: case 0xDF: return *v = erpt_be(r, 2u << (c - 0xDE)), 'm';
    case 0xC0: return 'x';
    default: r->bad = 1; return 'x';  // (a kind no report has been seen with: nothing after it can be told)
    }
}
static void erpt_put(char *to, size_t size, size_t *n, const char *text, unsigned len) {
    for (unsigned k = 0; k < len && *n + 1 < size; k++) to[(*n)++] = text[k] >= 32 && text[k] < 127 ? text[k] : '?';
    if (size) to[*n] = 0;
}
static void erpt_value(ErptRead *r, int say, int depth, char *to, size_t size, size_t *n) {
    unsigned long long v;
    const char kind = erpt_next(r, &v);
    char t[24];
    if (kind == 'u') {
        const int len = snprintf(t, sizeof t, " %llx", v);
        if (say) erpt_put(to, size, n, t, (unsigned)len);
    } else if (kind == 's' || kind == 'b') {
        if (r->bad || v > r->size - r->at) {
            r->bad = 1;
            return;
        }
        if (say && kind == 's') erpt_put(to, size, n, " ", 1), erpt_put(to, size, n, (const char *)r->b + r->at, (unsigned)v);
        for (unsigned k = 0; say && kind == 'b' && k < v && k < 64; k++) {
            snprintf(t, sizeof t, "%s%02x", k ? "" : " ", r->b[r->at + k]);
            erpt_put(to, size, n, t, (unsigned)strlen(t));
        }
        r->at += (unsigned)v;
    } else if (kind == 'a' || kind == 'm') {
        if (depth > 4) r->bad = 1;
        for (unsigned long long k = 0; k < (kind == 'm' ? 2 * v : v) && !r->bad; k++) erpt_value(r, say, depth + 1, to, size, n);
    }
    if (r->at > r->size) r->bad = 1;
}
// the wanted fields of a report, a line each ("  name: numbers in hex"), into `to`
static void erpt_fields(const unsigned char *b, unsigned size, char *to, size_t room) {
    ErptRead r = {b, 0, size, 0};
    unsigned long long count, len, read = 0;
    size_t n = 0;
    if (room) to[0] = 0;
    if (erpt_next(&r, &count) != 'm') return;
    for (unsigned long long k = 0; k < count && !r.bad; k++) {
        if (erpt_next(&r, &len) != 's' || r.bad || len > r.size - r.at) break;
        const char *name = (const char *)b + r.at;
        const int say = erpt_wanted(name, (unsigned)len);
        r.at += (unsigned)len;
        if (say) erpt_put(to, room, &n, "  ", 2), erpt_put(to, room, &n, name, (unsigned)len), erpt_put(to, room, &n, ":", 1);
        erpt_value(&r, say, 0, to, room, &n);
        if (say && n + 1 < room) to[n++] = '\n', to[n] = 0;
        read += !r.bad;
    }
    if (erpt_names && !r.bad) {
        ErptRead again = {b, 0, size, 0};
        erpt_next(&again, &count);
        erpt_put(to, room, &n, "  (its other fields, by name only:", 34);
        for (unsigned long long k = 0; k < count && !again.bad; k++) {
            if (erpt_next(&again, &len) != 's' || again.bad || len > again.size - again.at) break;
            const char *name = (const char *)b + again.at;
            again.at += (unsigned)len;
            if (!erpt_wanted(name, (unsigned)len)) erpt_put(to, room, &n, " ", 1), erpt_put(to, room, &n, name, (unsigned)len);
            erpt_value(&again, 0, 0, to, room, &n);
        }
        erpt_put(to, room, &n, ")", 1);
        if (n + 1 < room) to[n++] = '\n', to[n] = 0;
    }
    // (whether that was all of it: a report with no registers in it, or one this couldn't read to its end)
    char t[96];
    const int said = snprintf(t, sizeof t, "  (%llu of the report's %llu fields read, %u of %u bytes)\n", read, count, r.at, size);
    erpt_put(to, room, &n, t, (unsigned)said - 1);
    if (n + 1 < room) to[n++] = '\n', to[n] = 0;
}

// ---------------------------------------------------------------- the newest report of a program's fault
// Of the newest reports, the newest one of a program's fault (their codes begin 2168-) written from `from` to `to_time` (the
// console's clock, seconds; 0: no bound); any: the newest of any error, not of a fault only. `to` says which error, `more` where the program was (erpt_fields).
// 1: there is one; 0: none; -1: the reports can't be asked.
#ifdef __SWITCH2__
#include <switch.h>
static int erpt_last(char *to, size_t size, char *more, size_t more_size, s64 from, s64 to_time, int any) {
    Service r, mgr;
    int found = -1;
    if (size) to[0] = 0;
    if (more_size) more[0] = 0;
    if (R_FAILED(smGetService(&r, "erpt:r"))) return -1;
    if (R_FAILED(serviceDispatch(&r, 1, .out_num_objects = 1, .out_objects = &mgr))) {
        serviceClose(&r);
        return -1;
    }
    static u8 list[0x15E8];
    const u32 type = 2;
    if (R_SUCCEEDED(serviceDispatchIn(&mgr, 0, type, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out}, .buffers = {{list, sizeof list}}))) {
        const u32 count = *(const u32 *)list;
        found = 0;
        for (u32 k = 0; k < count && k < 12 && !found; k++) {
            s64 when = 0;  // (when the report was written, by the clock the user sets: the newest come first)
            memcpy(&when, list + 8 + k * 0x70 + 0x40, 8);
            if (from && when < from - 5) break;
            if (to_time && when > to_time + 90) continue;
            Service rep;
            if (R_FAILED(serviceDispatch(&r, 0, .out_num_objects = 1, .out_objects = &rep))) break;
            struct {
                u8 id[20];
            } in;
            memcpy(in.id, list + 8 + k * 0x70 + 4, 20);
            static u8 report[0x20000];
            u32 have = 0;
            if (R_SUCCEEDED(serviceDispatchIn(&rep, 0, in))) {
                while (have < sizeof report) {
                    u32 got = 0;
                    if (R_FAILED(serviceDispatchOut(&rep, 1, got, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                                                    .buffers = {{report + have, sizeof report - have}})) || !got || got > sizeof report - have)
                        break;
                    have += got;
                }
                const u32 head = have < 0x400 ? have : 0x400;  // (the code is the first thing in a report)
                for (u32 at = 0; at + 24 < head; at++) {
                    if (memcmp(report + at, "ErrorCode", 9) || (report[at + 9] & 0xE0) != 0xA0) continue;
                    const u32 len = report[at + 9] & 31;
                    char code[32] = {0};
                    memcpy(code, report + at + 10, len < head - at - 10 ? len : head - at - 10);
                    if (!any && strncmp(code, "2168-", 5)) break;
                    const char *what = !strcmp(code, "2168-0000") ? "an instruction the processor doesn't know" : !strcmp(code, "2168-0001") ? "a jump to a place with no code (instruction abort)"
                                     : !strcmp(code, "2168-0002") ? "memory read or written where there is none (data abort)" : !strcmp(code, "2168-0003") ? "a misaligned access"
                                     : !strcmp(code, "2168-0006") ? "the program ended itself (a break)" : !strcmp(code, "2168-0008") ? "a system call the kernel didn't allow"
                                     : !strncmp(code, "2168-", 5) ? "a fault" : "an error of the system's or of a program's (not a fault)";
                    snprintf(to, size, "error %s: %s", code, what);
                    if (more_size) {
                        const int n = from ? snprintf(more, more_size, "  (written %lld s after that start)\n", (long long)(when - from)) : 0;
                        if (n >= 0 && (size_t)n < more_size) erpt_fields(report, have, more + n, more_size - (size_t)n);
                    }
                    found = 1;
                    break;
                }
            }
            serviceDispatch(&rep, 4);
            serviceClose(&rep);
        }
    }
    serviceClose(&mgr);
    serviceClose(&r);
    return found;
}
#endif
