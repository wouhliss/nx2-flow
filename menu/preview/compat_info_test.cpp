// The console's list of settings for Switch 1 games (source/lfs/compat_info.h), read from made-up lists.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "lfs/compat_info.h"
static int checks, failed;
#define CHECK(x) (checks++, (x) ? 0 : (failed++, std::printf("line %d: %s\n", __LINE__, #x)))
static CompatWords Find(const std::string& s, std::uint64_t t, std::uint64_t a, long long v, const char** why) {
    std::vector<char> exact(s.begin(), s.end());  // (no byte after the end, for the sanitizer)
    return compat_info_find(exact.data(), exact.size(), t, a, v, why);
}
int main() {
    const std::string list = R"({"version": 3, "x": [1, {"a": null}], "records": [
      {"application_id": "0x0100000000002000", "note": "a \"b\" {", "application_layer_info": {"graphics_config": "0x10", "more": [1,2]}},
      {"application_id": "0x0100000000001000", "target_max_version": 65536, "application_layer_info": {"graphics_config": "0x1", "misc_config": 2}},
      {"application_id": "0x0100000000001000", "target_max_version": 393216, "application_layer_info": {"graphics_config": "0x8000000000000001"}},
      {"application_id": "0x0100000000001003", "target_max_version": null, "application_layer_info": {"audio_config": "16"}},
      {"application_id": "0x0100000000003000", "application_layer_info": null}]})";
    const std::uint64_t app = 0x0100000000001000;
    const char* why;
    CompatWords w = Find(list, app, app, 0, &why);
    CHECK(!why && w.found && w.words[0] == 1 && w.words[3] == 2 && w.limit == 65536);
    w = Find(list, app, app, 65537, &why);
    CHECK(w.found && w.words[0] == 0x8000000000000001ull);
    CHECK(!Find(list, app, app, 393217, &why).found);
    CHECK(Find(list, app, app, -1, &why).limit == 393216);
    w = Find(list, app + 3, app, 393216, &why);  // its own title's record before its collection's
    CHECK(w.id == app + 3 && w.words[2] == 16 && w.limit == UINT64_MAX);
    CHECK(Find(list, app + 1, app, 0, &why).id == app);
    CHECK(Find(list, 0x0100000000002000, 0, 0, &why).words[0] == 0x10);
    w = Find(list, 0x0100000000003000, 0, 0, &why);
    CHECK(w.found && !w.words[0] && !w.words[1] && !w.words[2] && !w.words[3]);
    CHECK(!Find(list, 5, 5, 0, &why).found && !why);
    for (std::size_t n = 0; n < list.size(); n++) CHECK(!Find(list.substr(0, n), app, app, 0, &why).found && why);
    CHECK(!Find("{\"a\": 1}", app, app, 0, &why).found && why);
    // the same in a RomFS image
    std::vector<std::uint8_t> rom(0x50);
    auto put = [&](std::size_t at, std::uint64_t v, int n) { for (int k = 0; k < n; k++) rom[at + k] = std::uint8_t(v >> 8 * k); };
    const std::string name = COMPAT_INFO_NAME;
    rom.resize(0x50 + 0x20 + ((name.size() + 3) & ~std::size_t(3)));
    put(0, 0x50, 8), put(0x38, 0x50, 8), put(0x40, rom.size() - 0x50, 8), put(0x48, rom.size(), 8);
    put(0x50 + 16, list.size(), 8), put(0x50 + 28, name.size(), 4);
    std::copy(name.begin(), name.end(), rom.begin() + 0x70);
    rom.insert(rom.end(), list.begin(), list.end());
    std::size_t n = 0;
    const char* j = compat_info_file(rom.data(), rom.size(), &n);
    CHECK(j && std::string(j, n) == list);
    CHECK(!compat_info_file(rom.data(), rom.size() - 1, &n));
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
