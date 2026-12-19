#include "settings_file.h"

#include "ini_file.h"

#include <cctype>
#include <fstream>

namespace
{
	using settings::Choice;
	using settings::Kind;
	using settings::Page;
	using settings::Setting;
	using settings::Ui;

	// Where a key goes on the OPTIONS screen.
	constexpr Ui Hidden()
	{
		Ui ui;
		ui.page = Page::Hidden;
		return ui;
	}
	constexpr Ui Check(Page page, const char *label, bool restart = false)
	{
		return {page, Kind::Bool, label, 0, 0, 1, {}, restart};
	}
	// The second of a row's two checkboxes (the first is a Check with the row's label).
	constexpr Ui Second(Page page, const char *label, bool restart = false)
	{
		return {page, Kind::Bool, label, 0, 0, 1, {}, restart, 1};
	}
	constexpr Ui Range(Page page, const char *label, int low, int high, bool restart = false)
	{
		return {page, Kind::Int, label, static_cast<float>(low), static_cast<float>(high), 1, {}, restart};
	}
	constexpr Ui Real(Page page, const char *label, float low, float high, float step)
	{
		return {page, Kind::Real, label, low, high, step, {}};
	}
	constexpr Ui Pick(Page page, const char *label, settings::List<Choice> choices, bool restart = false)
	{
		return {page, Kind::Choice, label, 0, 0, 1, choices, restart};
	}
	constexpr Ui Field(Page page, Kind kind, const char *label, bool restart = false)
	{
		return {page, kind, label, 0, 0, 1, {}, restart};
	}

	constexpr Choice Renderers[] = {{"d3d11", "Direct3D 11 (GPU)"}, {"software", "Software (CPU)"}};
	constexpr Choice MusicOuts[] = {{"midi", "Windows MIDI synth"}, {"sf2", "SoundFont (our mix)"}};
	constexpr Choice NameLevels[] = {{"0", "Off"}, {"1", "First names"}, {"2", "With surnames"}, {"3", "With guilds"},
		{"4", "Everything"}, {"5", "Title and first name"}, {"6", "Title, first and last"}, {"7", "First name and guild"}};
	constexpr Choice LootNoDrops[] = {{"0", "Always ask"}, {"1", "Ask for what I can't use"}, {"2", "Never ask"}};
	constexpr Choice FastDrops[] = {{"1", "Drop at once"}, {"0", "Ask first"}, {"-1", "Never drop"}};
	constexpr Choice TrackPlayers[] = {{"TRUE", "Yes"}, {"FALSE", "No"}, {"GROUP", "Group only"}};
	constexpr Choice TrackSorts[] = {{"NORMAL", "Normal"}, {"DISTANCE", "Distance"}, {"CONSIDER", "Consider"},
		{"RDISTANCE", "Distance, reversed"}, {"RCONSIDER", "Consider, reversed"}};
	constexpr Choice GroupBuffs[] = {{"", "Not set"}, {"1", "On"}, {"0", "Off"}};
	constexpr Choice Trades[] = {{"2", "Everyone"}, {"1", "Party members only"}, {"0", "No one"}};
	// The options window's Display page combos (EQUI_OptionsWindow.xml's Choices), its values as
	// SetDisplayOption writes them.
	constexpr Choice Skies[] = {{"0", "3D Sky Off"}, {"1", "Single Layer"}, {"2", "Double Layer"}};
	constexpr Choice Densities[] = {{"0", "Off"}, {"1", "Low"}, {"2", "Medium"}, {"3", "High"}};
	constexpr Choice SpellDensities[] = {{"0.000000", "Off"}, {"0.250000", "Low"}, {"0.500000", "Medium"},
		{"1.000000", "High"}};
	constexpr Choice SpellClips[] = {{"2.000000", "Near"}, {"4.000000", "Medium"}, {"6.000000", "Far"},
		{"8.000000", "Farthest"}};
	constexpr Choice PcSpells[] = {{"0", "All"}, {"1", "Off"}, {"2", "Your group's"}};
	constexpr Choice BardSongs[] = {{"0", "All"}, {"1", "Yours"}, {"2", "Your group's"}, {"3", "Off"}};
	constexpr Choice Criticals[] = {{"0", "All"}, {"1", "Yours"}, {"2", "Off"}};
	constexpr Choice BadWords[] = {{"0", "On"}, {"1", "Off"}};
	constexpr Choice Visions[] = {{"-1", "Our race's"}, {"0", "None"}, {"1", "Infravision"}, {"2", "Ultravision"}};

	// In the file's order. The [Debug] defaults after RecordPackets are DebugMenu's own.
	const Setting Settings[] = {
		{"Paths", "EQDir", "",
			"The TAKP install folder the art, sounds and zones are read from (eqfeart*.pak, eqtext.txt,\n"
			"uifiles, the .s3d files). Only assets: eqgame.exe and its eqclient.ini are never read.\n"
			"Required: empty, the start screen's setup panel asks for it (Browse). --eqdir overrides it.",
			Field(Page::Paths, Kind::EqDir, "TAKP install folder", true)},

		{"Login", "Server", "",
			"The login server CONNECT logs in to, host:port (eqhost.txt isn't read). Empty: CONNECT is off\n"
			"until it's set (the start screen's setup panel sets it too). --login overrides it.",
			Field(Page::Paths, Kind::LoginServer, "Login server")},
		{"Login", "User", "", "The account name, filled in at the login screen; kept from the last login.", Hidden()},

		{"Display", "Width", "1920",
			"The game resolution: the window's size in pixels, shrunk to fit the screen if it's too big;\n"
			"the monitor's own size is the whole monitor, without a frame (as eqw does). The Video Modes\n"
			"window (Options, Display) changes it and keeps it here. --size WxH overrides it.",
			Field(Page::Display, Kind::Resolution, "Resolution")},
		{"Display", "Height", "1080", "", Hidden()}, // with Width
		{"Display", "FullScreenMode", "0",
			"1: the game resolution stretched over the whole monitor (eqw's FullScreenMode). Alt+Enter in\n"
			"the game toggles it (eqgame.dll's), not kept.",
			Check(Page::Display, "Full screen (stretched)", true)},
		{"Display", "Renderer", "d3d11",
			"d3d11: the GPU draws the 3D views and presents the window. software: the CPU rasterizer and\n"
			"GDI, about 60 fps. d3d11 falls back to software when Direct3D 11 or d3dcompiler_47.dll isn't\n"
			"there (Gnomebrew.log says why). --renderer overrides it.",
			Pick(Page::Display, "Renderer", Renderers, true)},
		{"Display", "VSync", "1",
			"1: wait for the monitor's refresh (d3d11). 0: run as fast as it can. The debug menu (/debug)\n"
			"toggles it, kept on exit.",
			Check(Page::Display, "VSync")},

		{"SinglePlayer", "Folder", "",
			"SINGLE PLAYER's files: the server it downloads, its database (your characters) and logs.\n"
			"Empty: singleplayer-data next to this exe (a relative path is too).",
			Field(Page::Paths, Kind::Folder, "Single Player folder", true)},
		{"SinglePlayer", "Release", "",
			"The server release Single Player uses: the one you last started from its question, kept\n"
			"until you pick another there (written by Gnomebrew).",
			Hidden()},
		{"SinglePlayer", "BundleFile", "",
			"A server bundle zip already on disk, used instead of downloading one (for testing).",
			Field(Page::Debug, Kind::File, "Single Player bundle zip", true)},
		{"SinglePlayer", "BundleDir", "", "An unpacked server bundle, used as it is (for testing).",
			Field(Page::Debug, Kind::Folder, "Single Player bundle folder", true)},
		{"SinglePlayer", "Account", "",
			"The local login Single Player made for you, and its password and the database's (made the\n"
			"first time; the database won't open without DbPassword).",
			Hidden()},
		{"SinglePlayer", "Password", "", "", Hidden()},
		{"SinglePlayer", "DbPassword", "", "", Hidden()},

		{"Sound", "Sound", "1", "0: no sound at all (eqclient.ini's Sound=FALSE).", Check(Page::Sound, "Sound", true)},
		{"Sound", "MusicVolume", "10",
			"The options' music and sound levels, 0 to 20 (10: half, as the real client starts). The\n"
			"General page's sliders set them, kept as they move.",
			Range(Page::Sound, "Music volume", 0, 20)},
		{"Sound", "SoundVolume", "10", "", Range(Page::Sound, "Sound volume", 0, 20)},
		{"Sound", "SoundRealism", "0",
			"The General page's Sound Realism, 0 to 20: how much of the sounds around you goes to Miles'\n"
			"reverb for the room you're in (0: none, as the real client starts).",
			Range(Page::Sound, "Sound realism", 0, 20)},
		{"Sound", "Music", "midi",
			"Where the XMI music (the zones before Luclin) plays. midi: Windows' MIDI synth, like the\n"
			"real client (the SoundFont without a MIDI out). sf2: our own mix through SoundFont.\n"
			"The MP3 music and all the sounds always play through our own mix.",
			Pick(Page::Sound, "Music plays through", MusicOuts, true)},
		{"Sound", "SoundFont", "synthus2.sf2",
			"The General MIDI bank for Music=sf2: in the EQ folder, or a full path. synthusr.sf2 if it's\n"
			"missing.",
			Field(Page::Sound, Kind::File, "SoundFont", true)},

		{"Defaults", "UISkin", "Default",
			"The UI skin character select is drawn with: a folder of the EQ folder's uifiles, each file it\n"
			"hasn't taken from uifiles/default (eqclient.ini's UISkin). In the game each character has its\n"
			"own, the UI_<name>_<server>.ini's [Main] UISkin, which /loadskin and Load UI Skin set.",
			Field(Page::Game, Kind::Skin, "Character select UI skin", true)},
		{"Defaults", "LastCharSel", "0", "The character select slot to start on (0: the first). Kept as you select.", Hidden()},
		{"Defaults", "ShowNamesLevel", "4",
			"/shownames: 0 off, 1 first names, 2 with surnames, 3 with guilds, 4 everything (AA titles\n"
			"too); Zeal's 5 title and first name, 6 title, first and last, 7 first name and guild.\n"
			"/shownames changes it, kept on exit.",
			Pick(Page::Graphics, "Names over heads", NameLevels)},
		{"Defaults", "EnableExtendedNameplateDistance", "1",
			"1: names over heads as far out as the zone is drawn (as TAKP's eqgame.dll and Zeal do).\n"
			"0: eqgame's own 70 units.",
			Check(Page::Graphics, "Names as far as the zone is drawn")},
		{"Defaults", "VeliousTextures", "1",
			"1: the Velious armor's own textures (global17..23_amr.s3d, eqclient.ini's LoadArmor17..23).\n"
			"0: that armor shows as the leather, chain or plate it stands in for.",
			Check(Page::Models, "Velious armor textures")},
		{"Defaults", "UseLuclinHumanMale", "0",
			"1: that race and sex drawn with its Luclin model (global<tag>_chr.s3d: hair, beard and eyes\n"
			"of its own, armor pieces and robes hung on it), as eqclient.ini's keys of the same names.\n"
			"0: the old model. An Erudite's needs the Human's animations and a High, Dark or Half Elf's\n"
			"the Wood Elf's, so those load too (and are what the Human or Wood Elf of that sex look like).",
			Check(Page::Models, "Human")},
		{"Defaults", "UseLuclinHumanFemale", "0", "", Second(Page::Models, "Human")},
		{"Defaults", "UseLuclinBarbarianMale", "0", "", Check(Page::Models, "Barbarian")},
		{"Defaults", "UseLuclinBarbarianFemale", "0", "", Second(Page::Models, "Barbarian")},
		{"Defaults", "UseLuclinEruditeMale", "0", "", Check(Page::Models, "Erudite")},
		{"Defaults", "UseLuclinEruditeFemale", "0", "", Second(Page::Models, "Erudite")},
		{"Defaults", "UseLuclinWoodElfMale", "0", "", Check(Page::Models, "Wood Elf")},
		{"Defaults", "UseLuclinWoodElfFemale", "0", "", Second(Page::Models, "Wood Elf")},
		{"Defaults", "UseLuclinHighElfMale", "0", "", Check(Page::Models, "High Elf")},
		{"Defaults", "UseLuclinHighElfFemale", "0", "", Second(Page::Models, "High Elf")},
		{"Defaults", "UseLuclinDarkElfMale", "0", "", Check(Page::Models, "Dark Elf")},
		{"Defaults", "UseLuclinDarkElfFemale", "0", "", Second(Page::Models, "Dark Elf")},
		{"Defaults", "UseLuclinHalfElfMale", "0", "", Check(Page::Models, "Half Elf")},
		{"Defaults", "UseLuclinHalfElfFemale", "0", "", Second(Page::Models, "Half Elf")},
		{"Defaults", "UseLuclinDwarfMale", "0", "", Check(Page::Models, "Dwarf")},
		{"Defaults", "UseLuclinDwarfFemale", "0", "", Second(Page::Models, "Dwarf")},
		{"Defaults", "UseLuclinTrollMale", "0", "", Check(Page::Models, "Troll")},
		{"Defaults", "UseLuclinTrollFemale", "0", "", Second(Page::Models, "Troll")},
		{"Defaults", "UseLuclinOgreMale", "0", "", Check(Page::Models, "Ogre")},
		{"Defaults", "UseLuclinOgreFemale", "0", "", Second(Page::Models, "Ogre")},
		{"Defaults", "UseLuclinHalflingMale", "0", "", Check(Page::Models, "Halfling")},
		{"Defaults", "UseLuclinHalflingFemale", "0", "", Second(Page::Models, "Halfling")},
		{"Defaults", "UseLuclinGnomeMale", "0", "", Check(Page::Models, "Gnome")},
		{"Defaults", "UseLuclinGnomeFemale", "0", "", Second(Page::Models, "Gnome")},
		{"Defaults", "UseLuclinIksarMale", "0", "", Check(Page::Models, "Iksar")},
		{"Defaults", "UseLuclinIksarFemale", "0", "", Second(Page::Models, "Iksar")},
		{"Defaults", "UseLuclinVahShirMale", "0", "", Check(Page::Models, "Vah Shir")},
		{"Defaults", "UseLuclinVahShirFemale", "0", "", Second(Page::Models, "Vah Shir")},
		{"Defaults", "UseLuclinElementals", "0", "1: the Luclin elementals (global5_chr.s3d, races 209..212); 0: they're race 75's.",
			Check(Page::Models, "Luclin elementals")},
		{"Defaults", "AllLuclinPcModelsOff", "0", "1: no Luclin player models but the Vah Shir's, whatever the keys above say.",
			Check(Page::Models, "All Luclin player models off")},
		{"Defaults", "LoadVeliousArmorsWithLuclin", "1",
			"1: the Velious armor files load with Luclin models on too; 0: as eqgame does by default, with\n"
			"any Luclin model on (bar the Vah Shir's) they don't, and that armor shows as leather, chain or plate.",
			Check(Page::Models, "Velious armor with Luclin models")},
		{"Defaults", "LoadOldSkeletons", "1",
			"1: skeletons (race 60 and the like) use the old model from global_chr.s3d; 0: the later one\n"
			"from global6_chr.s3d, as eqgame shows them. Ours, not eqgame's.",
			Check(Page::Models, "Old skeletons")},
		{"Defaults", "CharSelectAnimWindow", "1",
			"1: our Animations window at character select (not eqgame's): Combat only or All + emotes\n"
			"for the animations the character plays now and then (CharSelectEmotes below), and a list of\n"
			"every animation its model has, to play one. 0: no window.",
			Check(Page::Game, "Character select's Animations window", true)},
		{"Defaults", "CharSelectEmotes", "0",
			"0: at character select, the character now and then plays one of eqgame's own picks for its\n"
			"class (its combat moves, casting and the fidget). 1: half of them are a social's instead\n"
			"(/dance, /wave and the rest: S01..S29, of those its model has). The Animations window's\n"
			"Combat only and All + emotes set it, kept on exit.",
			Check(Page::Game, "Character select plays emotes")},
		{"Defaults", "AttackOnAssist", "0",
			"/assist on|off: 1 turns auto attack on when /assist sets the target. Kept on exit.",
			Check(Page::Game, "Attack on /assist")},
		{"Defaults", "CombatMusic", "1",
			"/combatmusic on|off: 1 plays the combat music while auto attack is on. Kept on exit.",
			Check(Page::Game, "Combat music")},
		{"Defaults", "LootNoDrop", "0",
			"/lootnodrop: whether looting a NO DROP item asks first. 0 always, 1 only for what you can't\n"
			"use, 2 never. Kept on exit.",
			Pick(Page::Game, "Looting NO DROP items", LootNoDrops)},
		{"Defaults", "FastDrop", "0",
			"/fastdrop and the General page's Fast Drop: 1 drops an item clicked onto the ground at once,\n"
			"0 asks first, -1 never drops it. Kept on exit.",
			Pick(Page::Game, "Dropping items on the ground", FastDrops)},
		{"Defaults", "ShowDynamicLights", "TRUE",
			"/dynamiclights: TRUE shows the lights people carry, FALSE doesn't (from the next zone).",
			Check(Page::Graphics, "Dynamic lights")},
		{"Defaults", "ShowGrass", "TRUE",
			"/showgrass: TRUE shows the grass of the zones that have any (some of Luclin's), FALSE doesn't.",
			Check(Page::Graphics, "Grass")},
		{"Defaults", "ShowSpellEffects", "1",
			"/showspelleffects: 1 shows the old spell effects (spells.eff: the spells without a Luclin one),\n"
			"0 doesn't. The Luclin effects are the Display page's.",
			Check(Page::Graphics, "Old spell effects")},
		{"Defaults", "PCNames", "1",
			"The options window's Display page, kept as it changes. PCNames, NPCNames: 1 names over players'\n"
			"and NPCs' heads. LevelOfDetail: 1 on. Sky: 0 none, 1 single layer, 2 double layer.\n"
			"ParticleDensity: 0 off to 3 high. SpellParticleDensity, SpellParticleOpacity: 0 to 1.\n"
			"SpellParticleNearClipPlane: 2, 4, 6 or 8. Gamma: 1 to 8. ClipPlane: how far the zone is\n"
			"drawn, 0 to 20.",
			Check(Page::Graphics, "Player names")},
		{"Defaults", "NPCNames", "1", "", Check(Page::Graphics, "NPC names")},
		{"Defaults", "LevelOfDetail", "0", "", Check(Page::Graphics, "Level of detail")},
		{"Defaults", "Sky", "2", "", Pick(Page::Graphics, "Sky", Skies)},
		{"Defaults", "ParticleDensity", "3", "", Pick(Page::Graphics, "Particle density", Densities)},
		{"Defaults", "SpellParticleDensity", "1.000000", "", Pick(Page::Graphics, "Spell particle density", SpellDensities)},
		{"Defaults", "SpellParticleOpacity", "1.000000", "", Real(Page::Graphics, "Spell particle opacity", 0, 1, 0.05f)},
		{"Defaults", "SpellParticleNearClipPlane", "2.000000", "", Pick(Page::Graphics, "Spell particle near clip", SpellClips)},
		{"Defaults", "Gamma", "3.000000", "", Real(Page::Graphics, "Gamma", 1, 8, 0.25f)},
		{"Defaults", "ClipPlane", "20", "", Range(Page::Graphics, "Clip plane", 0, 20)},
		{"Defaults", "MouseLook", "1",
			"The options' Mouse page. MouseLook: 1 the right button held looks around, 0 it doesn't.\n"
			"MouseSensitivity: 1 to 8, how fast mouse look turns and looks up and down: 4 the usual (as the\n"
			"real client starts), 1 a quarter of it, 8 twice. InvertMouse: 1 turns up and down over. LookSpring: 1 the view goes back to level in\n"
			"first person. Kept as they change.",
			Check(Page::Game, "Mouse look")},
		{"Defaults", "MouseSensitivity", "4", "", Range(Page::Game, "Mouse look sensitivity", 1, 8)},
		{"Defaults", "InvertMouse", "0", "", Check(Page::Game, "Invert mouse")},
		{"Defaults", "LookSpring", "0", "", Check(Page::Game, "Look spring")},
		{"Defaults", "MousePointerSpeedMod", "0",
			"/mousespeed: how many times as fast the mouse cursor moves, 0 to 10 (0 and 1: as it does).",
			Range(Page::Game, "Mouse cursor speed", 0, 10)},
		{"Defaults", "InspectOthers", "TRUE",
			"/inspect on|off: TRUE lets the right button on a player inspect them, FALSE doesn't.",
			Check(Page::Game, "Right click inspects players")},
		{"Defaults", "TrackPlayers", "TRUE",
			"/trackplayers and the tracking window: TRUE lists players, FALSE doesn't, GROUP only the group's.",
			Pick(Page::Game, "Tracking lists players", TrackPlayers)},
		{"Defaults", "TrackSortType", "NORMAL",
			"/tracksort (rangers): NORMAL, DISTANCE, CONSIDER, RDISTANCE or RCONSIDER.",
			Pick(Page::Game, "Tracking sorted by", TrackSorts)},
		{"Defaults", "TrackFilterType", "0",
			"The tracking window's hidden NPC colors (rangers), read only: 1 green, 2 blue, 4 white, 8 yellow,\n"
			"16 red, 32 light blue, added together.",
			Hidden()},
		{"Defaults", "ShowInspectMessage", "TRUE",
			"TRUE says \"<name> is looking at your equipment...\" when someone inspects you.",
			Check(Page::Game, "Say when someone inspects you")},
		{"Defaults", "ShowAlarmWindow", "true",
			"true shows the alarm window as you first enter the world; its Never show again checkbox\n"
			"writes false (OK or Cancel).",
			Check(Page::Game, "Alarm window on entering the world")},
		{"Defaults", "PlayMusic", "TRUE",
			"/music on|off writes TRUE or FALSE \"for the next run\"; nothing reads it, as in eqgame.",
			Hidden()},
		{"Defaults", "FastItemDestroy", "0",
			"The General page's Fast Item Destroy: 1 destroys what's on the cursor without asking.",
			Check(Page::Game, "Destroy items without asking")},
		{"Defaults", "GuildInvites", "1",
			"The General page's Receive Guild Invites: off turns down invites to other guilds (msg_invite_guild).",
			Check(Page::Game, "Receive guild invites")},
		{"Defaults", "TargetGroupBuff", "",
			"/targetgroupbuff on|off: 1 or 0, sent to each zone as it starts; empty: never set.",
			Pick(Page::Game, "Target group buff", GroupBuffs)},
		{"Defaults", "PlayerTrade", "2",
			"The General page's Allow trading with: 2 everyone, 1 party members only, 0 no one.",
			Pick(Page::Game, "Allow trading with", Trades)},
		{"Defaults", "Log", "FALSE",
			"/log on|off: TRUE writes the chat to eqlog_<name>_<server>.txt, from the start of each game.",
			Check(Page::Game, "Chat log")},

		{"Filters", "DamageShields", "0",
			"/filter's switches, kept as they change and sent to the zone (OP_SetServerFilter).\n"
			"DamageShields, NpcSpells: 0 shown, 1 hidden. PcSpells: 0 all, 1 off, 2 your group's.\n"
			"BardSongs: 0 all, 1 yours, 2 your group's, 3 off. ServerFilter: /serverfilter. GuildSay\n"
			"through AttackerMissesMe: 1 shown, 0 hidden. CriticalSpells, CriticalMelee: 0 all, 1\n"
			"yours, 2 off. BadWords: 0 the bad word filter on.",
			Check(Page::Filters, "Hide damage shields")},
		{"Filters", "NpcSpells", "0", "", Check(Page::Filters, "Hide NPC spells")},
		{"Filters", "PcSpells", "0", "", Pick(Page::Filters, "Player spells", PcSpells)},
		{"Filters", "BardSongs", "0", "", Pick(Page::Filters, "Bard songs", BardSongs)},
		{"Filters", "ServerFilter", "0", "", Check(Page::Filters, "Server filter")},
		{"Filters", "GuildSay", "1", "", Check(Page::Filters, "Guild chat")},
		{"Filters", "Socials", "1", "", Check(Page::Filters, "Socials")},
		{"Filters", "GroupSay", "1", "", Check(Page::Filters, "Group chat")},
		{"Filters", "Shouts", "1", "", Check(Page::Filters, "Shouts")},
		{"Filters", "Auctions", "1", "", Check(Page::Filters, "Auctions")},
		{"Filters", "Ooc", "1", "", Check(Page::Filters, "Out of character")},
		{"Filters", "MyMisses", "1", "", Check(Page::Filters, "My misses")},
		{"Filters", "OthersMisses", "0", "", Check(Page::Filters, "Others' misses")},
		{"Filters", "OthersHits", "1", "", Check(Page::Filters, "Others' hits")},
		{"Filters", "AttackerMissesMe", "1", "", Check(Page::Filters, "Attackers missing me")},
		{"Filters", "CriticalSpells", "0", "", Pick(Page::Filters, "Critical spells", Criticals)},
		{"Filters", "CriticalMelee", "0", "", Pick(Page::Filters, "Critical melee", Criticals)},
		{"Filters", "BadWords", "0", "", Pick(Page::Filters, "Bad word filter", BadWords)},

		{"Debug", "RecordPackets", "0",
			"1: each zone session's packets go to replays\\<character>-<time>.eqr next to the exe, to\n"
			"play back with --replay.",
			Check(Page::Debug, "Record packets", true)},
		{"Debug", "MenuOpen", "1",
			"1: the debug menu (/debug) open, its stat card and radar over the zone. This key and the ones\n"
			"below are the menu's, kept as they change in it.",
			Check(Page::Debug, "Debug menu open")},
		{"Debug", "Folded", "ServerSync,Camera,Packets,Zone",
			"The stat card's sections folded away, any of Performance, Movement, ServerSync, Camera,\n"
			"Network, Packets, Zone, Sound, Render, Target and Nearby.",
			Field(Page::Debug, Kind::Text, "Folded sections")},
		{"Debug", "Wireframe", "0", "1: triangle outlines instead of the scene.", Check(Page::Debug, "Wireframe")},
		{"Debug", "NoFog", "0", "1: no fog, the zone drawn out to its max clip.", Check(Page::Debug, "No fog")},
		{"Debug", "CollisionWalls", "0", "1: the collision walls near us outlined.", Check(Page::Debug, "Collision walls")},
		{"Debug", "FloorMarker", "0", "1: a marker on the floor under our feet.", Check(Page::Debug, "Floor marker")},
		{"Debug", "NoOcclusionCulling", "0", "1: draw what the zone's occlusion culling hides too.",
			Check(Page::Debug, "No occlusion culling")},
		{"Debug", "NoClipPlane", "0", "1: no far clip plane, and no fog at all.", Check(Page::Debug, "No clip plane")},
		{"Debug", "NoWeatherEffects", "0",
			"1: no rain or snow drawn, and the zone's own fog, sky and light (the weather's sounds go on).",
			Check(Page::Debug, "No weather effects")},
		{"Debug", "Vision", "-1",
			"What we see in at night: -1 our own (our race's), 0 none, 1 infravision, 2 ultravision.",
			Pick(Page::Debug, "Vision", Visions)},
		{"Debug", "AllSound", "1", "0: no sound (the four below are off with it).", Check(Page::Debug, "All sound")},
		{"Debug", "Music", "1", "0: no music.", Check(Page::Debug, "Music")},
		{"Debug", "ZoneAmbience", "1", "0: none of the zone's ambient sounds.", Check(Page::Debug, "Zone ambience")},
		{"Debug", "GameSounds", "1", "0: no game sounds (doors, footsteps, creatures).", Check(Page::Debug, "Game sounds")},
		{"Debug", "WeatherSounds", "1", "0: no weather sounds (rain, wind, thunder).", Check(Page::Debug, "Weather sounds")},
	};

	// At the top of a new file.
	const char *const Header =
		"; my-client's settings. Missing keys are added with their defaults when it starts, and\n"
		"; lines it doesn't change (comments too) are kept as they are. The start screen's OPTIONS sets\n"
		"; most of them.\n"
		";\n"
		"; [TextColors] (optional): the chat's text color n, 1..72 as eqgame's, as User_<n>_Red,\n"
		"; User_<n>_Green and User_<n>_Blue, 0..255. All three, or the built-in color.\n"
		";\n"
		"; [KeyMaps] (written as you bind keys on the Options window's Keyboard page): eqgame's\n"
		"; KEYMAP_<command>=key and KEYMAP_<command>_2=alternate, e.g. KEYMAP_FORWARD=w or\n"
		"; KEYMAP_HOT1=SHIFT+CONTROL+F1, NOKEY for none. A command with no key here has its default.\n";

	bool SameText(std::string_view a, std::string_view b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
				return false;
		return true;
	}
}

const char *settings::PageName(Page page)
{
	switch (page) {
	case Page::Display: return "Display";
	case Page::Graphics: return "Graphics";
	case Page::Sound: return "Sound";
	case Page::Models: return "Models";
	case Page::Game: return "Game";
	case Page::Filters: return "Chat filters";
	case Page::Paths: return "Paths & server";
	case Page::Debug: return "Debug";
	default: return "";
	}
}

settings::List<Setting> settings::All()
{
	return Settings;
}

const Setting *settings::Find(std::string_view section, std::string_view key)
{
	for (const Setting &setting : Settings)
		if (SameText(setting.section, section) && SameText(setting.key, key))
			return &setting;
	return nullptr;
}

std::string settings::Help(const Setting &setting)
{
	// The comment over this key, or over the nearest key above it in its section.
	const Setting *with = &setting;
	while (with > Settings && !*with->comment && SameText((with - 1)->section, setting.section))
		--with;
	// The file's lines joined into paragraphs: a line break inside a sentence is a space.
	std::string text;
	for (const char *c = with->comment; *c; ++c)
		text += *c == '\n' ? ' ' : *c;
	return text;
}

std::string settings::BoolText(const Setting &setting, bool on)
{
	std::string_view spelled = setting.value;
	if (!spelled.empty() && (spelled[0] == 'T' || spelled[0] == 'F'))
		return on ? "TRUE" : "FALSE";
	if (!spelled.empty() && (spelled[0] == 't' || spelled[0] == 'f'))
		return on ? "true" : "false";
	return on ? "1" : "0";
}

bool settings::BoolValue(const Setting &setting, const std::string &value)
{
	const std::string &text = value.empty() ? std::string(setting.value) : value;
	return !text.empty() && (text[0] == 'T' || text[0] == 't' || text[0] == '1');
}

bool WriteDefaultSettings(const std::string &path, std::string &error)
{
	IniFile ini;
	if (!ini.Load(path)) {
		std::ofstream(path) << Header;
		if (!ini.Load(path)) {
			error = "couldn't write " + path;
			return false;
		}
	}
	bool added = false;
	std::string section;
	for (const Setting &setting : Settings) {
		// A missing section goes in its place among the others.
		if (setting.section != section) {
			ini.AddSection(setting.section, section);
			section = setting.section;
		}
		added |= ini.Add(setting.section, setting.key, setting.value, setting.comment);
	}
	if (added && !ini.Save(path)) {
		error = "couldn't write " + path;
		return false;
	}
	return true;
}

render::LuclinModels ReadLuclinModels(const IniFile &ini)
{
	render::LuclinModels models;
	for (uint16_t race : render::LuclinRaces) {
		std::string name = render::LuclinModels::IniRaceName(race);
		for (uint8_t gender = 0; gender < 2; ++gender)
			models.use[render::LuclinModels::Index(race)][gender] =
				ini.GetBool("Defaults", "UseLuclin" + name + (gender ? "Female" : "Male"), false);
	}
	models.elementals = ini.GetBool("Defaults", "UseLuclinElementals", false);
	models.all_off = ini.GetBool("Defaults", "AllLuclinPcModelsOff", false);
	models.velious_armor = ini.GetBool("Defaults", "LoadVeliousArmorsWithLuclin", true);
	models.old_skeletons = ini.GetBool("Defaults", "LoadOldSkeletons", true);
	return models;
}
