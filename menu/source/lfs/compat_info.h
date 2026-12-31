// SPDX-License-Identifier: GPL-2.0-or-later

// The console's own settings for Switch 1 games. A Switch 2 keeps, in the system data 0400000000000848, a list of the changes its
// code for Switch games (nnCompat) makes for particular titles, ApplicationCompatibilityInfo.json:
//   {"records": [{"application_id": "0x...", "target_max_version": n, "application_layer_info": {"graphics_config": "0x...",
//    "movie_config": ..., "audio_config": ..., "misc_config": ...}}, ...]}
// (a number may be a string; a record is for the versions up to its target_max_version, or for all of them without one). The
// console hands a process the settings of the title it is started as, so a game in place of another title has that title's, not
// its own. What the list is and that a 32-bit game closes without it was found by SeedSwap (its issue 28); the reading is this
// file's own. No console calls here: tried on a computer by preview/compat_info_test.cpp.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define COMPAT_INFO_DATA 0x0400000000000848ull
#define COMPAT_INFO_NAME "ApplicationCompatibilityInfo.json"

typedef struct {
    int found;         // 1: the list has a record for the game (its words may all be 0)
    uint64_t id;       // the record's title
    uint64_t limit;    // the last version it is for (UINT64_MAX: all)
    uint64_t words[4]; // graphics, movie, audio, misc
} CompatWords;

typedef struct {
    const char *p, *end;
    int bad;
} CiText;

static inline void ci_space(CiText *t) {
    while (t->p < t->end && (*t->p == ' ' || *t->p == '\t' || *t->p == '\r' || *t->p == '\n')) t->p++;
}
static inline int ci_take(CiText *t, char c) {
    ci_space(t);
    if (t->p < t->end && *t->p == c) return t->p++, 1;
    return 0;
}
// a string's text, cut to `size` (an escape is kept as its letter: no name or number here has one)
static inline void ci_string(CiText *t, char *out, size_t size) {
    size_t n = 0;
    if (!ci_take(t, '"')) {
        t->bad = 1;
        return;
    }
    while (t->p < t->end && *t->p != '"') {
        if (*t->p == '\\' && ++t->p >= t->end) break;
        if (n + 1 < size) out[n++] = *t->p;
        t->p++;
    }
    if (size) out[n] = 0;
    if (t->p < t->end) t->p++;
    else t->bad = 1;
}
// a value that isn't an object or an array, as a number: 1 when it is one (written as a number, or in a string: 0x... or decimal)
static inline int ci_number(CiText *t, uint64_t *out) {
    char s[48];
    size_t n = 0;
    ci_space(t);
    if (t->p < t->end && *t->p == '"') ci_string(t, s, sizeof s);
    else {
        while (t->p < t->end && !strchr(",]} \t\r\n", *t->p)) {
            if (n + 1 < sizeof s) s[n++] = *t->p;
            t->p++;
        }
        s[n] = 0;
        if (!n) t->bad = 1;
    }
    if (s[0] < '0' || s[0] > '9') return 0;  // (null, true, a negative number, a word)
    char *e;
    const uint64_t v = strtoull(s, &e, s[0] == '0' && (s[1] | 32) == 'x' ? 16 : 10);
    if (*e) return 0;
    *out = v;
    return 1;
}
static inline void ci_skip(CiText *t, int depth) {
    char s[4];
    uint64_t v;
    ci_space(t);
    if (t->bad || depth > 32 || t->p >= t->end) {
        t->bad = 1;
        return;
    }
    const char c = *t->p;
    if (c != '{' && c != '[') {
        ci_number(t, &v);
        return;
    }
    const char close = c == '{' ? '}' : ']';
    t->p++;
    if (ci_take(t, close)) return;
    do {
        if (c == '{') {
            ci_string(t, s, sizeof s);
            if (!ci_take(t, ':')) t->bad = 1;
        }
        ci_skip(t, depth + 1);
    } while (!t->bad && ci_take(t, ','));
    if (!ci_take(t, close)) t->bad = 1;
}
static inline void ci_layer(CiText *t, uint64_t words[4]) {
    static const char *const names[4] = {"graphics_config", "movie_config", "audio_config", "misc_config"};
    ci_space(t);
    if (t->p >= t->end || *t->p != '{') {
        ci_skip(t, 0);  // (null: none)
        return;
    }
    t->p++;
    if (ci_take(t, '}')) return;
    do {
        char key[40];
        ci_string(t, key, sizeof key);
        if (!ci_take(t, ':')) t->bad = 1;
        int k = 0;
        while (k < 4 && strcmp(key, names[k])) k++;
        ci_space(t);
        if (k < 4 && t->p < t->end && *t->p != '{' && *t->p != '[') {
            if (!ci_number(t, &words[k])) words[k] = 0;
        } else ci_skip(t, 0);
    } while (!t->bad && ci_take(t, ','));
    if (!ci_take(t, '}')) t->bad = 1;
}

// The record for the game: its own title's first, else its collection's (`app`), each the one with the lowest last version that is
// not below `version` (-1: not known, the one for the latest versions). `why` says what was wrong with the list, or NULL.
static inline CompatWords compat_info_find(const char *json, size_t size, uint64_t title, uint64_t app, long long version, const char **why) {
    CompatWords best[2];
    memset(best, 0, sizeof best);
    CiText t = {json, json + size, 0};
    int seen = 0;
    *why = NULL;
    if (size >= 3 && !memcmp(json, "\xEF\xBB\xBF", 3)) t.p += 3;
    if (!ci_take(&t, '{')) t.bad = 1;
    else if (!ci_take(&t, '}')) {
        do {
            char key[40];
            ci_string(&t, key, sizeof key);
            if (!ci_take(&t, ':')) t.bad = 1;
            if (t.bad || strcmp(key, "records") || !ci_take(&t, '[')) {
                ci_skip(&t, 0);
                continue;
            }
            seen = 1;
            if (ci_take(&t, ']')) continue;
            do {
                CompatWords r;
                memset(&r, 0, sizeof r);
                r.limit = UINT64_MAX;
                if (!ci_take(&t, '{')) {
                    t.bad = 1;
                    break;
                }
                if (!ci_take(&t, '}')) {
                    do {
                        ci_string(&t, key, sizeof key);
                        if (!ci_take(&t, ':')) t.bad = 1;
                        if (!strcmp(key, "application_layer_info")) ci_layer(&t, r.words);
                        else if (!strcmp(key, "application_id") || !strcmp(key, "target_max_version")) {
                            ci_space(&t);
                            if (t.p < t.end && (*t.p == '{' || *t.p == '[')) ci_skip(&t, 0);
                            else if (key[0] == 'a') r.found = ci_number(&t, &r.id);
                            else if (!ci_number(&t, &r.limit)) r.limit = UINT64_MAX;
                        } else ci_skip(&t, 0);
                    } while (!t.bad && ci_take(&t, ','));
                    if (!ci_take(&t, '}')) t.bad = 1;
                }
                const int k = r.id == title ? 0 : r.id == app ? 1 : 2;
                if (!t.bad && r.found && k < 2 && (version < 0 || (uint64_t)version <= r.limit) &&
                    (!best[k].found || (version < 0 ? r.limit > best[k].limit : r.limit < best[k].limit)))
                    best[k] = r;
            } while (!t.bad && ci_take(&t, ','));
            if (!ci_take(&t, ']')) t.bad = 1;
        } while (!t.bad && ci_take(&t, ','));
        if (!ci_take(&t, '}')) t.bad = 1;
    }
    if (t.bad || !seen) {
        *why = t.bad ? "it can't be read as JSON" : "it has no records";
        memset(best, 0, sizeof best);
    }
    return best[0].found ? best[0] : best[1];
}

static inline uint64_t ci_u64(const uint8_t *p) {
    uint64_t v = 0;
    for (int k = 7; k >= 0; k--) v = v << 8 | p[k];
    return v;
}
// The list's file in the system data's RomFS image; NULL if it isn't there
static inline const char *compat_info_file(const uint8_t *rom, size_t size, size_t *out) {
    if (size < 0x50 || ci_u64(rom) != 0x50) return NULL;
    const uint64_t files = ci_u64(rom + 0x38), files_size = ci_u64(rom + 0x40), data = ci_u64(rom + 0x48);
    if (files > size || files_size > size - files || data > size) return NULL;
    const size_t want = sizeof COMPAT_INFO_NAME - 1;
    for (uint64_t at = 0; at + 0x20 <= files_size;) {
        const uint8_t *f = rom + files + at;
        const uint64_t from = ci_u64(f + 8), len = ci_u64(f + 16);
        const uint32_t name = (uint32_t)(ci_u64(f + 24) >> 32);
        if (name > files_size - at - 0x20) return NULL;
        if (name == want && !memcmp(f + 0x20, COMPAT_INFO_NAME, want)) {
            if (from > size - data || len > size - data - from) return NULL;
            *out = (size_t)len;
            return (const char *)rom + data + from;
        }
        at += 0x20 + (((uint64_t)name + 3) & ~3ull);
    }
    return NULL;
}
