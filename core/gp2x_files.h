// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GP2X programs live in folders with their data. These put a folder on the console's memory
// card, and keep what programs change in a folder of its own: the originals aren't touched.
#pragma once
#include "gp2x.h"
#include <filesystem>

namespace gpem {

void addFolder(Gp2x& g, const std::filesystem::path& folder);
// Puts a program on the card with the folder it's in; or, if that's part of a whole card or a
// pack made to be one, with all of that. Returns where the program is on the card.
std::string addProgram(Gp2x& g, const std::filesystem::path& program);
// What the program at this place on the card changed before: goes over the originals
void addSaves(Gp2x& g, const std::filesystem::path& saves, const std::string& program);
void addLibraries(Gp2x& g, const std::filesystem::path& folder); // GPem's own gp2x/lib
bool saveChanges(Gp2x& g, const std::filesystem::path& saves, const std::string& program);
std::string cardPath(const std::filesystem::path& relative); // where a file goes on the card
s64 localTime(); // the clock on the wall, as the console keeps it

} // namespace gpem
