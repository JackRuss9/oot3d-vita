// The player's own copy of the SingleScreen mod (by M-1): everything on one screen. Nothing of it is here.
#pragma once
#include "ctr.h"
#include <string>
bool modFind(const char* dir, u32 size, u64 hash); // looks below dir for the mod: its folder, or the zip as it was downloaded
extern std::string gModIps, gModFiles;            // code.ips, and the folder with the files the game is to find ("" if none)
std::vector<u8> modRead(const std::string& path);
bool modPatch(const std::vector<u8>& ips, u8* at, u32 size); // IPS: at holds the program from its first byte
bool modRomfs();                                  // the mod's files among the cartridge's: before the first read
bool modOverlay(int f, void* p, u32 n, u64 at, u32& got); // a read of the cartridge's files, if there are any of the mod's
