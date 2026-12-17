#pragma once

// How eqgame shows a spawn's name ("a_rat001", "Soandso's_corpse12").

#include <string>

// CEverQuest::trimName (@00537d39): the digits and '#' gone, '_' a space, then ConvertNameToLocal.
std::string TrimName(const std::string &name);
// CEverQuest::stripName (@00537e4b): the same up to an apostrophe, so a corpse is named as it was;
// '+' and '-' go too (is_number takes a lone sign for a number).
std::string StripName(const std::string &name);
// ConvertNameToLocal (@00537b23): the endings the server gives a name, in the client's own words:
// "`s familer", "`s Mount", "`s warder", " pet's corpse", "'s corpse", " pet" and "Eye of " put back
// through eqstr 1220 to 1225. In English those strings are the same words, but for 1221's "familiar".
std::string ConvertNameToLocal(std::string name);
