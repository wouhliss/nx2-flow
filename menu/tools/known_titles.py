#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes source/known_titles.h: the names of games (and where their icons are) whose files may not say them.

An unpacked game (exefs/ and romfs/ alone) and a NUP file of the older kind have no control data: nothing in them is the
game's name. Their program's title id is told, so the name is looked up by it. Only Switch 2 games, and Switch games that have a
Switch 2 Edition, come that way; a Switch game's NSP has its control data.

    python3 tools/known_titles.py [US.en.json]     (titledb's list; downloaded, about 100 MB, when it isn't given)
"""
import json
import re
import sys
import urllib.request
from pathlib import Path

SOURCE = "https://raw.githubusercontent.com/blawar/titledb/master/US.en.json"
ICON = re.compile(r"https://img-eshop\.cdn\.nintendo\.net/i/([0-9a-f]{64})\.jpg")
EDITION = re.compile(r"\s*(?:[-\u2013\u2014:]\s*)?\(?Nintendo Switch 2 Edition.*$", re.I | re.S)


def plain(text):
    return " ".join(re.sub("[\u2122\u00ae\u00a9]", "", text or "").split())


def main():
    if len(sys.argv) > 1:
        listed = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    else:
        with urllib.request.urlopen(SOURCE) as answer:
            listed = json.load(answer)
    switch2, switch, editions = {}, {}, set()
    for entry in listed.values():
        title_id, name = (entry.get("id") or "").upper(), plain(entry.get("name"))
        if not re.fullmatch(r"0[14][0-9A-F]{11}000", title_id) or not name or entry.get("isDemo"):
            continue
        publisher = plain(entry.get("publisher"))
        icon = ICON.fullmatch(entry.get("iconUrl") or "")
        icon = icon.group(1) if icon else ""
        if title_id.startswith("04"):
            switch2.setdefault(title_id, (name, publisher, icon))
            continue
        # (its Switch 2 Edition is listed under the same id: the game's own name is the one without it)
        short = EDITION.sub("", name)
        if short != name:
            editions.add(title_id)
        if short and (title_id not in switch or short == name):
            switch[title_id] = (short, publisher, icon)
    rows = {**switch2, **{k: v for k, v in switch.items() if k in editions}}
    text = lambda s: json.dumps(s, ensure_ascii=False)
    out = Path(__file__).resolve().parent.parent / "source" / "known_titles.h"
    lines = "".join(f"    {{0x{k}ull, {text(n)}, {text(p)}, {text(i)}}},\n" for k, (n, p, i) in sorted(rows.items()))
    out.write_text(
        "// Made by tools/known_titles.py from titledb (github.com/blawar/titledb): not edited by hand.\n"
        "// In the order of their ids.\n\n#pragma once\n\n#include <cstdint>\n\n"
        "struct KnownTitleRow {\n    std::uint64_t id;\n    const char* title;\n    const char* publisher;\n    const char* icon; // (https://img-eshop.cdn.nintendo.net/i/<icon>.jpg)\n};\n\n"
        f"inline constexpr KnownTitleRow kKnownTitles[] = {{\n{lines}}};\n", encoding="utf-8")
    print(len(rows), "titles")


main()
