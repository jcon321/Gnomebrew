#pragma once

// Gnomebrew.ini: every setting, its default and what it does. A new file is written with each
// key under a comment saying what it's for; a key missing from an existing file is added the
// same way, and the rest of the file (the player's own comments too) is left as it is.

#include "character_model.h"

#include <string>

class IniFile;

// False when the file can't be written (`error` says why).
bool WriteDefaultSettings(const std::string &path, std::string &error);

// [Defaults]' UseLuclin<Race><Male|Female> and friends (UseLuclinElementals, AllLuclinPcModelsOff,
// LoadVeliousArmorsWithLuclin, LoadOldSkeletons), as eqclient.ini spells them: TRUE or 1 is on.
render::LuclinModels ReadLuclinModels(const IniFile &ini);
