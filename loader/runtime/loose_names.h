// The files a computer or a copying program leaves in folders, which are no part of a game's: wget's ".listing" in every folder it
// copied by FTP, a Mac's ".DS_Store" and "._name", Windows's "Thumbs.db" and "desktop.ini". A game that lists a folder of its own
// takes each for one of its files: Nintendo Switch Sports Resort made an item of equipment with an empty name of ".listing",
// couldn't open that item's file (".anna__...") and ended in a data abort at its start (a console's logs, 2026-12-31).
#pragma once
#include <string.h>
static inline int loose_name_foreign(const char *name) {
    return !strcmp(name, ".listing") || !strcmp(name, ".DS_Store") || !strcmp(name, "Thumbs.db") || !strcmp(name, "desktop.ini") ||
           (name[0] == '.' && name[1] == '_');
}
