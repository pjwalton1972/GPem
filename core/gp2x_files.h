// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GP2X programs live in folders with their data. These put a folder on the console's memory
// card, and keep what programs change in a folder of its own: the originals aren't touched.
#pragma once
#include "gp2x.h"
#include <filesystem>

namespace gpem {

void addFolder(Gp2x& g, const std::filesystem::path& folder);
void addSaves(Gp2x& g, const std::filesystem::path& saves); // what it changed before: goes over the originals
void addLibraries(Gp2x& g, const std::filesystem::path& folder); // GPem's own gp2x/lib
bool saveChanges(Gp2x& g, const std::filesystem::path& saves);
std::string cardPath(const std::filesystem::path& relative); // where a file goes on the card
s64 localTime(); // the clock on the wall, as the console keeps it

} // namespace gpem
