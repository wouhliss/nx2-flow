// A code generator as a game has one (jit_test.c): built as a shared library and made an NRO by the test.
typedef unsigned long long u64;
typedef struct {
    u64 offset, size;
} Range;
typedef struct {
    Range user_code, user_data, state, code, data;
} Places;
static Places *places;
static void *(*asks)(const char *);
static int value = 7, *value_at = &value;  // (an address to be set)
static int zeros[3000];                    // (its bss)
int plugin_started;
extern int not_there __attribute__((weak));
int *weak_at = &not_there;
__attribute__((visibility("default"))) void start_plugin(void) { plugin_started++; }
u64 nnjitpluginGetVersion(void) { return 1; }
void nnjitpluginResolveBasicSymbols(void *(*with)(const char *)) { asks = with; }
void nnjitpluginConfigure(unsigned *modes) { modes[0] = modes[1] = 0; }
void nnjitpluginOnPrepared(Places *p) { places = p; }
u64 nnjitpluginControl(int *ret, Places *p, u64 command, const void *in, u64 in_size, void *out, u64 out_size) {
    (void)in, (void)in_size, (void)out_size;
    *ret = p == places && command == 0 && plugin_started == 1 && *value_at == 7 && !weak_at && !zeros[2999] ? 0 : -1;
    *(u64 *)out = p->user_code.offset;
    zeros[0]++;
    return 0;
}
// a function that answers with the number asked for, at the place asked for
u64 nnjitpluginGenerateCode(int *ret, Range *code_out, Range *data_out, Places *p, u64 command, const void *in, u64 in_size, const Range *code_in,
                            const Range *data_in, const void *data, u64 data_size, void *out, u64 out_size) {
    (void)in, (void)in_size, (void)data_in;
    void *(*copy)(void *, const void *, unsigned long) = (void *(*)(void *, const void *, unsigned long))asks("memcpy");
    const unsigned char *d = data;
    unsigned char code[6] = {0xB8, d[0], d[1], d[2], d[3], 0xC3};  // (mov eax, number; ret)
    *ret = command == 4 && data_size == 4 && !d[4] && !d[31] && out_size == 4 && !asks("nothing") ? 0 : -1;
    copy((void *)(p->code.offset + code_in->offset), code, sizeof code);
    copy(out, "made", 4);
    code_out->offset = code_in->offset, code_out->size = sizeof code;
    data_out->offset = data_out->size = 0;
    return 0;
}
