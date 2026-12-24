// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Builds a SmartMedia card image (.smc) holding the given files, formatted the way
// a GP32 card is: SSFDC physical format, partition table, FAT12 or FAT16, 8.3 names.
#pragma once
#include "arm9.h"
#include <string>
#include <vector>

namespace gpem {

struct CardFile {
    std::string path; // "GAME/TETRIS.FXE": folders are made as needed
    std::vector<u8> data;
};

// Uses the smallest card (16 to 128 MB) that fits; empty if none does.
std::vector<u8> makeCard(const std::vector<CardFile>& files);

// Any file name as an 8.3 name in capitals.
std::string shortName(const std::string& name);

} // namespace gpem
