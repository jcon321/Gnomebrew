#pragma once

// The children each of eqgame's game windows asks its screen for as it's made (its constructor's
// CSidlScreenWnd::GetChildItem @00570320, all of them, from the exe): one the skin's XML hasn't
// clears the window's ValidCXWnd (+0xf8) and goes in UIErrors.txt, and CXWndManager::IsAllValid
// (@005a1390) asks every window for that once the UI's built. A window whose whole screen the skin
// hasn't asks for nothing, and is valid.

#include <string>
#include <vector>

class SidlDefinitions;

// The ones `defs` hasn't, as "Could not find child <name> in <screen>"; none is IsAllValid.
std::vector<std::string> MissingWindowChildren(const SidlDefinitions &defs);
