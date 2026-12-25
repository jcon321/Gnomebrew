#pragma once

// Ours: the window layout a character starts with, when it has no UI_<character>_<server>.ini yet. It's
// frontend/default_ui.ini, built in as it is: to change it, put another character's UI ini in that file's
// place, whole, and build. One made at any resolution does (WindowManager::Load's `from_width`).
const char *DefaultUiLayout();
