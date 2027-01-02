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

	// Over the keys of a page that eqgame's Options window has no control for.
	constexpr const char *NotOnWindow = "Not on eqgame's Options window: slash commands and ini keys";
	// Over the Gnomebrew page's SINGLE PLAYER keys, all of them together at its end.
	constexpr const char *SinglePlayer = "Single Player";
	constexpr Ui Under(const char *heading, Ui ui)
	{
		ui.heading = heading;
		return ui;
	}

	constexpr Choice Renderers[] = {{"d3d11", "Direct3D 11 (GPU)"}, {"software", "Software (CPU)"}};
	constexpr Choice Filterings[] = {{"0", "Off (as eqgame)"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}};
	constexpr Choice AntiAliasings[] = {{"0", "Off (as eqgame)"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}};
	constexpr Choice MusicOuts[] = {{"midi", "Windows MIDI synth"}, {"sf2", "SoundFont (our mix)"}};
	constexpr Choice NameLevels[] = {{"0", "Off"}, {"1", "First names"}, {"2", "With surnames"}, {"3", "With guilds"},
		{"4", "Everything"}, {"5", "Title and first name"}, {"6", "Title, first and last"}, {"7", "First name and guild"}};
	constexpr Choice LootNoDrops[] = {{"0", "Always ask"}, {"1", "Ask for what I can't use"}, {"2", "Never ask"}};
	constexpr Choice TrackPlayers[] = {{"TRUE", "Yes"}, {"FALSE", "No"}, {"GROUP", "Group only"}};
	constexpr Choice TrackSorts[] = {{"NORMAL", "Normal"}, {"DISTANCE", "Distance"}, {"CONSIDER", "Consider"},
		{"RDISTANCE", "Distance, reversed"}, {"RCONSIDER", "Consider, reversed"}};
	constexpr Choice GroupBuffs[] = {{"", "Not set"}, {"1", "On"}, {"0", "Off"}};
	constexpr Choice BadWords[] = {{"0", "On"}, {"1", "Off"}};
	constexpr Choice Visions[] = {{"-1", "Our race's"}, {"0", "None"}, {"1", "Infravision"}, {"2", "Ultravision"}};
	// The options window's combos, as EQUI_OptionsWindow.xml's Choices name them, in their order, with
	// the values eqgame writes for each.
	constexpr Choice Trades[] = {{"2", "Everyone"}, {"1", "Party members only"}, {"0", "No one"}};
	constexpr Choice FastDrops[] = {{"0", "With confirmation"}, {"1", "Without confirmation"}, {"-1", "Never"}};
	constexpr Choice Skies[] = {{"0", "3D Sky Off"}, {"1", "Single Layer"}, {"2", "Double Layer"}};
	constexpr Choice Densities[] = {{"0", "Off"}, {"1", "Low"}, {"2", "Medium"}, {"3", "High"}};
	constexpr Choice SpellDensities[] = {{"0.000000", "Off"}, {"0.250000", "Low"}, {"0.500000", "Medium"},
		{"1.000000", "High"}};
	constexpr Choice SpellClips[] = {{"2.000000", "Near"}, {"4.000000", "Medium"}, {"6.000000", "Far"},
		{"8.000000", "Farthest"}};
	constexpr Choice PcSpells[] = {{"0", "All"}, {"1", "Off"}, {"2", "Group"}};
	constexpr Choice BardSongs[] = {{"0", "All"}, {"1", "Me"}, {"2", "Group"}, {"3", "Off"}};
	constexpr Choice Criticals[] = {{"0", "All"}, {"1", "Me"}, {"2", "Off"}};

	// In the OPTIONS screen's order: its pages in turn, each one's keys top to bottom. The first four
	// pages are eqgame's Options window's tabs (General, Display, Mouse, Filters; Keyboard is
	// [KeyMaps] and Colors [TextColors], see the Header), its controls in their place on the tab
	// (the left column, then the right), then the keys of eqgame's it has no control for. A new file
	// gets its sections in Sections' order, the keys of each in this order. Hidden keys sit by the
	// ones they go with.
	const Setting Settings[] = {
		// ------------------------------------------------------------ General
		{"Defaults", "FastItemDestroy", "0",
			"Fast Item Destroy (General tab). 1 = the Destroy button gets rid of the item on your cursor\n"
			"at once; 0 = it asks you to confirm first. Default: 0",
			Check(Page::General, "Fast Item Destroy")},
		{"Defaults", "GuildInvites", "1",
			"Receive Guild Invites (General tab). 1 = an invite to join a guild pops up for you to accept;\n"
			"0 = invites to a guild you're not in are turned down for you, and the chat says so. Default: 1",
			Check(Page::General, "Receive Guild Invites")},
		{"Defaults", "PlayerTrade", "2",
			"Allow trading with (General tab): who can open a trade with you. 2 = everyone, 1 = party\n"
			"members only, 0 = no one. Default: 2",
			Pick(Page::General, "Allow trading with", Trades)},
		{"Defaults", "UISkin", "Default",
			"The UI skin character select is drawn in: the name of a folder in the EQ folder's uifiles (as\n"
			"eqclient.ini's UISkin). Any file the skin lacks comes from uifiles\\default. Once in the game,\n"
			"each character has its own skin, set with Load UI Skin (General tab) or /loadskin and kept in\n"
			"character-ini\\UI_<name>_<server>.ini. Read as Gnomebrew starts. Default: Default",
			Field(Page::General, Kind::Skin, "UI skin (character select)", true)},
		{"Sound", "SoundRealism", "0",
			"Sound Realism (General tab), 0 to 20: how much echo the room or cave you're standing in adds\n"
			"to the sounds around you (Miles' reverb). 0 = none. Default: 0, as the real client starts",
			Range(Page::General, "Sound Realism", 0, 20)},
		{"Sound", "MusicVolume", "10",
			"Music Volume (General tab), 0 to 20: 0 = silent, 20 = full, 10 = half. Kept as the slider\n"
			"moves. Default: 10, as the real client starts",
			Range(Page::General, "Music Volume", 0, 20)},
		{"Sound", "SoundVolume", "10",
			"Sound Volume (General tab), 0 to 20, for everything but the music: 0 = silent, 20 = full,\n"
			"10 = half. Kept as the slider moves. Default: 10, as the real client starts",
			Range(Page::General, "Sound Volume", 0, 20)},
		{"Defaults", "FastDrop", "0",
			"Fast Drop (General tab, or /fastdrop): what clicking an item onto the ground does. 0 = asks you\n"
			"to confirm (With confirmation), 1 = drops it at once (Without confirmation), -1 = never drops\n"
			"it (Never). Default: 0",
			Pick(Page::General, "Fast Drop", FastDrops)},
		{"Sound", "Sound", "1",
			"Sound on or off, music and all (as eqclient.ini's Sound). 1 = on, 0 = Gnomebrew starts\n"
			"silent. Read as Gnomebrew starts. Default: 1",
			Under(NotOnWindow, Check(Page::General, "Sound", true))},
		{"Defaults", "CombatMusic", "1",
			"/combatmusic on|off. 1 = the combat music plays while auto attack is on; 0 = it doesn't.\n"
			"Default: 1",
			Check(Page::General, "Combat music")},
		{"Defaults", "PlayMusic", "TRUE",
			"Written by /music on|off (TRUE or FALSE) \"for the next run\", but nothing reads it back, as in\n"
			"eqgame. Default: TRUE",
			Hidden()},
		{"Defaults", "AttackOnAssist", "0",
			"/assist on|off. 1 = /assist also turns auto attack on once it has your target; 0 = it only\n"
			"targets. Default: 0",
			Check(Page::General, "Attack on /assist")},
		{"Defaults", "LootNoDrop", "0",
			"/lootnodrop: whether looting a NO DROP item asks you first. 0 = always asks, 1 = asks only\n"
			"for items you can't use, 2 = never asks. Default: 0",
			Pick(Page::General, "Ask before looting NO DROP", LootNoDrops)},
		{"Defaults", "InspectOthers", "TRUE",
			"/inspect on|off. TRUE = right clicking a player inspects their gear; FALSE = it doesn't.\n"
			"Default: TRUE",
			Check(Page::General, "Right click inspects players")},
		{"Defaults", "ShowInspectMessage", "TRUE",
			"TRUE = the chat tells you \"<name> is looking at your equipment...\" when someone inspects\n"
			"you; FALSE = it stays quiet. Default: TRUE",
			Check(Page::General, "Say when someone inspects you")},
		{"Defaults", "TrackPlayers", "TRUE",
			"/trackplayers, or the tracking window's checkbox: who the tracking list shows besides NPCs.\n"
			"TRUE = all players, FALSE = no players, GROUP = only your group. Default: TRUE",
			Pick(Page::General, "Tracking lists players", TrackPlayers)},
		{"Defaults", "TrackSortType", "NORMAL",
			"/tracksort (rangers' tracking window): NORMAL = as the zone lists them, DISTANCE = nearest\n"
			"first, CONSIDER = by con color, RDISTANCE and RCONSIDER = those reversed. Default: NORMAL",
			Pick(Page::General, "Tracking sorted by", TrackSorts)},
		{"Defaults", "TrackFilterType", "0",
			"The tracking window's hidden NPC con colors (rangers), read only: 1 green, 2 blue, 4 white,\n"
			"8 yellow, 16 red, 32 light blue, added together (0 = none hidden). Default: 0",
			Hidden()},
		{"Defaults", "TargetGroupBuff", "",
			"/targetgroupbuff on|off: 1 = your group buffs land on your target's group instead of your\n"
			"own; 0 = on your own group. Sent to each zone as you enter it. Empty = never set, so nothing\n"
			"is sent and the server keeps its own. Default: empty",
			Pick(Page::General, "Target group buff", GroupBuffs)},
		{"Defaults", "Log", "FALSE",
			"/log on|off. TRUE = the chat is also written to eqlog_<name>_<server>.txt, from the start of\n"
			"each game; FALSE = no log. Default: FALSE",
			Check(Page::General, "Chat log")},
		{"Defaults", "ShowAlarmWindow", "true",
			"true = the alarm window opens as you first enter the world; its \"Never show again\" checkbox\n"
			"writes false. Default: true",
			Check(Page::General, "Alarm window on entering the world")},
		{"Defaults", "ChannelAutoJoin", "*NONE*",
			"/autojoin: the chat server's channels you join as you enter the game, written as /join takes\n"
			"them (\"name\", \"name:password\", several with commas). *NONE* = none. Default: *NONE*",
			Field(Page::General, Kind::Text, "Chat channels joined on entering")},
		{"Defaults", "ChatKeepAlive", "0",
			"1 = keep the chat server's connection alive with a packet after 14.8 s of sending nothing;\n"
			"0 = after 44 s. Read as it connects. Default: 0",
			Check(Page::General, "Chat server keepalive every 15 s")},

		// ------------------------------------------------------------ Display
		{"Defaults", "PCNames", "1",
			"Show PC Names (Display tab). 1 = names over players' heads; 0 = none. Default: 1",
			Check(Page::Display, "Show PC Names")},
		{"Defaults", "NPCNames", "1",
			"Show NPC Names (Display tab). 1 = names over NPCs' heads; 0 = none. Default: 1",
			Check(Page::Display, "Show NPC Names")},
		{"Defaults", "LevelOfDetail", "0",
			"Level of Detail (Display tab). 1 = things too small to make out for how far off they are\n"
			"(people, objects, doors) aren't drawn, which is faster; 0 = everything in view is drawn.\n"
			"Default: 0 (eqgame starts with it on)",
			Check(Page::Display, "Level of Detail")},
		{"Display", "Width", "1920",
			"The game resolution, Width x Height in pixels (Display tab's Video Modes, or --size WxH). A\n"
			"size too big for the screen is shrunk to fit, and the monitor's own size fills the whole\n"
			"monitor without a frame, as eqw does. Default: Width=1920, Height=1080",
			Field(Page::Display, Kind::Resolution, "Resolution (Video Modes)")},
		{"Display", "Height", "1080", "", Hidden()}, // with Width
		{"Defaults", "Sky", "2",
			"Sky (Display tab): how many layers the sky is drawn with. 0 = 3D Sky Off, 1 = Single Layer,\n"
			"2 = Double Layer. Default: 2 (eqgame starts with 1)",
			Pick(Page::Display, "Sky", Skies)},
		{"Defaults", "Gamma", "3.000000",
			"Gamma (Display tab), 1 to 8: higher is brighter. Default: 3.000000",
			Real(Page::Display, "Gamma", 1, 8, 0.25f)},
		{"Defaults", "ClipPlane", "20",
			"Far Clip Plane (Display tab), 0 to 20: how far out the zone is drawn before the fog hides it.\n"
			"0 = nearest, 20 = as far as the zone allows. Lower is faster. Default: 20",
			Range(Page::Display, "Far Clip Plane", 0, 20)},
		{"Defaults", "SpellParticleNearClipPlane", "2.000000",
			"Spell Particles' Near Clip Plane (Display tab): how close to the camera spell particles are\n"
			"still drawn. 2.000000 = Near, 4.000000 = Medium, 6.000000 = Far, 8.000000 = Farthest.\n"
			"Default: 2.000000",
			Pick(Page::Display, "Spell particles: Near Clip Plane", SpellClips)},
		{"Defaults", "SpellParticleDensity", "1.000000",
			"Spell Particles' Density (Display tab): how many particles spells throw. 0.000000 = Off,\n"
			"0.250000 = Low, 0.500000 = Medium, 1.000000 = High. Default: 1.000000",
			Pick(Page::Display, "Spell particles: Density", SpellDensities)},
		{"Defaults", "SpellParticleOpacity", "1.000000",
			"Spell Particles' Opacity (Display tab), 0 to 1: 0 = see-through, 1 = solid. Default: 1.000000",
			Real(Page::Display, "Spell particles: Opacity", 0, 1, 0.05f)},
		{"Defaults", "ParticleDensity", "3",
			"Other Particles' Density (Display tab): particles that aren't spells (torches, fountains\n"
			"and the like). 0 = Off, 1 = Low, 2 = Medium, 3 = High. Default: 3",
			Pick(Page::Display, "Other particles: Density", Densities)},
		{"Display", "FullScreenMode", "0",
			"1 = the game resolution stretched over the whole monitor (TAKP eqw's FullScreenMode); 0 = a\n"
			"window. Alt+Enter in the game flips it until you quit. Read as Gnomebrew starts. Default: 0",
			Under(NotOnWindow, Check(Page::Display, "Full screen (stretched)", true))},
		{"Defaults", "ShowNamesLevel", "4",
			"/shownames: how much of a name shows over heads. 0 = off, 1 = first names, 2 = with\n"
			"surnames, 3 = with guilds, 4 = everything (AA titles too); Zeal's 5 = title and first name,\n"
			"6 = title, first and last, 7 = first name and guild. Default: 4",
			Pick(Page::Display, "Names over heads", NameLevels)},
		{"Defaults", "ShowDynamicLights", "TRUE",
			"/dynamiclights. TRUE = the torches and lights people carry light up what's around them;\n"
			"FALSE = they don't. Takes effect from the next zone. Default: TRUE",
			Check(Page::Display, "Dynamic lights")},
		{"Defaults", "ShowGrass", "TRUE",
			"/showgrass. TRUE = grass drawn in the zones that have it (some of Luclin's); FALSE = bare\n"
			"ground. Default: TRUE",
			Check(Page::Display, "Grass")},
		{"Defaults", "ShowSpellEffects", "1",
			"/showspelleffects. 1 = the old spell effects show (spells.eff, for spells without a Luclin\n"
			"effect); 0 = they don't. The Luclin particles are the Spell Particles settings. Default: 1",
			Check(Page::Display, "Old spell effects")},
		{"Defaults", "VeliousTextures", "1",
			"1 = Velious armor shows its own textures (global17..23_amr.s3d, as eqclient.ini's\n"
			"LoadArmor17..23); 0 = it shows as the leather, chain or plate it stands in for. Default: 1",
			Check(Page::Display, "Velious armor textures")},
		{"Defaults", "UseLuclinHumanMale", "0",
			"UseLuclin<Race>Male and UseLuclin<Race>Female, one pair per race (as eqclient.ini's keys of the\n"
			"same names, set on the real client's start-screen options). 1 = that race and sex use the\n"
			"Luclin model (global<tag>_chr.s3d: its own hair, beards and eyes, armor and robes on it);\n"
			"0 = the classic model. An Erudite's needs the Human's animations and a High, Dark or Half\n"
			"Elf's the Wood Elf's, so those load too (and are what that Human or Wood Elf looks like).\n"
			"Default: 0 for every race and sex",
			Check(Page::Display, "Human")},
		{"Defaults", "UseLuclinHumanFemale", "0", "", Second(Page::Display, "Human")},
		{"Defaults", "UseLuclinBarbarianMale", "0", "", Check(Page::Display, "Barbarian")},
		{"Defaults", "UseLuclinBarbarianFemale", "0", "", Second(Page::Display, "Barbarian")},
		{"Defaults", "UseLuclinEruditeMale", "0", "", Check(Page::Display, "Erudite")},
		{"Defaults", "UseLuclinEruditeFemale", "0", "", Second(Page::Display, "Erudite")},
		{"Defaults", "UseLuclinWoodElfMale", "0", "", Check(Page::Display, "Wood Elf")},
		{"Defaults", "UseLuclinWoodElfFemale", "0", "", Second(Page::Display, "Wood Elf")},
		{"Defaults", "UseLuclinHighElfMale", "0", "", Check(Page::Display, "High Elf")},
		{"Defaults", "UseLuclinHighElfFemale", "0", "", Second(Page::Display, "High Elf")},
		{"Defaults", "UseLuclinDarkElfMale", "0", "", Check(Page::Display, "Dark Elf")},
		{"Defaults", "UseLuclinDarkElfFemale", "0", "", Second(Page::Display, "Dark Elf")},
		{"Defaults", "UseLuclinHalfElfMale", "0", "", Check(Page::Display, "Half Elf")},
		{"Defaults", "UseLuclinHalfElfFemale", "0", "", Second(Page::Display, "Half Elf")},
		{"Defaults", "UseLuclinDwarfMale", "0", "", Check(Page::Display, "Dwarf")},
		{"Defaults", "UseLuclinDwarfFemale", "0", "", Second(Page::Display, "Dwarf")},
		{"Defaults", "UseLuclinTrollMale", "0", "", Check(Page::Display, "Troll")},
		{"Defaults", "UseLuclinTrollFemale", "0", "", Second(Page::Display, "Troll")},
		{"Defaults", "UseLuclinOgreMale", "0", "", Check(Page::Display, "Ogre")},
		{"Defaults", "UseLuclinOgreFemale", "0", "", Second(Page::Display, "Ogre")},
		{"Defaults", "UseLuclinHalflingMale", "0", "", Check(Page::Display, "Halfling")},
		{"Defaults", "UseLuclinHalflingFemale", "0", "", Second(Page::Display, "Halfling")},
		{"Defaults", "UseLuclinGnomeMale", "0", "", Check(Page::Display, "Gnome")},
		{"Defaults", "UseLuclinGnomeFemale", "0", "", Second(Page::Display, "Gnome")},
		{"Defaults", "UseLuclinIksarMale", "0", "", Check(Page::Display, "Iksar")},
		{"Defaults", "UseLuclinIksarFemale", "0", "", Second(Page::Display, "Iksar")},
		{"Defaults", "UseLuclinVahShirMale", "0", "", Check(Page::Display, "Vah Shir")},
		{"Defaults", "UseLuclinVahShirFemale", "0", "", Second(Page::Display, "Vah Shir")},
		{"Defaults", "UseLuclinElementals", "0",
			"1 = the elementals use the Luclin models (global5_chr.s3d, races 209 to 212); 0 = the classic\n"
			"race 75 elemental. Default: 0",
			Check(Page::Display, "Luclin elementals")},
		{"Defaults", "AllLuclinPcModelsOff", "0",
			"1 = no Luclin player models at all except the Vah Shir's, whatever the UseLuclin keys say;\n"
			"0 = the UseLuclin keys decide. Default: 0",
			Check(Page::Display, "All Luclin player models off")},
		{"Defaults", "LoadVeliousArmorsWithLuclin", "1",
			"1 = the Velious armor textures load even with Luclin models on; 0 = as eqgame does by default:\n"
			"with any Luclin model on (bar the Vah Shir's) they don't, and Velious armor shows as leather,\n"
			"chain or plate. Default: 1",
			Check(Page::Display, "Velious armor with Luclin models")},

		// ------------------------------------------------------------ Mouse
		{"Defaults", "InvertMouse", "0",
			"Invert Y Axis (Mouse tab). 1 = mouse look's up and down are flipped (push forward to look\n"
			"down); 0 = normal. Default: 0",
			Check(Page::Mouse, "Invert Y Axis")},
		{"Defaults", "LookSpring", "0",
			"Look Spring (Mouse tab). 1 = in first person the view springs back to level once you stop\n"
			"looking up or down; 0 = it stays where you left it. Default: 0",
			Check(Page::Mouse, "Look Spring")},
		{"Defaults", "MouseLook", "1",
			"Mouse Look (Mouse tab). 1 = holding the right button turns you and looks around; 0 = it\n"
			"doesn't. Default: 1",
			Check(Page::Mouse, "Mouse Look")},
		{"Defaults", "MouseSensitivity", "4",
			"Mouselook Sensitivity (Mouse tab), 1 to 8: how fast mouse look turns and looks up and down.\n"
			"4 = the usual speed, 1 = a quarter of it, 8 = twice it. Default: 4, as the real client starts",
			Range(Page::Mouse, "Mouselook Sensitivity", 1, 8)},
		{"Defaults", "MousePointerSpeedMod", "0",
			"/mousespeed, 0 to 10: how many times faster the mouse cursor moves. 0 and 1 = Windows' own\n"
			"speed. Default: 0",
			Under(NotOnWindow, Range(Page::Mouse, "Mouse cursor speed", 0, 10))},

		// ------------------------------------------------------------ Filters
		// The /filter switches, kept as they change and sent to the zone (OP_SetServerFilter).
		{"Filters", "GuildSay", "1",
			"Guild Chat (Filters tab). 1 = your guild's chat shows; 0 = it's filtered out. Default: 1",
			Check(Page::Filters, "Guild Chat")},
		{"Filters", "Socials", "1",
			"Socials (Filters tab). 1 = other people's emotes and socials (/dance, /wave...) show; 0 = they\n"
			"don't. Default: 1",
			Check(Page::Filters, "Socials")},
		{"Filters", "GroupSay", "1",
			"Group Chat (Filters tab). 1 = your group's chat shows; 0 = it's filtered out. Default: 1",
			Check(Page::Filters, "Group Chat")},
		{"Filters", "Shouts", "1", "Shouts (Filters tab). 1 = /shout shows; 0 = it's filtered out. Default: 1",
			Check(Page::Filters, "Shouts")},
		{"Filters", "Auctions", "1",
			"Auctions (Filters tab). 1 = /auction shows; 0 = it's filtered out. Default: 1",
			Check(Page::Filters, "Auctions")},
		{"Filters", "Ooc", "1",
			"Out of Character (Filters tab). 1 = /ooc shows; 0 = it's filtered out. Default: 1",
			Check(Page::Filters, "Out of Character")},
		{"Filters", "MyMisses", "1",
			"My Misses (Filters tab). 1 = your own misses show; 0 = they don't. Default: 1",
			Check(Page::Filters, "My Misses")},
		{"Filters", "OthersMisses", "0",
			"Others Misses (Filters tab). 1 = other people's misses show; 0 = they don't. Default: 0",
			Check(Page::Filters, "Others Misses")},
		{"Filters", "OthersHits", "1",
			"Others Hits (Filters tab). 1 = other people's hits show; 0 = they don't. Default: 1",
			Check(Page::Filters, "Others Hits")},
		{"Filters", "AttackerMissesMe", "1",
			"Attacker Missing Me (Filters tab). 1 = what attacks you and misses shows; 0 = it doesn't.\n"
			"Default: 1",
			Check(Page::Filters, "Attacker Missing Me")},
		{"Filters", "DamageShields", "0",
			"Damage Shields (Filters tab), the other way round from the tab's checkbox: 0 = damage shield\n"
			"hits show (the box ticked), 1 = they're hidden. Default: 0",
			Check(Page::Filters, "Hide Damage Shields")},
		{"Filters", "NpcSpells", "0",
			"NPC Spells (Filters tab), the other way round from the tab's checkbox: 0 = NPCs' spell casts\n"
			"show (the box ticked), 1 = they're hidden. Default: 0",
			Check(Page::Filters, "Hide NPC Spells")},
		{"Filters", "PcSpells", "0",
			"PC Spells (Filters tab): whose spell casts show. 0 = All, 1 = Off (none), 2 = Group (only\n"
			"your group's). Default: 0",
			Pick(Page::Filters, "PC Spells", PcSpells)},
		{"Filters", "BardSongs", "0",
			"Bard Songs (Filters tab): whose songs show. 0 = All, 1 = Me (only yours), 2 = Group, 3 = Off.\n"
			"Default: 0",
			Pick(Page::Filters, "Bard Songs", BardSongs)},
		{"Filters", "CriticalSpells", "0",
			"Critical Spells (Filters tab): whose critical blasts show. 0 = All, 1 = Me (only yours),\n"
			"2 = Off. Default: 0",
			Pick(Page::Filters, "Critical Spells", Criticals)},
		{"Filters", "CriticalMelee", "0",
			"Critical Melee (Filters tab): whose critical hits show. 0 = All, 1 = Me (only yours),\n"
			"2 = Off. Default: 0",
			Pick(Page::Filters, "Critical Melee", Criticals)},
		{"Filters", "ServerFilter", "0",
			"/serverfilter on|off. 1 = the server holds back the spell and combat messages your filters\n"
			"hide, instead of sending them for Gnomebrew to drop (kinder to a slow connection); 0 = it\n"
			"sends everything. Default: 0",
			Under(NotOnWindow, Check(Page::Filters, "Server filter"))},
		{"Filters", "BadWords", "0",
			"/filter badword: the bad word filter. 0 = on, 1 = off. Default: 0",
			Pick(Page::Filters, "Bad word filter", BadWords)},

		// ------------------------------------------------------------ Gnomebrew (ours)
		{"Paths", "EQDir", "",
			"The TAKP install folder Gnomebrew reads the art, sounds and zones from (eqfeart*.pak,\n"
			"eqtext.txt, uifiles, the .s3d files). Only the assets: eqgame.exe and eqclient.ini are never\n"
			"read. Required: while empty, the start screen asks for it. --eqdir overrides it. Read as\n"
			"Gnomebrew starts. Default: empty",
			Field(Page::Gnomebrew, Kind::EqDir, "TAKP install folder", true)},
		{"Login", "Server", "",
			"The login server CONNECT logs in to, as host:port (port 6000 if left out; eqhost.txt isn't\n"
			"read). While empty, CONNECT is greyed out. --login overrides it. Default: empty",
			Field(Page::Gnomebrew, Kind::LoginServer, "Login server")},
		{"Login", "User", "",
			"The account name the login screen fills in: the one you last logged in with. Default: empty",
			Hidden()},
		{"Display", "Renderer", "d3d11",
			"What draws the game. d3d11 = the graphics card (Direct3D 11); software = the CPU, about 60 fps\n"
			"at best. d3d11 falls back to software when Direct3D 11 or d3dcompiler_47.dll is missing\n"
			"(Gnomebrew.log says why). --renderer overrides it. Read as Gnomebrew starts. Default: d3d11",
			Pick(Page::Gnomebrew, "Renderer", Renderers, true)},
		{"Display", "VSync", "1",
			"1 = frames wait for the monitor's refresh, no tearing (d3d11 only); 0 = as many frames as the\n"
			"machine can draw. The debug menu (/debug) flips it too. Default: 1",
			Check(Page::Gnomebrew, "VSync")},
		{"Display", "Anisotropy", "16",
			"Anisotropic filtering: the ground, roads and walls stay sharp into the distance. 2, 4, 8 or\n"
			"16 = how far it goes; 0 = off, as eqgame. d3d11 only. Default: 16",
			Pick(Page::Gnomebrew, "Anisotropic filtering", Filterings)},
		{"Display", "AntiAliasing", "4",
			"Anti-aliasing (MSAA): smooth edges on models, buildings, leaves and fences. 2, 4 or 8 =\n"
			"samples a pixel, more being smoother and slower (Gnomebrew uses fewer if the graphics card\n"
			"can't); 0 = off, as eqgame. d3d11 only. Default: 4",
			Pick(Page::Gnomebrew, "Anti-aliasing", AntiAliasings)},
		{"Defaults", "EnableExtendedNameplateDistance", "1",
			"1 = names over heads show as far out as the zone is drawn (as TAKP's eqgame.dll and Zeal\n"
			"do); 0 = only within eqgame's own 70 units. Default: 1",
			Check(Page::Gnomebrew, "Names as far as the zone is drawn")},
		{"Defaults", "BuffTimers", "1",
			"1 = the time left on each icon in the buff window (2h, 14m, 35s), as Zeal shows; 0 = icons\n"
			"alone, as eqgame. Default: 1",
			Check(Page::Gnomebrew, "Buff timers")},
		{"Sound", "Music", "midi",
			"What plays the older zones' music (the XMI tunes before Luclin). midi = Windows' own MIDI\n"
			"synth, as the real client; sf2 = our own mix through the SoundFont below. The MP3 music\n"
			"and all the sounds always play through our mix. Read as Gnomebrew starts. Default: midi",
			Pick(Page::Gnomebrew, "Music plays through", MusicOuts, true)},
		{"Sound", "SoundFont", "synthus2.sf2",
			"The General MIDI bank Music=sf2 plays through: a file in the EQ folder, or a full path.\n"
			"synthusr.sf2 is used if it's missing. Read as Gnomebrew starts. Default: synthus2.sf2",
			Field(Page::Gnomebrew, Kind::File, "SoundFont", true)},
		{"Defaults", "CharSelectAnimWindow", "1",
			"1 = our Animations window at character select (not eqgame's): Combat only or All + emotes\n"
			"for what the character plays now and then, and every animation its model has, to play one.\n"
			"0 = no window. Read as Gnomebrew starts. Default: 1",
			Check(Page::Gnomebrew, "Character select's Animations window", true)},
		{"Defaults", "CharSelectEmotes", "0",
			"What the character at character select does now and then. 0 = eqgame's own picks for its\n"
			"class (combat moves, casting, the fidget); 1 = half of them are socials instead (/dance,\n"
			"/wave...). The Animations window's Combat only and All + emotes set it. Default: 0",
			Check(Page::Gnomebrew, "Character select plays emotes")},
		{"Defaults", "LastCharSel", "0",
			"The character select slot to start on (0 = the first); kept as you pick one. Default: 0",
			Hidden()},
		{"Defaults", "LoadOldSkeletons", "1",
			"1 = skeletons (race 60 and the like) use the old model from global_chr.s3d; 0 = the later one\n"
			"from global6_chr.s3d, as eqgame shows them. Ours, not eqgame's. Default: 1",
			Check(Page::Gnomebrew, "Old skeletons")},
		{"SinglePlayer", "Folder", "",
			"Where SINGLE PLAYER keeps its files: the server it downloads, its database (your characters)\n"
			"and its logs. Empty = a singleplayer-data folder next to Gnomebrew.exe; a relative path is\n"
			"taken from there too. Read as Gnomebrew starts. Default: empty",
			Under(SinglePlayer, Field(Page::Gnomebrew, Kind::Folder, "Folder", true))},
		{"SinglePlayer", "GM", "0",
			"1 = your SINGLE PLAYER account is a GM (status 255), so the server's # commands work. It also\n"
			"gets you into zones that need a flag (most Planes of Power) and prints [GM Debug] kill reports.\n"
			"0 = an ordinary player. Read as Gnomebrew starts, for the next time the server does. Default: 0",
			Check(Page::Gnomebrew, "GM (status 255)", true)},
		{"SinglePlayer", "KeepItemsOnDeath", "1",
			"1 = dying doesn't take your items and coin: you get up at your bind point with them, and the\n"
			"corpse left behind is empty, there to be resurrected for the experience (as under level 10).\n"
			"0 = from level 10 they go on the corpse, to run back for. SINGLE PLAYER only. Read as Gnomebrew\n"
			"starts, for the next time the server does. Default: 1",
			Check(Page::Gnomebrew, "Keep items on death", true)},
		{"SinglePlayer", "AutoAbilities", "1",
			"1 = while auto attack is on, the character you play uses its combat abilities by itself, as its\n"
			"bots do: the best of kick, bash, slam, backstab and the monk strikes, and Taunt as a warrior,\n"
			"paladin or shadow knight when your target is on somebody else. 0 = only when you click them.\n"
			"SINGLE PLAYER only. Default: 1",
			Check(Page::Gnomebrew, "Automatic combat abilities")},
		{"SinglePlayer", "EnhancedItemInfo", "1",
			"1 = the item display also says an item's value, a weapon's ratio (damage / delay), the level\n"
			"each class gets a scroll at, and what a spell or an item's effect does, as Zeal shows; 0 =\n"
			"eqgame's own text alone. SINGLE PLAYER only: any other server has eqgame's text. Default: 1",
			Check(Page::Gnomebrew, "Enhanced item and spell info")},
		{"SinglePlayer", "QuestJournal", "1",
			"1 = the item display says QUEST ITEM for what somebody wants handed in and Quest reward for what\n"
			"is only given, and a click on that opens the quest journal, as /journal does: who wants what, what\n"
			"to say, and where it all comes from. 0 = neither. SINGLE PLAYER only. Default: 1",
			Check(Page::Gnomebrew, "Quest journal")},
		{"SinglePlayer", "HideQuestSpoilers", "0",
			"1 = the quest journal only tells the phrases to say and the rewards when you ask it to, a page at a\n"
			"time. Its own Hide spoilers sets this too. Default: 0",
			Check(Page::Gnomebrew, "Hide quest spoilers")},
		{"SinglePlayer", "BundleFile", "",
			"A server bundle zip already on disk for SINGLE PLAYER to use instead of downloading one (for\n"
			"testing). Read as Gnomebrew starts. Default: empty",
			Field(Page::Gnomebrew, Kind::File, "Server bundle zip (testing)", true)},
		{"SinglePlayer", "BundleDir", "",
			"An unpacked server bundle for SINGLE PLAYER to use as it is (for testing). Read as Gnomebrew\n"
			"starts. Default: empty",
			Field(Page::Gnomebrew, Kind::Folder, "Server bundle folder (testing)", true)},
		{"SinglePlayer", "Release", "",
			"The server release SINGLE PLAYER runs: the one you last picked from its question, kept until\n"
			"you pick another (Gnomebrew writes it). Default: empty",
			Hidden()},
		{"SinglePlayer", "Account", "",
			"The local login SINGLE PLAYER made for you, its password and the database's, made the first\n"
			"time (the database won't open without DbPassword). Gnomebrew writes them. Default: empty",
			Hidden()},
		{"SinglePlayer", "Password", "", "", Hidden()},
		{"SinglePlayer", "Bots", "",
			"The bots you've made (/bot add), for /bot to list the ones that aren't in the game: name, class,\n"
			"race and last level seen. Gnomebrew writes it. Default: empty",
			Hidden()},
		{"SinglePlayer", "BotBuffs", "",
			"Which buffs you've told your bots to cast always or never (/bot buffs). Gnomebrew writes it.\n"
			"Default: empty",
			Hidden()},
		{"SinglePlayer", "BotGroups", "",
			"The groups of bots you've saved (/bot group save), each a name and its bots. Gnomebrew writes it.\n"
			"Default: empty",
			Hidden()},
		{"SinglePlayer", "DbPassword", "", "", Hidden()},

		// ------------------------------------------------------------ Debug
		{"Debug", "RecordPackets", "0",
			"1 = every zone session's packets are saved to replays\\<character>-<time>.eqr next to\n"
			"Gnomebrew.exe, to play back with --replay; 0 = nothing saved. Read as Gnomebrew starts.\n"
			"Default: 0",
			Check(Page::Debug, "Record packets", true)},
		// The debug menu's (/debug): kept as they change in it; these defaults are DebugMenu's own.
		{"Debug", "MenuOpen", "1",
			"1 = the debug menu (/debug) is open: its stat card and radar over the zone; 0 = closed.\n"
			"Default: 1",
			Check(Page::Debug, "Debug menu open")},
		{"Debug", "Folded", "ServerSync,Camera,Packets,Zone",
			"The stat card sections folded shut, comma separated, any of Performance, Movement,\n"
			"ServerSync, Camera, Network, Packets, Zone, Sound, Render, Target and Nearby. Default:\n"
			"ServerSync,Camera,Packets,Zone",
			Field(Page::Debug, Kind::Text, "Folded sections")},
		{"Debug", "Wireframe", "0", "1 = the triangles' outlines instead of the scene. Default: 0",
			Check(Page::Debug, "Wireframe")},
		{"Debug", "NoFog", "0", "1 = no fog: the zone drawn all the way out to its farthest clip. Default: 0",
			Check(Page::Debug, "No fog")},
		{"Debug", "CollisionWalls", "0", "1 = the collision walls near you outlined. Default: 0",
			Check(Page::Debug, "Collision walls")},
		{"Debug", "FloorMarker", "0", "1 = a marker on the floor under your feet. Default: 0",
			Check(Page::Debug, "Floor marker")},
		{"Debug", "NoOcclusionCulling", "0",
			"1 = also draw what the zone's occlusion culling would hide. Default: 0",
			Check(Page::Debug, "No occlusion culling")},
		{"Debug", "NoClipPlane", "0", "1 = no far clip plane, and no fog at all. Default: 0",
			Check(Page::Debug, "No clip plane")},
		{"Debug", "NoWeatherEffects", "0",
			"1 = no rain or snow, and the zone's own fog, sky and light instead of the weather's (the\n"
			"weather's sounds go on). Default: 0",
			Check(Page::Debug, "No weather effects")},
		{"Debug", "Vision", "-1",
			"How you see at night: -1 = your race's own, 0 = none, 1 = infravision, 2 = ultravision.\n"
			"Default: -1",
			Pick(Page::Debug, "Vision", Visions)},
		{"Debug", "AllSound", "1", "0 = no sound at all (the four below go off with it); 1 = on. Default: 1",
			Check(Page::Debug, "All sound")},
		{"Debug", "Music", "1", "0 = no music; 1 = on. Default: 1", Check(Page::Debug, "Music")},
		{"Debug", "ZoneAmbience", "1", "0 = none of the zone's ambient sounds; 1 = on. Default: 1",
			Check(Page::Debug, "Zone ambience")},
		{"Debug", "GameSounds", "1", "0 = no game sounds (doors, footsteps, creatures); 1 = on. Default: 1",
			Check(Page::Debug, "Game sounds")},
		{"Debug", "WeatherSounds", "1", "0 = no weather sounds (rain, wind, thunder); 1 = on. Default: 1",
			Check(Page::Debug, "Weather sounds")},
	};

	// A new file's sections, in order.
	constexpr const char *Sections[] = {"Paths", "Login", "Display", "SinglePlayer", "Sound", "Defaults", "Filters",
		"Debug"};

	// At the top of a new file.
	const char *const Header =
		"; Gnomebrew's settings. The start screen's OPTIONS screen edits this file: each of its settings\n"
		"; is a key here, and within each [section] the keys are in the screen's order. Its General,\n"
		"; Display, Mouse and Filters tabs are eqgame's Options window's, its controls in their places,\n"
		"; then the keys of eqgame's that the window has no control for (slash commands and ini keys).\n"
		"; Its Gnomebrew tab is ours, and Debug is the debug menu's.\n"
		";\n"
		"; Each key says what its values do and its default. Missing keys are added with their defaults\n"
		"; as Gnomebrew starts; lines it doesn't change (your own comments too) are kept as they are.\n"
		";\n"
		"; Two more sections have no place on OPTIONS:\n"
		"; [KeyMaps] (the Options window's Keyboard tab writes it as you bind keys): eqgame's\n"
		"; KEYMAP_<command>=key and KEYMAP_<command>_2=alternate, e.g. KEYMAP_FORWARD=w or\n"
		"; KEYMAP_HOT1=SHIFT+CONTROL+F1, NOKEY for none. A command with no key here has its default.\n"
		"; [TextColors] (optional; the Options window's Colors tab and /usercolor write it): the chat's\n"
		"; text color n, 1..72 as eqgame's, as User_<n>_Red, User_<n>_Green and User_<n>_Blue, 0..255.\n"
		"; All three, or the built-in color.\n";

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
	case Page::General: return "General";
	case Page::Display: return "Display";
	case Page::Mouse: return "Mouse";
	case Page::Filters: return "Filters";
	case Page::Gnomebrew: return "Gnomebrew";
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
	// A missing section goes in its place among the others, a missing key at the end of its section.
	const char *after = "";
	for (const char *section : Sections) {
		ini.AddSection(section, after);
		after = section;
	}
	bool added = false;
	for (const Setting &setting : Settings)
		added |= ini.Add(setting.section, setting.key, setting.value, setting.comment);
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
