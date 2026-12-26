// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GP2X programs live in folders with their data. These put a folder on the console's memory
// card, and keep what programs change in a folder of its own: the originals aren't touched.
#pragma once
#include "gp2x.h"
#include "zip.h"
#include <filesystem>

namespace gpem {

// What's changed at a place on the card (a folder, ending in /) is kept in a folder outside.
struct Place {
    std::string at;
    std::filesystem::path saves;
    std::string follow = {}; // a folder in it where files that the console deletes are deleted from saves too
};
using Places = std::vector<Place>;

// Puts a program on the card with the folder it's in; or, if that's part of a whole card or a
// pack made to be one, with all of that. If entry isn't empty, program is a zip and that's the
// program in it. Returns where the program is on the card, and where its saves go.
std::string addProgram(Gp2x& g, const std::filesystem::path& program, const std::string& entry, const std::filesystem::path& saves, Places& places);
bool saveChanges(Gp2x& g, const Places& places);
void addLibraries(Gp2x& g, const std::filesystem::path& folder); // GPem's own gp2x/lib
// The instruments that programs play MIDI music with. After the card's filled: they stand aside
// for any that are on it.
void addInstruments(Gp2x& g, const std::filesystem::path& folder);

// The menu: GMenu2X, with links to these programs sorted into its sections. Then start its menu().
struct Found { std::filesystem::path file; std::string entry; }; // as addProgram's
Places addMenu(Gp2x& g, const std::filesystem::path& menu, const std::filesystem::path& saves, const std::vector<Found>& programs);
std::vector<Found> findPrograms(const std::filesystem::path& folder); // in it and its folders, zipped or not
bool isProgram(const std::string& name);

// The parts of those
void addFolder(Gp2x& g, const std::filesystem::path& folder, const std::string& at, bool original, const std::filesystem::path& except = {}, bool deep = true);
void addZip(Gp2x& g, const std::shared_ptr<ZipReader>& z, const std::string& at, const std::string& inside);
// Where on this device to put a file so that it appears at this path on the card.
std::filesystem::path outside(const Places& places, const std::string& path);
void addSaves(Gp2x& g, const Places& places); // what was changed before goes over the originals
bool usualAtTop(std::string name); // of a card
std::filesystem::path packTop(const std::filesystem::path& folder); // of the card or pack this is in, or nothing
std::string cardPath(const std::filesystem::path& relative); // where a file goes on the card
s64 localTime(); // the clock on the wall, as the console keeps it

} // namespace gpem
