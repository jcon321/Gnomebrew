#!/usr/bin/env python3
"""Write frontend/spell_texts.cpp: what every spell does, in finished text, from the server's data.

Why this exists
    The original client never says what a spell does. Everything needed to say it is on the server:
    the spells table it casts from, the rules that grow a spell with the caster's level, and the names
    of the items, pets, mounts, races and zones a spell mentions. So the whole text is written here, once,
    and compiled in. The client works nothing out: it looks a spell up by its id and shows the text.

When to run it
    After the server's database dump changes, or a wording below. The output is checked in (the
    release build doesn't have the server's repo), so look at its diff, then build and run the tests:

        tools/generate-spell-texts.py                       # the server's repo next to this one
        tools/generate-spell-texts.py --dump FILE.zip|FILE.sql

How it works
    1. read_tables   reads the tables out of the dump's text; no database has to be running.
                       spells_new  every spell, as the zone casts it (not the client's spells_en.txt)
                       items       id -> name, for what's summoned
                       pets        code -> NPC, npc_types its level, race and texture
                       horses      code -> kind, color and speed
                       races, zone names, for illusions, pets and teleports
    2. value, ticks  are the server's own formulas, copied from its source: how strong an effect is, and
                     how long a buff lasts, for a caster's level.
    3. Effect        puts one of a spell's 12 effects into words. WORDS has the wording for each kind
                     of effect (SPA); special() does those that need more than a number. This is the
                     only part that isn't the server's data: it has numbers, but no words for players.
    4. spell_texts   puts a spell together: its times, target, duration, resist, range, classes, effects.
    5. write_cpp     writes them all out as one C++ table, sorted by id.

    The text is the same for everyone. What grows says from what to what, "5 (L1) to 10 (L6)": from the
    lowest level a class gets the spell to the level it stops growing at.
"""

import argparse
import io
import re
import sys
import zipfile
from collections import Counter
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DUMP = REPO.parent / "my-eqmac-server/server/utils/sql/database_full/alkabor_latest.zip"
OUTPUT = REPO / "frontend/spell_texts.cpp"

HIGHEST_LEVEL = 65
LAST_SPELL = 3999  # the client's spells end here; the server has a few of its own after them
EFFECTS = 12
OUR_RUN = 0.7  # how fast a player runs (the server's rule Character:BaseRunSpeed)
CLASSES = "WAR CLR PAL RNG SHD DRU MNK BRD ROG SHM NEC WIZ MAG ENC BST".split()

# The columns wanted of each table. numbered() is the server's "effectid1" to "effectid12".
def numbered(name, count):
    return [f"{name}{i}" for i in range(1, count + 1)]


TABLES = {
    "spells_new": ["id", "name", "teleport_zone", "range", "aoerange", "cast_time", "recast_time"]
    + ["buffdurationformula", "buffduration", "goodEffect", "resisttype", "targettype", "zonetype"]
    + numbered("effectid", EFFECTS)
    + numbered("effect_base_value", EFFECTS)
    + numbered("max", EFFECTS)
    + numbered("formula", EFFECTS)
    + numbered("classes", len(CLASSES)),
    "items": ["id", "Name"],
    "pets": ["type", "petpower", "npcID", "petnaming", "monsterflag"],
    "npc_types": ["id", "level", "race", "texture"],
    "horses": ["filename", "gender", "texture", "mountspeed"],
    "races": ["id", "name"],
    "zone": ["short_name", "long_name"],
}


# ---------------------------------------------------------------------------------------------------
# 1. The dump.

TOKEN = re.compile(
    r"'((?:[^'\\]|\\.|'')*)'"  # a quoted string, with \' or '' for a quote in it
    r"|([^,()';\s]+)"  # a number or NULL
    r"|([()])"  # a row's start and end
)


def open_dump(path):
    """The dump as lines of text, and its name. The zip has several .sql files: the biggest is the one
    with the world in it, the others are the login, player and system tables."""
    if path.suffix != ".zip":
        return path.open(encoding="latin-1"), path.name
    archive = zipfile.ZipFile(path)
    biggest = max((f for f in archive.infolist() if f.filename.endswith(".sql")), key=lambda f: f.file_size)
    return io.TextIOWrapper(archive.open(biggest), encoding="latin-1"), Path(biggest.filename).name


def read_tables(dump, wanted):
    """{table: [{column: text}]}, from the CREATE TABLE lines (which columns there are, so one that's
    added can't shift ours) and the INSERT lines (mysqldump puts each on one line, with many rows)."""
    columns = {}
    rows = {table: [] for table in wanted}
    creating = None
    for line in dump:
        if match := re.match(r"CREATE TABLE `(\w+)`", line):
            creating = match.group(1)
            columns[creating] = []
        elif creating and (match := re.match(r"\s+`(\w+)` ", line)):
            columns[creating].append(match.group(1))
        elif line.startswith(")"):
            creating = None
        elif (match := re.match(r"INSERT INTO `(\w+)` VALUES ", line)) and match.group(1) in wanted:
            table = match.group(1)
            keep = [(columns[table].index(name), name) for name in wanted[table]]
            row = []
            for token in TOKEN.finditer(line, match.end()):
                string, bare, bracket = token.groups()
                if bracket == "(":
                    row = []
                elif bracket == ")":
                    if len(row) != len(columns[table]):
                        sys.exit(f"{table}: a row of {len(row)} values for {len(columns[table])} columns")
                    rows[table].append({name: row[i] for i, name in keep})
                elif string is not None:
                    row.append(re.sub(r"\\(.)|'(')", lambda m: m.group(1) or m.group(2), string))
                else:
                    row.append("" if bare == "NULL" else bare)
    for table in wanted:
        if not rows[table]:
            sys.exit(f"The dump has no rows for `{table}`")
    return rows


def number(text):
    return int(float(text)) if text else 0


class Spell:
    """A row of spells_new, with its numbers as numbers and its numbered columns as lists."""

    def __init__(self, row):
        def numbers(name, count):
            return [number(row[column]) for column in numbered(name, count)]

        self.id = number(row["id"])
        self.name = row["name"]
        self.code = row["teleport_zone"]  # where a teleport goes, or which pet or mount comes
        self.range, self.area = number(row["range"]), number(row["aoerange"])
        self.cast_ms, self.recast_ms = number(row["cast_time"]), number(row["recast_time"])
        self.duration_formula, self.duration = number(row["buffdurationformula"]), number(row["buffduration"])
        self.good = number(row["goodEffect"]) != 0
        self.resist, self.target, self.place = (number(row[c]) for c in ("resisttype", "targettype", "zonetype"))
        self.spa = numbers("effectid", EFFECTS)
        self.base = numbers("effect_base_value", EFFECTS)
        self.max = numbers("max", EFFECTS)
        self.formula = numbers("formula", EFFECTS)
        # The level each class gets it at, for those that do.
        self.levels = {c: l for c, l in zip(CLASSES, numbers("classes", len(CLASSES))) if 0 < l < 254}

    def first_level(self):
        """The lowest level it's cast at: 1 for what no class has (items and NPCs cast it)."""
        first = min(self.levels.values(), default=1)
        return first if first <= HIGHEST_LEVEL else 1


class Names:
    """The names a spell's numbers and codes stand for. Codes match in any case, as the database does."""

    def __init__(self, tables):
        self.spells = {number(row["id"]): row["name"] for row in tables["spells_new"]}
        self.items = {number(row["id"]): row["Name"] for row in tables["items"]}
        self.races = {number(row["id"]): row["name"] for row in tables["races"]} | UNNAMED_RACES
        self.zones = {row["short_name"].lower(): row["long_name"] for row in tables["zone"]}
        self.horses = {row["filename"].lower(): row for row in tables["horses"]}
        npcs = {row["id"]: row for row in tables["npc_types"]}
        # The pet that comes with no focus item (ZoneDatabase::GetPoweredPetEntry), and its NPC. A code
        # with more than one such row brings nothing.
        plain = [row for row in tables["pets"] if number(row["petpower"]) <= 0 and row["npcID"] in npcs]
        times = Counter(row["type"].lower() for row in plain)
        self.pets = {row["type"].lower(): row | npcs[row["npcID"]] for row in plain if times[row["type"].lower()] == 1}


# ---------------------------------------------------------------------------------------------------
# 2. The server's formulas.

HARM_TOUCH = (88, 2774, 2821)  # SPELL_HARM_TOUCH, SPELL_IMP_HARM_TOUCH and SPELL_HARM_TOUCH2


def ticks(spell, level):
    """How many 6 second ticks a buff lasts: CalcBuffDuration_formula (zone/spells.cpp). None: for ever."""
    formula, most = spell.duration_formula, spell.duration
    if formula >= 200:
        return formula
    if formula == 50:
        return None
    if formula in (1, 2, 3, 8, 9, 10, 11):
        lasts = {
            1: level // 2,
            2: 6 if level <= 1 else level // 2 + 5,
            3: level * 30,
            8: level + 10,
            9: level * 2 + 10,
            10: level * 3 + 10,
            11: level * 30 + 90,
        }[formula]
        return max(lasts, 1) if lasts < most else most
    if formula in (4, 5, 6, 7, 12):
        lasts = {4: 50, 5: 2, 6: level // 2 + 2, 7: level, 12: max(level // 4, 1)}[formula]
        return min(lasts, most) if most else lasts
    return 0


# Formulas that add so much for each level over another: {formula: (over, each)}. The first go the way
# the effect does (down, if its max is below its base), the symbols only up.
OVER_LEVEL = {111: (16, 6), 112: (24, 8), 113: (34, 10), 114: (44, 15)}
OVER_LEVEL_UP = {115: (15, 7), 116: (24, 10), 117: (34, 13), 118: (44, 20)}
OVER_50 = {124: 1, 125: 2, 126: 3, 127: 4, 128: 5, 129: 10, 130: 15, 131: 20}
# Those that lose so much with each tick the buff has been on.
FADING = {107: 1, 108: 2, 120: 5, 122: 12}
RANDOM = 123  # anything from the base to the max


def value(spell, effect, level, ticks_on=0):
    """An effect's strength: Mob::CalcSpellEffectValue_formula (zone/spell_effects.cpp)."""
    formula, base, most = spell.formula[effect], spell.base[effect], spell.max[effect]
    size = abs(base)
    way = -1 if most < base and most != 0 else 1
    if formula in (0, 100):
        result = size
    elif formula in (101, 102, 103, 104, 105, 109, 110):
        grown = {101: level // 2, 102: level, 103: level * 2, 104: level * 3, 105: level * 4, 109: level // 4, 110: level // 6}
        result = way * (size + grown[formula])
    elif formula in FADING:
        result = way * (size - FADING[formula] * ticks_on)
    elif formula in OVER_LEVEL:
        over, each = OVER_LEVEL[formula]
        result = way * (size + each * (level - over)) if level > over else size
    elif formula in OVER_LEVEL_UP:
        over, each = OVER_LEVEL_UP[formula]
        result = size + each * max(level - over, 0)
    elif formula == 119:
        result = size + level // 8
    elif formula == 121:
        result = size + level // 3
    elif formula in OVER_50:
        result = size + way * OVER_50[formula] * max(level - 50, 0)
    elif formula == RANDOM:
        result = most or size
    else:
        # Unholy Aura's harm touch has 14, but the server takes 10 (it adds the rest elsewhere).
        result = size + level * (10 if spell.id == 2821 else formula)
        if spell.id in HARM_TOUCH and level > 40:
            result += min(20 * (level - 40), 400)
    if most != 0:
        result = min(result, most) if way == 1 else max(result, most)
    return -result if base < 0 and result > 0 else result


# ---------------------------------------------------------------------------------------------------
# 3. The words.

# The kinds of effect are SPAs, and this is each one's wording, and how its number goes with it:
#   change   "Increase <words> by N", or Decrease for less than 0
#   reverse  the same the other way round
#   says     the words, with the number for a '#'
#   counter  "Add N <words> counters", "Cure N" for less than 0
#   level    the words, then "up to level <max>"
# The number's unit comes last. The SPAs are zone/spell_effects.cpp's and common/spdat.h's.
WORDS = {
    0: ("change", "Hitpoints", ""),
    1: ("change", "AC", ""),
    2: ("change", "Attack", ""),
    3: ("change", "Movement Speed", "%"),
    4: ("change", "Strength", ""),
    5: ("change", "Dexterity", ""),
    6: ("change", "Agility", ""),
    7: ("change", "Stamina", ""),
    8: ("change", "Intelligence", ""),
    9: ("change", "Wisdom", ""),
    10: ("change", "Charisma", ""),
    11: ("change", "Attack Speed", "%"),
    12: ("says", "Invisibility", ""),
    13: ("says", "See Invisible", ""),
    14: ("says", "Water Breathing", ""),
    15: ("change", "Mana", ""),
    18: ("says", "Pacify", ""),
    19: ("change", "Faction", ""),
    22: ("level", "Charm", ""),
    23: ("level", "Fear", ""),
    24: ("reverse", "Endurance", ""),
    25: ("says", "Bind to this place", ""),
    26: ("says", "Return to your bind point", ""),
    27: ("says", "Dispel Magic (strength #)", ""),
    28: ("says", "Invisibility to Undead", ""),
    29: ("says", "Invisibility to Animals", ""),
    30: ("level", "Aggro Radius of #", ""),
    31: ("level", "Mesmerize", ""),
    32: ("says", "Summon an Item", ""),
    33: ("says", "Summon a Pet", ""),
    35: ("counter", "Disease", ""),
    36: ("counter", "Poison", ""),
    40: ("says", "Invulnerability", ""),
    41: ("says", "Destroy the Target", ""),
    42: ("says", "Shadow Step", ""),
    44: ("says", "Lycanthropy", ""),
    46: ("change", "Fire Resist", ""),
    47: ("change", "Cold Resist", ""),
    48: ("change", "Poison Resist", ""),
    49: ("change", "Disease Resist", ""),
    50: ("change", "Magic Resist", ""),
    52: ("says", "Sense Undead", ""),
    53: ("says", "Sense Summoned", ""),
    54: ("says", "Sense Animals", ""),
    55: ("says", "Absorb # Melee Damage", ""),
    56: ("says", "Turn to True North", ""),
    57: ("says", "Levitate", ""),
    59: ("reverse", "Damage Shield", ""),
    61: ("says", "Identify an Item", ""),
    63: ("says", "Memory Blur (#% chance)", ""),
    64: ("level", "Spin and Stun", ""),
    65: ("says", "Infravision", ""),
    66: ("says", "Ultravision", ""),
    67: ("says", "Summon an Eye to see through", ""),
    68: ("says", "Reclaim Pet", ""),
    69: ("change", "Maximum Hitpoints", ""),
    71: ("says", "Summon an Undead Pet", ""),
    73: ("says", "Bind Sight", ""),
    74: ("says", "Feign Death", ""),
    75: ("says", "Speak through your Pet", ""),
    76: ("says", "Place a Sentinel", ""),
    77: ("says", "Locate your Corpse", ""),
    78: ("says", "Absorb # Spell Damage", ""),
    79: ("change", "Hitpoints", ""),
    81: ("says", "Resurrect, restoring #% experience", ""),
    82: ("says", "Summon a Player to you", ""),
    84: ("says", "Toss into the Air", ""),
    86: ("level", "Assist Radius of #", ""),
    87: ("change", "Magnification", "%"),
    89: ("change", "Size", "%"),
    90: ("says", "Ignore Pet", ""),
    91: ("says", "Summon a Corpse up to level #", ""),
    92: ("change", "Hate", ""),
    93: ("says", "Stop the Rain", ""),
    94: ("says", "Ends if you attack or cast", ""),
    95: ("says", "Sacrifice a Player", ""),
    96: ("says", "Silence", ""),
    97: ("change", "Maximum Mana", ""),
    98: ("change", "Attack Speed (Overhaste)", "%"),
    99: ("says", "Root", ""),
    100: ("change", "Hitpoints", ""),
    101: ("says", "Complete Heal", ""),
    102: ("says", "Immunity to Fear", ""),
    103: ("says", "Call your Pet to you", ""),
    105: ("says", "Prevent Gating", ""),
    106: ("says", "Summon your Warder", ""),
    108: ("says", "Summon a Familiar", ""),
    109: ("says", "Summon Items in a Bag", ""),
    110: ("change", "Archery", ""),
    111: ("change", "All Resists", ""),
    112: ("change", "Casting Level", ""),
    113: ("says", "Summon a Mount", ""),
    114: ("change", "Hate Generated", "%"),
    115: ("says", "Sate Hunger and Thirst", ""),
    116: ("counter", "Curse", ""),
    117: ("says", "Weapons count as Magical", ""),
    118: ("change", "Singing Skill", "%"),
    119: ("change", "Attack Speed (stacks past the haste cap)", "%"),
    120: ("says", "Healing received is #% of normal", ""),
    121: ("says", "Attackers heal # a hit", ""),
    124: ("change", "Spell Damage", "%"),
    125: ("change", "Healing", "%"),
    127: ("change", "Spell Haste", "%"),
    128: ("change", "Spell Duration", "%"),
    129: ("change", "Spell Range", "%"),
    130: ("change", "Hate from Spells", "%"),
    131: ("says", "#% chance to keep Reagents", ""),
    132: ("reverse", "Mana Cost", "%"),
    134: ("says", "Limit: Up to level #", ""),
    140: ("says", "Limit: Lasting # ticks or more", ""),
    141: ("says", "Limit: Instant spells", ""),
    142: ("says", "Limit: Level # and up", ""),
    147: ("says", "Heal by Percent", ""),
    151: ("says", "Suspend or bring back your Pet", ""),
    153: ("says", "Share out the Group's Hitpoints (#% lost)", ""),
    154: ("says", "Dispel a Detrimental Spell (strength #)", ""),
    156: ("says", "Cast your Illusions on Others", ""),
    157: ("says", "Spell Damage Shield of #", ""),
    158: ("says", "Reflect Spells (#% chance)", ""),
    159: ("change", "All Stats", ""),
    160: ("says", "Intoxicate unless Alcohol Tolerance is #", ""),
    161: ("says", "Take #% less Spell Damage", ""),
    162: ("says", "Take #% less Melee Damage", ""),
    163: ("says", "Avoid the next # Attacks or Spells", ""),
    164: ("says", "Sense Traps on a Chest", ""),
    165: ("says", "Disarm a Chest's Traps", ""),
}
NO_EFFECT = (254, 255)
BR = "<BR>"  # a line's end in the item display

TARGETS = {
    0: "None",
    1: "Line of Sight",
    2: "Group",
    3: "Group",
    41: "Group",
    4: "Area around Caster",
    5: "Single",
    6: "Self",
    8: "Area around Target",
    9: "Animal",
    10: "Undead",
    11: "Summoned",
    13: "Lifetap",
    14: "Pet",
    15: "Corpse",
    16: "Plant",
    17: "Giant",
    18: "Dragon",
    20: "Area Lifetap",
    24: "Area, Undead",
    25: "Area, Summoned",
    40: "Area, Friendly",
}
RESISTS = ["Unresistable", "Magic", "Fire", "Cold", "Poison", "Disease"]
PLACES = {1: "Only Outdoors", 2: "Only in Dungeons"}
AROUND_CASTER = (2, 3, 4, 24, 25, 40, 41)  # targets whose reach is the spell's area

ELEMENTAL, INVISIBLE_MAN = 75, 127  # races
UNNAMED_RACES = {142: "a Nearby Object", 143: "Tree"}  # "Unknown 142" in the table; common/races.h knows them
ELEMENTS = ["Earth", "Fire", "Water", "Air"]  # an elemental's textures
MOUNTS = {"0": ("Horse", ["Brown", "White", "Black", "Tan"]), "1": ("Drogmor", ["White", "Black", "Green", "Red"])}


def time_text(ms):
    """2.2s, 1m12s, 2h30m"""
    if ms < 60000:
        return f"{ms / 1000:.1f}".removesuffix(".0") + "s"
    seconds = ms // 1000
    parts = ((seconds // 3600, "h"), (seconds // 60 % 60, "m"), (seconds % 60, "s"))
    return "".join(f"{n}{unit}" for n, unit in parts if n)


def effect_name(spa):
    """What another effect speaks of this kind of effect as."""
    return WORDS[spa][1] if spa in WORDS else f"Effect {spa}"


def grown(spell, text_at):
    """What text_at(level) says from the spell's first level to where it stops changing: "10", or
    "5 (L1) to 10 (L6)"."""
    first = last = spell.first_level()
    for level in range(first + 1, HIGHEST_LEVEL + 1):
        if text_at(level) != text_at(last):
            last = level
    if first == last:
        return text_at(first)
    return f"{text_at(first)} (L{first}) to {text_at(last)} (L{last})"


class Effect:
    """One of a spell's effects, for its text()."""

    def __init__(self, names, spell, index):
        self.names, self.spell, self.index = names, spell, index
        self.spa, self.base, self.max = spell.spa[index], spell.base[index], spell.max[index]
        self.formula = spell.formula[index]
        self.first = spell.first_level()
        self.kind, self.words, self.unit = WORDS.get(self.spa, ("", "", ""))
        lasts = ticks(spell, HIGHEST_LEVEL)
        self.fades = self.formula in FADING and lasts is not None and lasts > 1

    def shown(self, worth, share=1):
        """The change a value makes. `share`: how much of a spell's AC counts, a third or a quarter."""
        if self.spa in (11, 98):  # attack speed goes from 100, no lower than stopped
            return max(worth, 0) - 100
        if self.spa == 89:  # size too
            return worth - 100
        if self.spa == 118:  # singing is in tenths
            return worth * 10
        return worth // share if worth >= 0 else -(-worth // share)

    def amount(self, share=1):
        def text(worth):
            return f"{abs(self.shown(worth, share))}{self.unit}"

        if self.formula == RANDOM and self.max and abs(self.max) != abs(self.base):
            return f"{abs(self.shown(self.base, share))} to {text(self.max)}"
        if self.fades:
            return text(value(self.spell, self.index, self.first, 1))
        return grown(self.spell, lambda level: text(value(self.spell, self.index, level)))

    def each_tick(self, share=1):
        """", 5 less each tick" for what fades."""
        if not self.fades:
            return ""
        one, two = (self.shown(value(self.spell, self.index, self.first, on), share) for on in (1, 2))
        if one == two:
            return ""
        return f", {abs(two - one)} {'more' if (two > one) == (one > 0) else 'less'} each tick"

    def up_to(self):
        return f" up to level {self.max}" if self.max > 0 else ""

    def only(self, what):
        return f"Limit: {'Not' if self.base < 0 else 'Only'} {what}"

    def spell_name(self, spell):
        return self.names.spells.get(spell) or f"spell {spell}"

    def pet(self):
        """": Level 6 Earth Elemental", or "" for one the database doesn't have."""
        pet = self.names.pets.get(self.spell.code.lower())
        if not pet:
            return ""
        text, race, texture = f": Level {pet['level']}", number(pet["race"]), number(pet["texture"])
        if pet["monsterflag"] != "0":
            return text + ", with the looks of a creature in the zone"
        # A warder's race is by its owner's (Mob::MakePoweredPet), and an animation has none to speak of.
        if pet["petnaming"] == "2" or race in (0, INVISIBLE_MAN):
            return text
        if race == ELEMENTAL and texture < len(ELEMENTS):
            text += " " + ELEMENTS[texture]
        return f"{text} {self.names.races[race]}"

    def mount(self):
        """": Brown Horse (Run Speed +150%)": how much faster than we run on foot."""
        horse = self.names.horses.get(self.spell.code.lower())
        if not horse:
            return ""
        kind, colors = MOUNTS[horse["gender"]]
        faster = round((float(horse["mountspeed"]) / OUR_RUN - 1) * 100)
        return f": {colors[number(horse['texture'])]} {kind} (Run Speed +{faster}%)"

    def zone(self):
        if self.spell.code == "same":
            return "elsewhere in this zone"
        return self.names.zones.get(self.spell.code.lower(), "another zone")

    def special(self):
        """The effects that take more than a wording and a number; "" for the rest."""
        spa, base, most = self.spa, self.base, self.max
        if spa == 3 and value(self.spell, self.index, self.first) <= -1000:
            return "Root"
        if spa == 20:
            return "Cure Blindness" if self.spell.good and self.spell.duration_formula == 0 else "Blindness"
        if spa == 21:
            return ("Stun for " + time_text(base) if base >= 100 else "Stun") + self.up_to()
        if spa in (32, 109):
            item = self.names.items.get(base)
            # Many are named "Summoned: Waterstone".
            return item and f"Summon Item{' in Bag' if spa == 109 else ''}: {item.removeprefix('Summoned: ')}"
        if spa in (33, 71, 106, 108):
            kind = {33: "Pet", 71: "Undead Pet", 106: "Warder", 108: "Familiar"}[spa]
            return self.pet() and f"Summon {kind}{self.pet()}"
        if spa == 58:
            return "Illusion: " + (self.names.races[base] if base > 0 else "the other Gender")
        if spa in (83, 88, 104, 145):
            return ("Evacuate to " if spa == 88 else "Teleport to ") + self.zone()
        if spa == 85:
            return "Add Melee Proc: " + self.spell_name(base)
        if spa == 113:
            return self.mount() and f"Summon Mount{self.mount()}"
        if spa == 123:
            return "Blocked by Screech Immunity" if base < 0 else "Screech Immunity"
        if spa == 135:
            return self.only(f"{RESISTS[abs(base)]} spells")
        if spa == 136:
            return self.only(f"spells with the target {TARGETS[abs(base)]}")
        if spa == 137:
            return self.only(f"spells that do: {effect_name(abs(base))}")
        if spa == 138:
            return "Limit: Beneficial spells" if base else "Limit: Detrimental spells"
        if spa == 139:
            return self.only(self.spell_name(abs(base)))
        if spa in (143, 144):
            return f"Limit: Cast time of {time_text(base)} or {'more' if spa == 143 else 'less'}"
        if spa == 147:
            return f"Heal {base}%" + (f", {most} at most" if most > 0 else "")
        if spa in (148, 149):  # how it stacks: the other spell's effect is number formula - 200
            does = "Blocks" if spa == 148 else "Replaces"
            other = self.formula - 200 if self.formula > 200 else self.formula + 1
            return f"{does} spells with {effect_name(base)} of {abs(most)} or less as effect {other}"
        if spa == 150:
            return "May save you from death, healing you " + ("fully" if base > 1 else "some")
        if spa == 152:
            lasts = f" for {time_text(most * 1000)}" if most > 0 else ""
            return "Summon " + (f"{base} Pets" if base > 1 else "a Pet") + lasts + self.pet()
        return ""

    def text(self):
        # CHA by nothing is a place kept empty, for how spells stack (IsBlankSpellEffect).
        if self.spa in NO_EFFECT or (self.spa == 10 and self.base == 0 and self.max == 0):
            return ""
        if special := self.special():
            return special
        if not self.kind:
            sys.exit(f"{self.spell.id} {self.spell.name}: no wording for SPA {self.spa}")
        first = value(self.spell, self.index, self.first, 1 if self.fades else 0)
        if self.kind in ("change", "reverse"):
            more = (self.shown(first) >= 0) == (self.kind == "change")
            # Hitpoints, mana and endurance go on each tick while it lasts (SPA 79's hitpoints, once).
            lasts = self.spa == 100 or (self.spell.duration_formula != 0 and self.spa in (0, 15, 24))
            text = f"{'Increase' if more else 'Decrease'} {self.words} by "
            if self.spa == 1:  # a spell's AC counts a third for these casters, a quarter for the others
                most, cloth = (self.amount(share) + self.each_tick(share) for share in (4, 3))
                return text + (most if most == cloth else f"{most}; NEC WIZ MAG ENC by {cloth}")
            return text + self.amount() + (" per tick" if lasts else "") + self.each_tick()
        if self.kind == "counter":
            amount = self.amount()
            return f"{'Cure' if first < 0 else 'Add'} {amount} {self.words} counter{'' if amount == '1' else 's'}{self.each_tick()}"
        text = self.words.replace("#", self.amount()) if "#" in self.words else self.words
        return text + (self.up_to() if self.kind == "level" else "")


# ---------------------------------------------------------------------------------------------------
# 4. A spell.

def duration_text(spell):
    first = ticks(spell, spell.first_level())
    if first is None:
        return "Permanent"
    if first == 0:
        return "Instant"
    return grown(spell, lambda level: time_text(ticks(spell, level) * 6000))


def reach_lines(spell):
    lines = ["Target: " + TARGETS.get(spell.target, f"Type {spell.target}"), "Duration: " + duration_text(spell)]
    if not spell.good:  # what helps isn't resisted
        lines.append("Resist: " + (RESISTS[spell.resist] if spell.resist < len(RESISTS) else f"Type {spell.resist}"))
    reach = spell.area if spell.target in AROUND_CASTER and spell.area > 0 else spell.range
    if reach > 0 and spell.target != 6:  # 6: ourselves
        lines.append(f"Range: {reach}")
    if spell.place in PLACES:
        lines.append(PLACES[spell.place])
    return lines


def spell_texts(names, spell):
    """The fields of a SpellTexts::Spell, each a list of lines (<BR> ends one, but for the classes, which
    go into an item's own line too)."""
    effects = ((i + 1, Effect(names, spell, i).text()) for i in range(EFFECTS))
    return [
        ["Cast Time: " + time_text(spell.cast_ms) + BR],
        ["Recast Time: " + time_text(spell.recast_ms) + BR] if spell.recast_ms > 0 else [],
        [line + BR for line in reach_lines(spell)],
        ["Class: " + " ".join(f"{c} ({level})" for c, level in spell.levels.items())] if spell.levels else [],
        [f"&nbsp;&nbsp;{i}: {escaped(text)}{BR}" for i, text in effects if text],
    ]


# ---------------------------------------------------------------------------------------------------
# 5. The C++.

def escaped(text):
    """For the item display's text, which is marked up (STML)."""
    return text.replace("&", "&AMP;").replace("<", "&LT;").replace(">", "&GT;")


def quoted(text):
    if not text.isascii() or not text.isprintable():
        sys.exit(f"Not plain ASCII, which this doesn't write: {text!r}")
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_cpp(path, dump_name, spells, names):
    out = [
        "// Generated by tools/generate-spell-texts.py: don't edit, change that and run it again (it says how).",
        f"// All {len(spells)} spells, from the server's {dump_name}.",
        "",
        '#include "spell_texts.h"',
        "",
        "#include <algorithm>",
        "#include <iterator>",
        "",
        "namespace",
        "{",
        "\t// By id. The fields are SpellTexts::Spell's: cast, recast, reach, classes, effects.",
        "\tconstexpr SpellTexts::Spell Spells[] = {",
    ]
    for spell in spells:
        out.append(f"\t\t// {spell.name}".rstrip())
        out.append(f"\t\t{{{spell.id},")
        for lines in spell_texts(names, spell):
            literals = [quoted(line) for line in lines] or ['""']
            out += [f"\t\t\t{literal}" for literal in literals[:-1]] + [f"\t\t\t{literals[-1]},"]
        out.append("\t\t},")
    out += [
        "\t};",
        "}",
        "",
        "const SpellTexts::Spell *SpellTexts::Find(int id)",
        "{",
        "\tconst Spell *at = std::lower_bound(std::begin(Spells), std::end(Spells), id,",
        "\t\t[](const Spell &spell, int wanted) { return spell.id < wanted; });",
        "\treturn at != std::end(Spells) && at->id == id ? at : nullptr;",
        "}",
        "",
    ]
    path.write_text("\n".join(out), encoding="ascii")


def main():
    parser = argparse.ArgumentParser(description="Write frontend/spell_texts.cpp from the server's database dump.")
    parser.add_argument("--dump", type=Path, default=DUMP)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    args = parser.parse_args()

    dump, dump_name = open_dump(args.dump)
    with dump:
        tables = read_tables(dump, TABLES)
    names = Names(tables)
    spells = sorted((Spell(row) for row in tables["spells_new"]), key=lambda spell: spell.id)
    spells = [spell for spell in spells if 0 < spell.id <= LAST_SPELL]
    write_cpp(args.output, dump_name, spells, names)
    print(f"{args.output}: {len(spells)} spells")


if __name__ == "__main__":
    main()
