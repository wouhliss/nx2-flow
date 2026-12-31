// The fields of a console's error report that go in crash.txt (runtime/erpt_last.h): where the program was, and nothing that tells
// one console from another. The report here is made up.
#include <assert.h>
#include <stdlib.h>
#include "../runtime/erpt_last.h"

static unsigned char b[4096];
static unsigned n;
static void byte(unsigned v) { b[n++] = (unsigned char)v; }
static void text(const char *s) {
    const unsigned len = (unsigned)strlen(s);
    if (len < 32) byte(0xA0 | len);
    else byte(0xD9), byte(len);
    memcpy(b + n, s, len), n += len;
}
static void u64_(unsigned long long v) {
    byte(0xCF);
    for (int k = 56; k >= 0; k -= 8) byte((unsigned)(v >> k) & 255);
}
int main(void) {
    char out[2048];
    byte(0xDE), byte(0), byte(7);
    text("ErrorCode"), text("2168-0002");
    text("SerialNumber"), text("XAW00000000000");
    text("CurrentIPAddress"), text("192.0.2.1");
    text("ProgramId"), text("0x04008E001F098000");
    text("GeneralRegisterAarch64"), byte(0xDC), byte(0), byte(3), u64_(0), u64_(0x94eb123), byte(7);
    text("WirelessAPMacAddress"), byte(0xC4), byte(3), byte(1), byte(2), byte(3);
    text("FaultAddressRegisterAarch64"), u64_(0x18);
    erpt_fields(b, n, out, sizeof out);
    fputs(out, stdout);
    assert(!strncmp(out, "  ProgramId: 0x04008E001F098000\n  GeneralRegisterAarch64: 0 94eb123 7\n  FaultAddressRegisterAarch64: 18\n", 104) && strstr(out, "(7 of the report's 7 fields read, "));
    for (unsigned k = 0; k < n; k++) {  // (cut anywhere, or with a byte wrong: read no further than it goes. Of its own memory, for the sanitizers)
        unsigned char *cut = malloc(k ? k : 1);
        memcpy(cut, b, k);
        erpt_fields(cut, k, out, sizeof out);
        free(cut);
        for (unsigned v = 0; v < 256; v++) {
            unsigned char *c = malloc(n);
            memcpy(c, b, n), c[k] = (unsigned char)v;
            erpt_fields(c, n, out, 64);
            assert(strlen(out) < 64);
            free(c);
        }
    }
    puts("erpt: all held");
    return 0;
}
