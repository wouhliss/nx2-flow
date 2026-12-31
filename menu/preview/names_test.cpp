// SPDX-License-Identifier: GPL-2.0-or-later

// The names and icons of games whose files may not have them, on a pretend card laid out as a player's was (2026-12-31):
// unpacked games as "Game_v1.1.1/base" and "updates/<number>", and NUP files with no control data.
// The network is this file's: what is asked of it is noted, and answered with a picture.
//
//   names_test <an empty folder for the card> <a square JPEG> <a JPEG that isn't square>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "covers.h"
#include "library.h"
#include "platform.h"

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

static std::vector<std::string> g_asked;
static Bytes g_answer; // (empty: the site has none)
static int g_failed = 0;

static void Check(bool held, const std::string& what) {
    std::printf("%s %s\n", held ? "ok    " : "FAILED", what.c_str());
    g_failed += !held;
}
static Bytes FileOf(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes{std::istreambuf_iterator<char>(f), {}};
}
static void Put(const fs::path& path, const Bytes& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

static bool Icon(const std::string& url) { return url.find("api.nlib.cc") != std::string::npos || url.find("img-eshop") != std::string::npos; }

namespace Platform {
bool HasNetwork() { return true; }
bool Download(const std::string& url, const std::string& to, std::string&) {
    g_asked.push_back(url);
    if (!Icon(url) || g_answer.empty()) {
        return false;
    }
    Put(to, g_answer);
    return true;
}
bool Download(const std::string&, const std::string&, std::string&, const std::string&) { return false; }
} // namespace Platform

static void Le(Bytes& to, std::size_t at, std::uint64_t v, int n) {
    for (int k = 0; k < n; ++k) {
        to[at + k] = static_cast<std::uint8_t>(v >> (8 * k));
    }
}
static Bytes Npdm(std::uint64_t id) {
    Bytes b(0x100);
    std::memcpy(b.data(), "META", 4);
    b[0x0C] = 7; // (64-bit)
    Le(b, 0x70, 0x80, 4);
    std::memcpy(b.data() + 0x80, "ACI0", 4);
    Le(b, 0x90, id, 8);
    return b;
}
static Bytes Nacp(const std::string& title) {
    Bytes b(0x4000);
    std::memcpy(b.data(), title.data(), title.size());
    std::memcpy(b.data() + 0x200, "Its Maker", 9);
    std::memcpy(b.data() + 0x3060, "2.0.0", 5);
    return b;
}
/// A NUP of one package: its facts, by number (0 NPDM, 1 NACP, 2 icon, 4 title).
static Bytes NupOf(std::uint64_t id, const std::vector<std::pair<int, Bytes>>& facts) {
    Bytes meta;
    for (const auto& [kind, v] : facts) {
        const std::size_t at = meta.size();
        meta.resize(at + 8);
        Le(meta, at, static_cast<std::uint64_t>(kind), 2);
        Le(meta, at + 4, v.size(), 4);
        meta.insert(meta.end(), v.begin(), v.end());
    }
    Bytes b(0xF0);
    std::memcpy(b.data(), "NUP\x01", 4);
    Le(b, 8, 0x80, 8), Le(b, 16, 0x70, 8), Le(b, 0x48, 1, 4);
    std::memcpy(b.data() + 0x80, "TOC\x01", 4);
    Le(b, 0xB0, id, 8), Le(b, 0xD0, 0xF0, 8), Le(b, 0xD8, meta.size(), 4);
    b.insert(b.end(), meta.begin(), meta.end());
    return b;
}
/// The same with files in its table of contents, kept as they are.
static Bytes NupWithFiles(std::uint64_t id, const std::vector<std::pair<std::string, Bytes>>& files) {
    Bytes b = NupOf(id, {{0, Npdm(id)}});
    const std::uint64_t meta_at = 0xF0;
    Bytes data(b.begin() + meta_at, b.end());
    Bytes toc(b.begin() + 0x80, b.begin() + 0xF0);
    std::string pool;
    const std::size_t entries = toc.size();
    toc.resize(entries + 0x50 * files.size());
    std::vector<std::uint64_t> places;
    for (std::size_t k = 0; k < files.size(); ++k) {
        const std::size_t e = entries + 0x50 * k;
        Le(toc, e, pool.size(), 4), Le(toc, e + 4, files[k].first.size(), 4);
        Le(toc, e + 8, files[k].second.size(), 8), Le(toc, e + 0x18, files[k].second.size(), 8);
        pool += files[k].first;
        places.push_back(data.size());
        data.insert(data.end(), files[k].second.begin(), files[k].second.end());
    }
    Le(toc, 0x10, files.size(), 8), Le(toc, 0x18, toc.size(), 8), Le(toc, 0x20, pool.size(), 8);
    toc.insert(toc.end(), pool.begin(), pool.end());
    const std::uint64_t data_at = 0x80 + toc.size();
    Le(toc, 0x50, data_at, 8);
    for (std::size_t k = 0; k < files.size(); ++k) {
        Le(toc, entries + 0x50 * k + 0x10, data_at + places[k], 8);
    }
    b.resize(0x80);
    Le(b, 16, toc.size(), 8);
    b.insert(b.end(), toc.begin(), toc.end());
    b.insert(b.end(), data.begin(), data.end());
    return b;
}
static Bytes Str(const std::string& s) { return {s.begin(), s.end()}; }

static Flow::Game* Find(std::vector<Flow::Game>& games, const char* id) {
    for (Flow::Game& g : games) {
        if (g.id == id) {
            return &g;
        }
    }
    return nullptr;
}
static void Named(std::vector<Flow::Game>& games, const char* id, const std::string& title) {
    const Flow::Game* g = Find(games, id);
    Check(g && g->title == title, std::string{id} + " is \"" + title + "\": \"" + (g ? g->title : "(not listed)") + "\"");
}
static void Fetch(const std::vector<Flow::Game>& games) {
    g_asked.clear();
    Covers::StartDownload(games);
    while (Covers::Downloading()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }
    const fs::path card = argv[1], at = card / "nx2-flow/games";
    const Bytes square = FileOf(argv[2]), wide = FileOf(argv[3]);
    Flow::SetCardRoot(card.string());
    const auto folder = [&](const std::string& path, std::uint64_t id) {
        Put(at / path / "exefs/main", {1});
        Put(at / path / "exefs/main.npdm", Npdm(id));
        fs::create_directories(at / path / "romfs");
    };
    folder("DKB ROM/base", 0x040074A01BF12000), folder("DKB ROM/updates/458752", 0x040074A01BF12000);
    folder("MarioTennisFever_v1.1.1/base", 0x0400D4201C6EA000), folder("MarioTennisFever_v1.1.1/updates/327680", 0x0400D4201C6EA000);
    folder("Mine_v1.0/base", 0x0400FFFFFFFF1000), folder("Mine_v1.0/updates/65536", 0x0400FFFFFFFF1000);
    folder("Theirs_v1.0/base", 0x0400FFFFFFFF3000), folder("Theirs_v1.0/updates/65536", 0x0400FFFFFFFF3000);
    Put(at / "Theirs_v1.0/updates/65536/control/control.nacp", Nacp("Named By Its Update"));
    Put(at / "Theirs_v1.0/updates/65536/control/icon_AmericanEnglish.dat", square);
    folder("Beside_v1.0/base", 0x0400FFFFFFFF5000), folder("Beside_v1.0/updates/65536", 0x0400FFFFFFFF5000);
    Put(at / "Beside_v1.0/control/control.nacp", Nacp("Named Beside It")), Put(at / "Beside_v1.0/control/icon_AmericanEnglish.dat", square);
    folder("Deep_v1.0/base", 0x0400FFFFFFFF7000);
    Put(at / "Deep_v1.0/base/control/section0/romfs/control.nacp", Nacp("Named Deeper")), Put(at / "Deep_v1.0/base/control/section0/romfs/icon_Japanese.dat", square);
    Put(at / "filed.nup", NupWithFiles(0x0400FFFFFFFF9000, {{"other.bin", {1, 2, 3}}, {"control.nacp", Nacp("Named By Its Files")}, {"icon_Japanese.dat", square}}));
    Put(at / "Pokemon Pokopia [0400A3A01EE4C000].nup", NupOf(0x0400A3A01EE4C000, {{0, Npdm(0x0400A3A01EE4C000)}}));
    Put(at / "Yoshi [0400245021D2C000].nup",
        NupOf(0x0400245021D2C000, {{0, Npdm(0x0400245021D2C000)}, {4, Str("Yoshi and the Mysterious Book [0400245021D2C000]")}}));
    Put(at / "wonder.nup", NupOf(0x010015100B514000, {{0, Npdm(0x010015100B514000)}}));
    Put(at / "kirby.nup", NupOf(0x04004D300C5AE001, {{0, Npdm(0x04004D300C5AE001)}}));
    Put(at / "own.nup", NupOf(0x0400D4201C6EB000, {{0, Npdm(0x0400D4201C6EB000)}, {1, Nacp("What It Says")}, {2, square}, {4, Str("own [file]")}}));
    // (what an earlier version kept of one of them: its file's name)
    Put(card / "nx2-flow/cache/library.txt", Str("/nx2-flow/games/wonder.nup\t1\t1\t010015100b514000\twonder\t\t\t\t\n"));

    std::vector<Flow::Game> games;
    for (const char* look : {"first look", "from what was kept"}) {
        std::printf("-- %s\n", look);
        games = Flow::ScanGames(Flow::kDefaultGames);
        Check(games.size() == 12, "12 games: " + std::to_string(games.size()));
        Named(games, "040074a01bf12000", "Donkey Kong Bananza");
        Named(games, "0400d4201c6ea000", "Mario Tennis Fever");
        Named(games, "0400ffffffff1000", "Mine");
        Named(games, "0400ffffffff3000", "Named By Its Update");
        Named(games, "0400ffffffff5000", "Named Beside It");
        Named(games, "0400ffffffff7000", "Named Deeper");
        Named(games, "0400ffffffff9000", "Named By Its Files");
        Named(games, "0400a3a01ee4c000", "Pok\u00e9mon Pokopia");
        Named(games, "0400245021d2c000", "Yoshi and the Mysterious Book");
        Named(games, "010015100b514000", "Super Mario Bros. Wonder");
        Named(games, "04004d300c5ae001", "Kirby and the Forgotten Land");
        Named(games, "0400d4201c6eb000", "What It Says");
    }

    std::printf("-- icons\n");
    const auto shown = [&](const char* id) {
        Flow::Game* g = Find(games, id);
        int budget = 1;
        g->icon_tried = false;
        Flow::LoadIcon(*g, budget);
        return !g->icon.empty();
    };
    Check(shown("0400ffffffff3000"), "an update's icon is its game's");
    Check(shown("0400ffffffff5000"), "an icon in a folder beside base/");
    Check(shown("0400ffffffff7000"), "an icon some levels down");
    Check(shown("0400ffffffff9000"), "an icon among a NUP's files");
    Check(!shown("0400a3a01ee4c000"), "a NUP that has none");
    Check(shown("0400d4201c6eb000"), "a NUP file's own icon");
    Check(!shown("040074a01bf12000"), "none before the download, for a game whose files have none");
    g_answer = wide;
    Fetch(games);
    Check(!shown("040074a01bf12000"), "a picture that isn't square isn't kept: " + Covers::Status());
    g_answer = square;
    Fetch(games);
    const Bytes told = FileOf(card / "nx2-flow/cache/icons.txt");
    const std::string said{told.begin(), told.end()};
    std::printf("%s\n", said.c_str());
    Check(said.find("DKB ROM/base (040074a01bf12000)") != std::string::npos && said.find("no file named control.nacp") != std::string::npos &&
              said.find("not downloaded from https://img-eshop") != std::string::npos, "what has no icon is written down");
    int asked = 0;
    bool kirby = false, dk = false;
    for (const std::string& url : g_asked) {
        asked += Icon(url);
        dk = dk || url == "https://img-eshop.cdn.nintendo.net/i/4e338d7047c3cbdac2d8c8d2c20e7b89eec166be24530b65879287d2f84d547f.jpg";
        kirby = kirby || url == "https://api.nlib.cc/nx/01004D300C5AE000/icon/512/512";
    }
    Check(asked == 6, "asked only for the 6 listed ones that have none: " + std::to_string(asked));
    Check(dk, "a Switch 2 game's is asked for where the shop has it");
    Check(kirby, "an edition's is asked for by its game's id");
    Check(shown("040074a01bf12000") && shown("0400a3a01ee4c000"), "shown once downloaded: " + Covers::Status());
    Check(Covers::TakeChanged(), "the shelf is told to look again");
    Fetch(games);
    asked = 0;
    for (const std::string& url : g_asked) {
        asked += Icon(url);
    }
    Check(asked == 0, "not asked for twice");

    std::printf("-- covers\n");
    Flow::Game stars;
    stars.form = Flow::Game::Form::Folder;
    stars.id = "010049900f546003", stars.title_id = 0x010049900F546003;
    Check(!Covers::HasFile(stars), "no cover yet");
    Put(card / "nx2-flow/covers/full/010049900f546000.jpg", wide);
    Covers::Reset();
    int budget = 1;
    Check(Covers::HasFile(stars) && Covers::Get(stars, budget), "a collection's program has the collection's cover");
    Put(card / "nx2-flow/covers/ids.txt", Str("010049900f546000=AVP3A\n"));
    Covers::Reset();
    Check(Covers::CodeFor(stars) == "AVP3A", "and its GameTDB code");
    Put(card / "nx2-flow/covers/full/010049900f546003.jpg", wide), fs::remove(card / "nx2-flow/covers/full/010049900f546000.jpg");
    Covers::Reset();
    Check(Covers::HasFile(stars), "a cover under its own id is still found");
    Covers::Stop();
    std::printf(g_failed ? "%d FAILED\n" : "all held\n", g_failed);
    return g_failed != 0;
}
