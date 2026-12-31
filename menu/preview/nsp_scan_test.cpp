// SPDX-License-Identifier: GPL-2.0-or-later
// How NSP and XCI files are found and told apart, on a PC: the library (source/library.cpp) and what reads each file's content metas
// (source/extract.cpp's Contents) on a pretend card of tools/make_nsp_card.py's. `make nspscantest` builds it all and runs it.

#include <cstring>
#include <map>
#include <filesystem>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "extract.h"
#include "library.h"

// (the 32-bit module the menu has built in: not asked for here)
extern "C" const unsigned char kRom32Nso[1] = {}, kRom32NsoEnd[1] = {};

namespace {
int g_checks = 0, g_failed = 0, g_reads = 0;
std::string g_keys;
void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what.c_str());
    }
}

bool Read(const std::string& path, std::vector<Flow::Content>& out, std::string& error) {
    ++g_reads;
    std::vector<Extract::Held> held;
    if (!Extract::Contents(path, g_keys, held, error)) {
        return false;
    }
    for (const Extract::Held& h : held) {
        out.push_back({h.title, h.version, h.kind});
    }
    return true;
}

struct Want {
    const char *path, *id, *title, *update;
    int dlc;
    std::size_t parts;
    bool starts;
    long long version; // (its update's)
    const char* update_folder = "";
    const char* addon_folder = "";
};
const Want kWanted[] = {
    {"Plain/one.nsp", "0100000000010000", "one", "Plain/a new.nsp", 2, 1, true, 131072},
    {"Folders/Base/game.nsp", "0100000000020000", "Folders", "Folders/Update/x.nsp", 2, 1, true, 65536},
    {"Whole/All.nsp", "0100000000030000", "All", "", 1, 1, true, 65536},
    {"Named/Game [0100000000040000].nsp", "0100000000040000", "Named", "Named/Game update [0100000000040000].nsp", 0, 1, true, 65536},
    {"Parts/G.nsp.001", "0100000000050000", "G", "Parts/U.nsp.00", 0, 2, true, 65536},
    {"Big 1.0 [0100000000060000].nsp", "0100000000060000", "Big 1.0", "", 0, 2, true, -1},
    {"Stray/S.nsp", "0100000000070000", "S", "", 0, 1, true, -1},
    {"Mod/M.nsp", "0100000000080000", "M", "", 0, 1, true, -1},
    {"Card/dump.xci", "0100000000090000", "dump", "Card/u.nsp", 0, 1, true, 65536},
    {"Collection/G.nsp", "01000000001b0000", "G", "Collection/U.nsp", 0, 1, true, 65536},
    {"Alone/u.nsp", "01000000000a0800", "u", "", 0, 1, false, -1},
    {"Alone/a.nsp", "01000000000a1001", "a", "", 0, 1, false, -1},
    {"Unpacked (01000000000B0000)", "01000000000b0000", "Unpacked", "", 0, 0, true, -1},
    {"Loose Game/game", "01000000000c0000", "Loose Game", "", 0, 0, true, -1, "Loose Game/[01000000000C0800]"},
    {"Image Game/base", "01000000000d0000", "Its own", "", 0, 0, true, -1, "Image Game/update 1"},
    {"Code Game/Game", "01000000000e0000", "Code Game", "", 0, 0, true, -1, "Code Game/Update"},
    {"No Game/Update", "", "Update", "", 0, 0, false, -1},
    {"Two/One [01000000000F0000]", "01000000000f0000", "One", "", 0, 0, true, -1},
    {"Two/Two [0100000000100000]", "0100000000100000", "Two", "", 0, 0, true, -1},
    {"Packed/Party.nsp", "0100000000120000", "Party", "", 0, 1, true, -1},
    {"Packed/Party update.nsz", "0100000000120800", "Party update", "", 0, 1, false, -1},
    {"Kept NSP [0100000000130000]/base/x.nsp", "0100000000130000", "Kept NSP", "Kept NSP [0100000000130000]/updates/2.nsp", 2, 1, true, 131072},
    {"Kept Loose [0100000000140000]/base", "0100000000140000", "Kept Loose", "", 2, 0, true, -1, "Kept Loose [0100000000140000]/updates",
     "Kept Loose [0100000000140000]/dlc"},
    {"Kept Bare [0100000000150000]/base", "0100000000150000", "Kept Bare", "", 0, 0, true, -1, "Kept Bare [0100000000150000]/updates/1.1"},
    {"Kept Unread [0100000000160000]/base/x.nsp", "0100000000160000", "Kept Unread", "Kept Unread [0100000000160000]/updates/x [0100000000160000].nsp",
     1, 1, true, -1},
    {"Kept Mixed [0100000000170000]/base", "0100000000170000", "Kept Mixed", "", 0, 0, true, -1},
    {"Kept Mixed [0100000000170000]/updates/x.nsp", "0100000000170800", "x", "", 0, 1, false, -1},
    {"LooseById_v1.1.0/base", "0100000000180000", "LooseById", "", 2, 0, true, -1, "LooseById_v1.1.0/updates", "LooseById_v1.1.0/dlc"},
    {"Loose By Number v2.0/base", "0100000000190000", "Loose By Number", "", 2, 0, true, -1, "Loose By Number v2.0/updates", "Loose By Number v2.0/dlc"},
    {"Loose ROM/base", "01000000001a0000", "Loose ROM", "", 1, 0, true, -1, "Loose ROM/updates", "Loose ROM/dlc"},
    {"Whole Update", "0100000000110000", "Whole Update", "", 0, 0, true, -1},
};

void Compare(const std::vector<Flow::Game>& games, const char* when) {
    const std::string dir = std::string{Flow::kDefaultGames} + "/";
    Check(games.size() == std::size(kWanted), std::to_string(games.size()) + " listed, " + std::to_string(std::size(kWanted)) + " expected (" + when + ")");
    for (const Flow::Game& g : games) {
        Check(std::any_of(std::begin(kWanted), std::end(kWanted), [&](const Want& w) { return g.path == dir + w.path; }), g.path + " isn't expected");
    }
    for (const Want& w : kWanted) {
        const std::string at = std::string{w.path} + " (" + when + ")";
        const auto it = std::find_if(games.begin(), games.end(), [&](const Flow::Game& g) { return g.path == dir + w.path; });
        Check(it != games.end(), at + " is listed");
        if (it == games.end()) {
            continue;
        }
        Check(it->id == w.id, at + " id " + it->id);
        Check(it->title == w.title, at + " title \"" + it->title + "\"");
        Check(it->update == (*w.update ? dir + w.update : std::string{}), at + " update " + it->update);
        Check(it->update_folder == (*w.update_folder ? dir + w.update_folder : std::string{}), at + " update's folder " + it->update_folder);
        Check(it->addon_folder == (*w.addon_folder ? dir + w.addon_folder : std::string{}), at + " DLC's folder " + it->addon_folder);
        Check(it->form != Flow::Game::Form::Folder || it->loader_folder == w.starts, at + " the game loader runs it");
        Check(it->addons == w.dlc, at + " DLC " + std::to_string(it->addons));
        Check(it->parts.size() == w.parts, at + " parts " + std::to_string(it->parts.size()));
        Check(it->error.empty() == w.starts, at + " error \"" + it->error + "\"");
        Check(it->update_number == w.version, at + " update's version " + std::to_string(it->update_number));
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return std::printf("nsp_scan_test <card folder>\n"), 1;
    }
    Flow::SetCardRoot(argv[1]);
    // Keys that aren't this card's first: nothing is told of the files, all of them are listed. Then the right ones: read again.
    g_keys = Flow::OnCard("/switch/wrong.keys");
    Flow::SetContentReader(Read, "wrong");
    std::vector<Flow::Game> games = Flow::ScanGames(Flow::kDefaultGames);
    const auto blind = std::find_if(games.begin(), games.end(), [](const Flow::Game& g) { return g.file == "one.nsp"; });
    Check(blind != games.end() && blind->id.empty() && blind->note.find("prod.keys") != std::string::npos, "with wrong keys, why it isn't read is said");
    g_keys = Flow::OnCard("/switch/prod.keys");
    Flow::SetContentReader(Read, "right");
    games = Flow::ScanGames(Flow::kDefaultGames);
    Compare(games, "first look");
    g_reads = 0;
    Compare(Flow::ScanGames(Flow::kDefaultGames), "from the cache");
    Check(g_reads == 0, std::to_string(g_reads) + " files read again");

    // What the game loader is told of (loader/tests/nsp_beside_test.c goes on from these files)
    for (const Flow::Game& g : games) {
        Check(Flow::WriteBeside(g), g.path + " told to the loader");
        Check(Flow::Exists(g.Folder() + "/beside.txt") == (!g.update.empty() || !g.addon_files.empty() || !g.update_folder.empty() || !g.addon_folder.empty()), g.path + " beside.txt");
    }
    Check(Flow::NewerUpdate("/a/G v65536.nsp", "/a/G v131072.nsp") && !Flow::NewerUpdate("/a/G [v131072].nsp", "/a/G [v65536].nsp"),
          "versions in names are numbers");
    // A collection unpacked with its update: the update's program of the same number as the game's largest, not the update's largest
    {
        const std::string at = Flow::OnCard(std::string{Flow::kDefaultGames} + "/Collection/");
        const std::string into = Flow::OnCard("/collection");
        std::string error;
        Check(Extract::StartNsp(at + "G.nsp", at + "U.nsp", g_keys, into, 0, error), "a collection is unpacked: " + error);
        while (!Extract::Look().finished) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        Check(Extract::Look().error.empty(), "a collection is unpacked: " + Extract::Look().error);
        Extract::Clear();
        std::ifstream info{into + "/info.txt"};
        const std::string text{std::istreambuf_iterator<char>{info}, {}};
        Check(text.find("title_id=01000000001b0003") != std::string::npos, "a collection's update is of the game's program: " + text);
        std::ifstream main{into + "/exefs/main", std::ios::binary | std::ios::ate};
        Check(main && main.tellg() == 0x1000, "a collection's code is its update's");
    }
    // Loose files joined into one romfs.bin: each found in it by the console's own tables, byte for byte, then the loose ones deleted
    {
        namespace fs = std::filesystem;
        const std::string at = Flow::OnCard("/loose game");
        fs::remove_all(at);
        fs::create_directories(at + "/romfs/a/b");
        fs::create_directories(at + "/romfs/control");
        std::map<std::string, std::string> want;
        for (int k = 0; k < 300; ++k) {
            want[(k % 3 ? k % 3 == 1 ? "a/" : "a/b/" : "") + std::string{"f"} + std::to_string(k) + ".bin"] =
                std::string(static_cast<std::size_t>(k == 7 ? 9 << 20 : k * 37 % 5000), static_cast<char>(k));
        }
        want["control/control.nacp"] = "nacp";
        const auto put = [&](const std::string& name, const std::string& data) { std::ofstream{at + "/romfs/" + name, std::ios::binary} << data; };
        for (const auto& [name, data] : want) {
            put(name, data);
        }
        put("a/.listing", "not the game's");
        const auto wait = [&] {
            while (!Extract::Look().finished) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const std::string said = Extract::Look().error;
            Extract::Clear();
            return said;
        };
        std::string error;
        Check(Extract::StartDeleteLoose({at}, error) && !wait().empty() && fs::exists(at + "/romfs/f0.bin"), "with no romfs.bin, nothing is deleted");
        Extract::SetRomfsAlwaysInParts(false);
        Check(Extract::StartJoin({at}, error), "loose files are joined: " + error);
        error = wait();
        Check(error.empty(), "loose files are joined: " + error);
        std::ifstream in{at + "/romfs.bin", std::ios::binary};
        const std::string rom{std::istreambuf_iterator<char>{in}, {}};
        const auto r32 = [&](std::size_t o) { std::uint32_t v = ~0u; if (o + 4 <= rom.size()) std::memcpy(&v, rom.data() + o, 4); return v; };
        const auto hash = [](std::uint32_t h, const std::string& n) {
            h ^= 123456789u;
            for (const char c : n) h = ((h >> 5) | (h << 27)) ^ static_cast<unsigned char>(c);
            return h;
        };
        const auto find = [&](int table, std::uint32_t parent, const std::string& name) { // (table 0: folders, 2: files)
            const std::uint32_t buckets = r32(8 + 16 * table), n = r32(16 + 16 * table) / 4, entries = r32(24 + 16 * table);
            const std::uint32_t name_at = table ? 0x20 : 0x18;
            for (std::uint32_t e = r32(buckets + 4 * (hash(parent, name) % n)); e != ~0u; e = r32(entries + e + name_at - 8)) {
                if (r32(entries + e) == parent && rom.compare(entries + e + name_at, r32(entries + e + name_at - 4), name) == 0) return e;
            }
            return ~0u;
        };
        int same = 0;
        for (const auto& [name, data] : want) {
            std::uint32_t dir = 0;
            std::size_t from = 0;
            for (std::size_t slash; (slash = name.find('/', from)) != std::string::npos && dir != ~0u; from = slash + 1) {
                dir = find(0, dir, name.substr(from, slash - from));
            }
            const std::uint32_t e = dir == ~0u ? ~0u : find(2, dir, name.substr(from));
            const std::size_t entry = r32(0x38) + static_cast<std::size_t>(e);
            same += e != ~0u && r32(entry + 16) == data.size() && rom.compare(0x200 + r32(entry + 8), data.size(), data) == 0;
        }
        Check(rom.size() > 0x200 && same == static_cast<int>(want.size()), std::to_string(same) + " of the loose files are in romfs.bin");
        Check(rom.find(".listing") == std::string::npos && !fs::exists(at + "/.romfs.bin.joining"), "nothing else is");
        Check(fs::exists(at + "/romfs/f0.bin"), "the loose files are left until they are to be deleted");
        fs::resize_file(at + "/romfs.bin", rom.size() - 1);
        Check(Extract::StartDeleteLoose({at}, error) && !wait().empty() && fs::exists(at + "/romfs/f0.bin"), "with a romfs.bin cut short, nothing is deleted");
        fs::remove(at + "/romfs.bin");
        Extract::SetRomfsAlwaysInParts(true);
        Check(Extract::StartJoin({at}, error) && wait().empty() && fs::exists(at + "/romfs.bin/00"), "joined, in parts");
        Extract::SetRomfsAlwaysInParts(false);
        Check(Extract::StartDeleteLoose({at}, error), "the loose files are deleted: " + error);
        while (!Extract::Look().finished) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        // (300 of the game's and the .listing; the control data was moved out first)
        Check(Extract::Look().total == 301 && Extract::Look().done == 301, std::to_string(Extract::Look().done) + " files are counted as they are deleted");
        Check(wait().empty() && !fs::exists(at + "/romfs") && fs::exists(at + "/control/control.nacp"),
              "the loose files are deleted, the control data kept");
        fs::remove_all(at);
    }
    // An unpacked game, its update and its add-on content made into one NUP file: read as the library and the unpacker read one, and
    // (tools/nup_compress_lz4b.py --verify-only, on the file this leaves) by another program's reader and sums
    {
        namespace fs = std::filesystem;
        const std::string games_at = "/nup games", home = games_at + "/Made Game_v1.2.0";
        const std::string at = Flow::OnCard(home), into = Flow::OnCard(games_at + "/Made Game.nup");
        const auto wait = [&] {
            while (!Extract::Look().finished) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const std::string said = Extract::Look().error;
            Extract::Clear();
            return said;
        };
        const auto put = [](const std::string& path, const std::string& data) {
            fs::create_directories(fs::path{path}.parent_path());
            std::ofstream{path, std::ios::binary} << data;
        };
        const auto get = [](const std::string& path) {
            std::ifstream in{path, std::ios::binary};
            return std::string{std::istreambuf_iterator<char>{in}, {}};
        };
        std::string npdm(0x400, '\0'); // (META, and an ACI0 with the title id)
        npdm.replace(0, 4, "META");
        npdm[0x0C] = 1, npdm[0x71] = 1; // (64-bit; the ACI0 at 0x100)
        npdm.replace(0x100, 4, "ACI0");
        const std::uint64_t title = 0x01000000001c0000ull;
        std::memcpy(npdm.data() + 0x110, &title, 8);
        using Extract::NupPack;
        // (from loose files, then the same from a romfs.bin, in parts; each way of compressing)
        for (const auto& [image, pack] : {std::pair{false, NupPack::None}, {true, NupPack::None}, {false, NupPack::Fast}, {true, NupPack::Small}}) {
            fs::remove_all(Flow::OnCard(games_at));
            std::map<std::string, std::string> want; // (romfs of the game, the update's laid over it)
            put(at + "/base/exefs/main", "old program");
            put(at + "/base/exefs/main.npdm", npdm);
            put(at + "/base/exefs/subsdk0", "gone in the update");
            for (int k = 0; k < 200; ++k) {
                const std::string name = (k % 4 ? k % 4 == 1 ? "a/" : "a/b c/" : "") + std::string{"f"} + std::to_string(k) + ".bin";
                want[name] = std::string(static_cast<std::size_t>(k == 9 ? 9 << 20 : k * 53 % 6000), static_cast<char>(k + 1));
                put(at + "/base/romfs/" + name, want[name]);
            }
            // (over 16 MB: one that shrinks, and one that doesn't)
            for (const char* name : {"big text.bin", "a/big noise.bin"}) {
                std::string& data = want[name];
                std::uint32_t seed = 1;
                for (data.resize((20 << 20) + 123); char& ch : data) {
                    seed = seed * 1664525u + 1013904223u;
                    ch = static_cast<char>(name[0] == 'b' ? 'a' + (seed >> 24) % 5 : seed >> 24);
                }
                put(at + "/base/romfs/" + name, data);
            }
            put(at + "/base/romfs/a/.listing", "not the game's");
            put(at + "/updates/131072/exefs/main", "new program");
            put(at + "/updates/131072/exefs/sdk", "sdk");
            put(at + "/updates/131072/exefs/main.stub", "not the game's");
            for (const char* name : {"f0.bin", "a/f5.bin", "a/new/n.bin"}) {
                put(at + "/updates/131072/romfs/" + name, want[name] = std::string{"updated "} + name);
            }
            put(at + (image ? "/dlc/01000000001c1003/65536/romfs/d.bin" : "/dlc/01000000001c1003/romfs/d.bin"), "add-on 3");
            if (image) { // (an older version of it beside)
                put(at + "/dlc/01000000001c1003/0/romfs/old.bin", "add-on 3, older");
            }
            put(at + "/dlc/7/romfs/x/e.bin", "add-on 7");
            std::string error;
            if (image) {
                Check(Extract::StartJoin({at + "/base", at + "/updates/131072", at + "/dlc/7"}, error) && wait().empty(), "joined first");
                Check(Extract::StartDeleteLoose({at + "/base", at + "/updates/131072", at + "/dlc/7"}, error) && wait().empty(), "and no loose files left");
            }
            const std::string kind = std::string{image ? " (romfs.bin" : " (loose files"} + (pack == NupPack::None ? ")" : pack == NupPack::Fast ? ", LZ4)" : ", Zstandard)");
            std::vector<Flow::Game> found = Flow::ScanGames(games_at);
            Check(found.size() == 1 && found[0].form == Flow::Game::Form::Folder && !found[0].update_folder.empty() && found[0].title_id == title,
                  "the unpacked game is listed" + kind + [&] { std::string l; for (const auto& g : found) l += "\n   " + g.path + " " + g.id + " " + g.update_folder + " " + g.error; return l; }());
            if (found.size() != 1) {
                break;
            }
            Extract::FolderSource from;
            from.title_id = title;
            from.title = "Made Game";
            from.publisher = "Nobody";
            from.version = "1.2.0";
            from.base = at + "/base";
            from.update = at + "/updates/131072";
            Check(Flow::FolderAddons(found[0], from.addons) && from.addons.size() == 2, "its add-on content is found" + kind);
            for (auto& addon : from.addons) {
                addon.second = Flow::OnCard(addon.second);
            }
            from.levels = Flow::FolderLevels(found[0], games_at);
            Check(from.levels == 2, "two folders are the game's own" + kind);
            Extract::SetRomfsAlwaysInParts(image);
            Check(Extract::StartMakeNup(from, into, pack, error), "a NUP is made: " + error + kind);
            error = wait();
            Extract::SetRomfsAlwaysInParts(false);
            Check(error.empty() && fs::is_directory(into) == image, "a NUP is made: " + error + kind);
            Check(!fs::exists(Flow::OnCard(games_at + "/.Made Game.nup.making")), "nothing unfinished is left" + kind);
            found = Flow::ScanGames(games_at);
            Check(found.size() == 1 && found[0].dups.size() == 1 && found[0].dups[0].form == Flow::Game::Form::Nup &&
                      found[0].dups[0].title == "Made Game" && found[0].dups[0].version == "1.2.0" && found[0].dups[0].note.find("2 DLC") == 0,
                  "the library lists it with its folder" + kind);
            const std::string packing = found[0].dups.empty() ? "" : found[0].dups[0].note;
            Check(pack == NupPack::None ? packing == "2 DLCs, not compressed"
                                        : packing.find(pack == NupPack::Fast ? "compressed (LZ4), " : "compressed (Zstandard") != std::string::npos,
                  "how it is compressed: " + packing + kind);
            // unpacked again: byte for byte
            const std::vector<Nup::Part> parts = Nup::PartsOf(image ? into + "/00" : into);
            const std::string back = Flow::OnCard("/nup back");
            fs::remove_all(back);
            Check(Extract::StartNup(parts, back, error), "it is unpacked: " + error + kind);
            error = wait();
            Check(error.empty(), "it is unpacked: " + error + kind);
            Check(get(back + "/exefs/main") == "new program" && get(back + "/exefs/sdk") == "sdk" && get(back + "/exefs/main.npdm") == npdm &&
                      !fs::exists(back + "/exefs/subsdk0"), "its program is the update's" + kind);
            const std::string rom = get(back + "/romfs.bin");
            int same = 0;
            for (const auto& [name, data] : want) {
                same += data.empty() || rom.find(data) != std::string::npos;
            }
            Check(same == static_cast<int>(want.size()) && rom.find(".listing") == std::string::npos, std::to_string(same) + " files are the game's" + kind);
            fs::remove_all(back);
            const fs::path made = Flow::OnCard(pack == NupPack::None ? image ? "/made-parts.nup" : "/made.nup" : pack == NupPack::Fast ? "/made-lz4.nup" : "/made-zstd.nup");
            fs::copy_file(parts[0].path, made, fs::copy_options::overwrite_existing);
            Check(pack == NupPack::None ? fs::file_size(made) > (49u << 20) : fs::file_size(made) < (36u << 20), std::to_string(fs::file_size(made)) + " bytes" + kind);
            // the folder deleted: not while a file of it isn't in the NUP; then what is the game's, and nothing else
            put(at + "/base/exefs/subsdk1", "one more");
            put(at + "/updates/131072/exefs/subsdk1", "one more");
            Check(Extract::StartDeleteFolder(from, parts[0].path, error) && !wait().empty() && fs::exists(at + "/base/exefs/main") &&
                      fs::exists(at + "/dlc/7"), "a folder the NUP doesn't have all of is left" + kind);
            fs::remove(at + "/updates/131072/exefs/subsdk1");
            if (image) {
                put(at + "/notes.txt", "the user's");
            }
            Check(Extract::StartDeleteFolder(from, parts[0].path, error), "the folder is deleted" + kind);
            error = wait();
            Check(error.empty() && fs::exists(at) == image && !fs::exists(at + "/base") && !fs::exists(at + "/updates") &&
                      fs::exists(at + "/dlc") == image && !fs::exists(at + "/dlc/01000000001c1003/65536"), // (an older DLC, not in the NUP, is left)
                  "the folder is deleted: " + error + kind);
            fs::remove(at + "/notes.txt");
            found = Flow::ScanGames(games_at);
            Check(found.size() == 1 && found[0].form == Flow::Game::Form::Nup, "the NUP is the game now" + kind);
        }
        fs::remove_all(Flow::OnCard(games_at));
        // straight from an NSP and its update, as from a game card: the same program and files as unpacked
        std::string error;
        for (const auto& [name, pack] : {std::pair{"plain", NupPack::None}, {"plain", NupPack::Fast}, {"packed", NupPack::None}, {"packed", NupPack::Small}}) {
            const std::string src = Flow::OnCard("/direct/") + name + ".nsp";
            const std::string nup = Flow::OnCard("/direct.nup"), one = Flow::OnCard("/direct one"), two = Flow::OnCard("/direct two");
            for (const std::string& path : {nup, one, two}) {
                fs::remove_all(path);
            }
            Check(Extract::StartNsp(src, "", g_keys, one, 0, error) && wait().empty(), "an NSP is unpacked");
            Check(Extract::StartNspNup(src, "", g_keys, nup, 0, pack, error), "an NSP is made a NUP: " + error);
            error = wait();
            Check(error.empty(), "an NSP is made a NUP: " + error);
            Check(Extract::StartNup(Nup::PartsOf(nup), two, error) && wait().empty(), "and that unpacked");
            for (const char* file : {"/exefs/main", "/exefs/main.npdm"}) {
                Check(!get(one + file).empty() && get(one + file) == get(two + file), std::string{file} + " is the NSP's");
            }
            // (each image as its own tables have it: the same file, whole)
            const std::string a = get(one + "/romfs.bin"), b = get(two + "/romfs.bin");
            std::uint64_t size = 0;
            const std::size_t at = a.find("line 0 of a file"), there = b.find("line 0 of a file"), end = a.find("the end");
            size = end == std::string::npos ? 0 : end + 7 - at;
            Check(size > 500000 && there != std::string::npos && a.compare(at, size, b, there, size) == 0, std::string{name} + ": the file is the NSP's");
            Check(pack == NupPack::None ? fs::file_size(nup) > size : fs::file_size(nup) < size / 2, std::string{name} + ": " + std::to_string(fs::file_size(nup)) + " bytes");
        }
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
