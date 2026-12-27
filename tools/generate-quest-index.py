#!/usr/bin/env python3
"""Work out every quest from the server's Lua scripts and its database: who wants which items, who gives what
for them, what to say to whom, and where the items come from.

Why this exists
    For the QUEST ITEM label and the quest journal (SINGLE PLAYER only). Neither the client nor the server's
    data knows what a quest is: the database's questitemflag is set on 11 items, spells mostly. What there is,
    is each NPC's script. So the scripts are run here, with nobody there (lua_quests.py), every way they can go.

When to run it
    After the server's quests or its database dump change:

        tools/generate-quest-index.py                       # writes frontend/quest_data.cpp; commit that
        tools/generate-quest-index.py --output DIR          # and DIR/quests.json and DIR/report.txt
        tools/generate-quest-index.py --show "Tearon Bleanix"   # one NPC's, to compare with its script

How it works
    1. read_world     the names and places out of the dump: items, NPCs and where they spawn, factions, zones,
                      and where items come from (loot, merchants, the ground, foraging, fishing, recipes).
    2. Game           what the server's Lua functions mean here: check_turn_in is a condition, QuestReward,
                      Faction, Say... are things done under one. The rest is ignored.
    3. run_script     runs a script's handlers (event_say, event_trade...), and an encounter's registered ones,
                      for the NPC it belongs to. It gives a tree: conditions, and what's done under each.
    4. main           checks that every item number a script's text hands in or rewards is in what was worked
                      out (literal_ids), and writes it all. What isn't, and each script that couldn't be
                      followed, is in the report: read it after the scripts change.
    5. Journal        makes the client's tables of it (frontend/quest_data.h): each script's tree as steps, one
                      for each different set of conditions. How the pages look is the client's (quest_journal.cpp).
"""

import argparse
import json
import re
import sys
import unicodedata
from collections import Counter, defaultdict
from pathlib import Path

from lua_quests import Builtin, Choice, Lua, LuaError, Node, Parser, Scope, Sym, Table, Thing, choice, set_later, text_of, unknown
from server_dump import DUMP, SERVER, open_dump, read_tables

QUESTS = SERVER / "quests"
CPP = Path(__file__).resolve().parent.parent / "frontend/quest_data.cpp"
SOURCES = 12  # NPCs named for an item's loot, the likeliest first

TABLES = {
    "items": ["id", "Name", "nodrop", "norent", "bagslots"],
    "npc_types": ["id", "name", "level", "loottable_id", "merchant_id"],
    "spawn2": ["zone", "spawngroupID", "x", "y"],
    "spawnentry": ["spawngroupID", "npcID"],
    "loottable_entries": ["loottable_id", "lootdrop_id", "probability"],
    "lootdrop_entries": ["lootdrop_id", "item_id", "chance"],
    "merchantlist": ["merchantid", "item"],
    "ground_spawns": ["zoneid", "item"],
    "forage": ["zoneid", "Itemid"],
    "fishing": ["zoneid", "Itemid"],
    "tradeskill_recipe": ["id", "name", "tradeskill", "nofail", "enabled"],
    "tradeskill_recipe_entries": ["recipe_id", "item_id", "successcount", "componentcount", "iscontainer"],
    "starting_items": ["itemid"],
    "faction_list": ["id", "name"],
    "zone": ["short_name", "long_name", "zoneidnumber"],
}
QUEST_COMBINE = 75  # tradeskill_recipe.tradeskill of a combine that takes no skill, in a quest's own container

STANDINGS = ["", "Ally", "Warmly", "Kindly", "Amiably", "Indifferent", "Apprehensive", "Dubious", "Threatening", "Scowls"]
# CalculateFaction (server/common/faction.cpp): the least points of each, best first.
STANDING_POINTS = [1100, 750, 500, 100, 0, -100, -500, -750, -99999]
CLASSES = ["", "Warrior", "Cleric", "Paladin", "Ranger", "Shadowknight", "Druid", "Monk", "Bard", "Rogue", "Shaman",
           "Necromancer", "Wizard", "Magician", "Enchanter", "Beastlord"]
RACES = {1: "Human", 2: "Barbarian", 3: "Erudite", 4: "Wood Elf", 5: "High Elf", 6: "Dark Elf", 7: "Half Elf", 8: "Dwarf",
         9: "Troll", 10: "Ogre", 11: "Halfling", 12: "Gnome", 128: "Iksar", 130: "Vah Shir", 330: "Froglok"}


# ---------------------------------------------------------------------------------------------------
# 1. The database.

class World:
    def __init__(self, tables, in_scripts=frozenset()):
        """`in_scripts`: the numbers in the scripts, for the NPCs that only a script brings."""
        number = lambda text: int(float(text or 0))
        self.items = {number(r["id"]): r["Name"] for r in tables["items"]}
        self.factions = {number(r["id"]): r["name"] for r in tables["faction_list"]}
        self.zones = {r["short_name"].lower(): r["long_name"] for r in tables["zone"]}
        zone_ids = {number(r["zoneidnumber"]): r["short_name"].lower() for r in tables["zone"]}
        self.zone_ids = {short: id for id, short in zone_ids.items()}
        self.npcs = {number(r["id"]): r for r in tables["npc_types"]}
        group_zones, group_places = defaultdict(set), defaultdict(set)
        for r in tables["spawn2"]:
            group_zones[r["spawngroupID"]].add(r["zone"].lower())
            group_places[r["spawngroupID"]].add((r["zone"].lower(), round(float(r["y"])), round(float(r["x"]))))
        self.spawns, self.places = defaultdict(set), defaultdict(set)  # NPC -> zones; -> (zone, y, x), as /loc says them
        for r in tables["spawnentry"]:
            self.spawns[number(r["npcID"])] |= group_zones[r["spawngroupID"]]
            self.places[number(r["npcID"])] |= group_places[r["spawngroupID"]]
        self.by_name = defaultdict(list)  # as a script's file is called
        for id, r in self.npcs.items():
            self.by_name[r["name"].replace("`", "-").lower()].append(id)

        drops = defaultdict(list)
        for r in tables["lootdrop_entries"]:
            drops[r["lootdrop_id"]].append((number(r["item_id"]), float(r["chance"])))
        table_items = defaultdict(dict)
        for r in tables["loottable_entries"]:
            for item, chance in drops[r["lootdrop_id"]]:
                chance *= float(r["probability"]) / 100
                if chance > table_items[r["loottable_id"]].get(item, 0):
                    table_items[r["loottable_id"]][item] = chance
        sold = defaultdict(set)
        for r in tables["merchantlist"]:
            sold[r["merchantid"]].add(number(r["item"]))
        self.dropped, self.sold = defaultdict(dict), defaultdict(set)
        self.brought = {}  # (name, zone) of an NPC only a script brings -> its number
        for id, r in self.npcs.items():
            # A script's NPC has no spawn point: its number says its zone (12005 is in zone 12).
            brought = [zone_ids[id // 1000]] if not self.spawns[id] and id in in_scripts and id // 1000 in zone_ids else []
            for zone in brought:
                self.brought[self.npc_name(id), zone] = id
            for zone in self.spawns[id] or brought:
                for item, chance in table_items.get(r["loottable_id"], {}).items():
                    key = (self.npc_name(id), zone)
                    self.dropped[item][key] = max(chance, self.dropped[item].get(key, 0))
                if number(r["merchant_id"]):
                    for item in sold[r["merchant_id"]]:
                        self.sold[item].add((self.npc_name(id), zone))
        self.found = defaultdict(set)  # item -> (how, zone)
        for r in tables["starting_items"]:
            self.found[number(r["itemid"])].add(("start", ""))
        for table, how, column in (("ground_spawns", "ground", "item"), ("forage", "forage", "Itemid"), ("fishing", "fishing", "Itemid")):
            for r in tables[table]:
                self.found[number(r[column])].add((how, zone_ids.get(number(r["zoneid"]), "any")))
        self.recipes = {}
        for r in tables["tradeskill_recipe"]:
            if number(r["enabled"]):
                self.recipes[r["id"]] = {"name": r["name"], "skill": number(r["tradeskill"]), "nofail": number(r["nofail"]), "makes": [], "takes": [], "in": []}
        for r in tables["tradeskill_recipe_entries"]:
            if recipe := self.recipes.get(r["recipe_id"]):
                for kind, column in (("makes", "successcount"), ("takes", "componentcount")):
                    if n := number(r[column]):
                        recipe[kind].append([number(r["item_id"]), n])
                if number(r["iscontainer"]):
                    recipe["in"].append(number(r["item_id"]))

    def npc_name(self, id):
        return self.npcs[id]["name"].lstrip("#").replace("_", " ").strip() if id in self.npcs else f"NPC {id}"

    def zone_name(self, short):
        return self.zones.get(short, short)


# ---------------------------------------------------------------------------------------------------
# 2. The server's functions.

def numbers(value):
    """The item numbers a value may be: [1], or [1, 2] when it's any of them."""
    return [v for v in (value.values if isinstance(value, Choice) else [value]) if isinstance(v, int) and not isinstance(v, bool) and v > 0]


def amount(value):
    """A number, or how an unknown one reads ("random 1-10")."""
    return value if isinstance(value, (int, float)) and not isinstance(value, bool) else 0 if value is None else text_of(value)


class Game:
    """What the scripts ask of the game, and tell it."""

    def __init__(self, world):
        self.world, self.encounters = world, defaultdict(list)
        self.npc = 0  # whose script it is; 0 not known, or a door's or the player's

    def globals(self, lua):
        class Events(Table):  # Event.trade -> "event_trade"
            def get(self, key):
                return "event_" + key
        return {"eq": Thing("eq"), "Event": Events()}

    def module(self, lua, name):
        """The helper modules whose functions mean something here; None to run the module itself."""
        if name in ("string_ext", "client_ext", "mob_ext", "npc_ext", "entity_list_ext", "general_ext", "bit", "directional"):
            return True  # they add to the game's things, which `method` answers for
        if name != "items":
            return None

        def check_turn_in(npc=None, trade=None, wants=None, *_):
            if not isinstance(wants, Table):
                return Sym("turn-in", cond=("other", "hands in something"))
            slots = [numbers(wants.get(f"item{i}")) for i in range(1, 5)]
            for i in range(1, 5):
                if unknown(v := wants.get(f"item{i}")) and not numbers(v):
                    lua.notes.append(f"check_turn_in: item{i} isn't known")
            coin = sum(n * v for n, v in ((1, wants.get("copper")), (10, wants.get("silver")), (100, wants.get("gold")), (1000, wants.get("platinum")))
                       if isinstance(v, (int, float)))
            items = tuple(slot[0] if len(slot) == 1 else tuple(slot) for slot in slots if slot)
            return Sym("turn-in", cond=("turnin", items, coin))

        def count_handed_item(npc=None, trade=None, wants=None, least=1, *_):
            items = tuple(v for v in wants.items.values() for v in numbers(v)) if isinstance(wants, Table) else ()
            if not items:
                lua.notes.append("count_handed_item: the items aren't known")
            cond = ("anyof", items, least if isinstance(least, int) else 1)

            def ask(op, other):
                none = op == "==" and other == 0 or op == "<" and other == 1 or op == "<=" and other == 0
                return ("not", cond) if none else cond
            sym = Sym("count", ask)
            sym.counts = True
            return sym
        return Table({"check_turn_in": Builtin(check_turn_in), "count_handed_item": Builtin(count_handed_item),
                      "return_items": Builtin(lambda *_: Sym("returned", cond=("other", "something it doesn't want")))})

    def field(self, lua, thing, key):
        if thing.kind == "eq":  # eq.name(...)
            return Builtin(lambda *args: self.method(lua, thing, key, list(args)))
        if thing.kind == "event":
            return {"self": Thing("npc"), "other": Thing("player"), "killer": Thing("player"), "owner": Thing("player"),
                    "message": Sym("message", self.said), "trade": Thing("trade"), "client": Thing("player")}.get(key, Sym(text_of(key)))
        if thing.kind == "globals":
            name = text_of(key)
            return Sym(name, lambda op, other: ("global", name, op, amount(other) if not isinstance(other, str) else other))
        if thing.kind == "item":
            return True if key == "valid" else Sym(text_of(key))
        if thing.kind == "trade" and (unknown(key) or text_of(key).startswith("item")):
            return Thing("item")
        if thing.kind == "trade":
            coin = key in ("copper", "silver", "gold", "platinum")
            return Sym(text_of(key), (lambda op, other: ("other", f"{key} handed in {op} {text_of(other)}")) if coin else None)
        return Sym(f"{thing.name}.{text_of(key)}")

    def said(self, op, what):
        return ("not", ("say", text_of(what))) if op == "~=" else ("say", text_of(what))

    def asked(self, name, names=None):
        def named(value):
            return names[value] if isinstance(value, int) and names and value in (names if isinstance(names, dict) else range(len(names))) else amount(value) if not isinstance(value, str) else value
        return lambda op, other: (name, op, named(other))

    def method(self, lua, thing, name, args):
        arg = lambda i: args[i] if i < len(args) else None
        if name == "GetID" and thing.kind == "item":  # handed in, without check_turn_in
            return Sym("the item", lambda op, other: (lambda cond: ("not", cond) if op == "~=" else cond)(
                ("turnin", tuple(numbers(other)), 0) if op in ("==", "~=") and numbers(other) else ("other", f"the item {op} {text_of(other)}")))
        if name == "Faction" and thing.kind != "eq":
            for id in numbers(arg(1)):
                lua.do("faction", id, amount(arg(2)))
            return None
        if name == "QuestReward":
            return self.reward(lua, args)
        if name in ("SummonCursorItem", "SummonItem"):
            if ids := numbers(arg(0)):
                lua.do("give", ids, arg(1) if isinstance(arg(1), int) else 0)
            elif arg(0) not in (None, 0):
                lua.notes.append(f"{name}: the item isn't known")
            return None
        if name in ("GetFactionValue", "GetCharacterFactionLevel", "GetModCharacterFactionLevel"):
            return Sym("faction", lambda op, other: ("standing", op, amount(other)))
        if name in ("GetFaction", "GetFactionLevel"):
            return Sym("faction", lambda op, other: ("faction", op, amount(other)))
        if name == "HasItem":
            return Sym("has item", lambda op, other: ("has", numbers(arg(0))), ("has", numbers(arg(0))))
        if name in ("AddEXP", "AddLevelBasedExp") and thing.kind != "npc":
            lua.do("experience", amount(arg(0)))
            return None
        if name in ("AddMoneyToPP", "GiveCash"):
            lua.do("coin", self.copper([arg(i) for i in range(4)]))
            return None
        if name == "SetZoneFlag":
            lua.do("zoneflag", amount(arg(0)))
            return None
        if name in ("Say", "Emote", "Shout"):
            said = [text_of(v).strip() for v in (arg(0).values if isinstance(arg(0), Choice) else [arg(0)])]
            if thing.kind != "player" and any(said):
                lua.do({"Say": "say", "Emote": "emote", "Shout": "shout"}[name], *said)  # more than one: any of them
            return None
        if name == "Message" and thing.kind != "npc":
            lua.do("text", text_of(arg(1)).strip())
            return None
        if name in ("GetCleanName", "GetName") and thing.kind == "player":
            return "<name>"
        if name in ("GetCleanName", "GetName") and thing.kind == "npc":
            return self.world.npc_name(self.npc) if self.npc else Sym("its name")
        if name == "GetNPCTypeID" and thing.kind == "npc" and self.npc:
            return self.npc
        if name == "Class" and thing.kind == "player":
            return Sym("<class>", self.asked("class"))
        if name == "Race" and thing.kind == "player":
            return Sym("<race>", self.asked("race"))
        if thing.kind == "player" and name in ("GetClass", "GetRace", "GetBaseRace", "GetLevel", "GetDeity", "GetGender"):
            kind = name.removeprefix("Get").replace("Base", "").lower()
            return Sym(f"<{kind}>", self.asked(kind, {"class": CLASSES, "race": RACES}.get(kind)))
        if thing.kind == "eq":
            return self.eq(lua, name, args)
        if name.startswith(("Is", "Has", "Check")) or name in ("Charmed", "Valid", "CanTalk", "KeyRingCheck"):
            return Sym(name, cond=("other", f"{thing.name}:{name}({', '.join(text_of(a) for a in args)})"))
        return Sym(f"{thing.name}:{name}", lambda op, other: ("other", f"{thing.name}:{name}() {op} {text_of(other)}"))

    def eq(self, lua, name, args):
        arg = lambda i: args[i] if i < len(args) else None
        if name == "ChooseRandom":
            return choice(args) if args else None
        if name == "get_qglobals":
            return Thing("globals")
        if name == "set_global":
            lua.do("global", text_of(arg(0)), text_of(arg(1)))
            return None
        if name == "delete_global":
            lua.do("global", text_of(arg(0)), None)
            return None
        if name == "is_content_flag_enabled":
            return Sym(name, cond=("era", text_of(arg(0))))
        if re.fullmatch(r"is_(the_|planes_|current_)?\w+_enabled", name):
            return Sym(name, cond=("era", name[3:-8].removeprefix("the_").replace("_", " ")))
        if name in ("unique_spawn", "spawn2"):
            for id in numbers(arg(0)):
                lua.do("spawn", id)
            return Sym("spawned")
        if name == "register_npc_event":
            for id in numbers(arg(2)):
                self.encounters[id].append((arg(1), arg(3)))
            return None
        if name in ("get_entity_list", "get_initiator", "get_owner"):
            return Thing("entities")
        return Sym(f"eq.{name}")

    def copper(self, coins):
        """Copper, silver, gold and platinum as copper; any of them unknown, as it reads."""
        coins = [amount(c) for c in coins]
        if all(isinstance(c, (int, float)) for c in coins):
            return int(sum(c * n for c, n in zip(coins, (1, 10, 100, 1000))))
        return ", ".join(f"{c} {unit}" for c, unit in zip(coins, ("copper", "silver", "gold", "platinum")) if c)

    def reward(self, lua, args):
        """QuestReward(npc, copper, silver, gold, platinum, item, exp, faction) or (npc, {items = {..}, exp = ..})."""
        table = args[1] if len(args) > 1 and isinstance(args[1], Table) else None
        if table:
            coins = [table.get(c) for c in ("copper", "silver", "gold", "platinum")]
            items = [table.get("itemid")] + (list(table.get("items").items.values()) if isinstance(table.get("items"), Table) else [table.get("items")])
            exp = table.get("exp")
        else:
            args = args[1:] + [None] * 7
            coins, items, exp = args[:4], [args[4]], args[5]
        for item in items:
            if ids := numbers(item):
                lua.do("give", ids, 0)
            elif item not in (None, 0):
                lua.notes.append("QuestReward: the item isn't known")
        if coin := self.copper(coins):
            lua.do("coin", coin)
        if exp := amount(exp):
            lua.do("experience", exp)


# ---------------------------------------------------------------------------------------------------
# 3. The scripts.

ALWAYS = ("event_say", "event_trade")  # what a player does; of the rest, only those that give something
OTHERS = ("event_proximity_say", "event_click_door", "event_signal", "event_timer", "event_death_complete", "event_death", "event_spawn",
          "event_combat", "event_enter", "event_enter_zone", "event_waypoint_arrive", "event_hp", "event_loot", "event_player_pickup")
GIVES = {"give", "zoneflag", "global", "coin", "experience"}

modules = {}


def load_module(name):
    if name not in modules:
        path = QUESTS / "lua_modules" / f"{name}.lua"
        modules[name] = Parser(path.read_text(encoding="latin-1")).chunk() if path.exists() else None
    return modules[name]


def walk(node, above=()):
    """(effect, the conditions above it) of everything done."""
    here = above + ((node.cond,) if node.cond else ())
    for did in node.does:
        if isinstance(did, Node):
            yield from walk(did, here)
        else:
            yield did, here


def atoms(cond):
    if cond[0] in ("and", "or"):
        for c in cond[1]:
            yield from atoms(c)
    elif cond[0] == "not":
        yield from atoms(cond[1])
    else:
        yield cond


def ids_in(node):
    """The item numbers handed in, and those given."""
    wanted, given = set(), set()
    for did, above in walk(node):
        if did[0] == "give":
            given.update(did[1])
        for cond in above:
            for atom in atoms(cond):
                if atom[0] in ("turnin", "anyof"):
                    for slot in atom[1]:
                        wanted.update(slot if isinstance(slot, tuple) else (slot,))
    return wanted, given


class Script:
    def __init__(self, path):
        self.path = path.relative_to(QUESTS).as_posix()
        self.zone = self.path.split("/")[0]
        self.runs = []   # (npc id or 0, {handler: Node})
        self.notes = []


def handlers(lua, game, npc, functions):
    """{handler: what it does} of one NPC's."""
    game.npc = npc
    done = {}
    for name, function in functions:
        if name not in ALWAYS + OTHERS or function is None:
            continue
        lua.node, lua.trail, lua.steps = Node(), [], 0
        lua.depth, lua.frames = 0, []
        try:
            lua.call(function, [Thing("event")])
        except (LuaError, RecursionError) as e:
            lua.notes.append(f"{name}: {e}")
        finally:  # what it set doesn't last to the next
            for container, key, old in reversed(lua.trail or []):
                container.pop(key, None) if type(old) is object else container.__setitem__(key, old)
        node = lua.node.tidy()
        kinds = {did[0] for did, _ in walk(node)}
        if node.does and (name in ALWAYS or kinds & GIVES):
            if name in done:
                done[name].does.extend(node.does)
            else:
                done[name] = node
    for node in done.values():
        # Taken in one place, answered in another (counted first): only the answer's told.
        told = {a for did, above in walk(node) if did[0] != "taken" for c in above for a in handed(c)}
        for branch in [n for n in branches(node) if n.does == [("taken",)] and handed(n.cond) <= told]:
            branch.does = []
        drop_empty(node)
    return done


def branches(node):
    for did in node.does:
        if isinstance(did, Node):
            yield did
            yield from branches(did)


def drop_empty(node):
    for did in node.does:
        if isinstance(did, Node):
            drop_empty(did)
    node.does = [d for d in node.does if not isinstance(d, Node) or d.does]


def handed(cond):
    """What has to be handed in for it, not what mustn't."""
    if cond[0] in ("and", "or"):
        return {a for c in cond[1] for a in handed(c)}
    return {cond} if cond[0] in ("turnin", "anyof") else set()


def run_script(path, world):
    script = Script(path)
    game = Game(world)
    lua = Lua(game, load_module)
    try:
        body = Parser(path.read_text(encoding="latin-1")).chunk()
        lua.trail = None
        lua.frames = [[]]
        own = Scope(lua.globals)
        lua.block(body, own)
        for name in set_later(body):  # by now it can be anything
            for scope in (own.names, lua.globals.names):
                if name in scope and (scope[name] is None or isinstance(scope[name], (bool, int, float, str))):
                    scope[name] = Sym(name, lambda op, other, name=name: ("other", f"{name} {op} {text_of(other)}"))
    except LuaError as e:
        script.notes.append(str(e))
        return script
    names = lua.globals.names
    if "event_encounter_load" in names:
        lua.frames = [[]]
        try:
            lua.call(names["event_encounter_load"], [Thing("event")])
        except LuaError as e:
            script.notes.append(str(e))
        for npc, registered in game.encounters.items():
            if done := handlers(lua, game, npc, registered):
                script.runs.append((npc, done))
    else:
        if path.stem.isdigit():
            ids = [int(path.stem)]
        else:
            ids = world.by_name.get(path.stem.lower(), [])
            here = [id for id in ids if script.zone in world.spawns[id]] or [id for id in ids if id // 1000 == script_zone_id(world, script.zone)]
            ids = here or (ids if script.zone == "global" else [])
        if done := handlers(lua, game, ids[0] if ids else 0, [(n, f) for n, f in names.items() if n.startswith("event_")]):
            script.runs.append((ids, done))
    script.notes += sorted(set(lua.notes))
    return script


def script_zone_id(world, short):
    if not hasattr(world, "zone_numbers"):
        world.zone_numbers = {}
        for id in world.npcs:
            for zone in world.spawns[id]:
                world.zone_numbers.setdefault(zone, Counter())[id // 1000] += 1
    counts = world.zone_numbers.get(short)
    return counts.most_common(1)[0][0] if counts else -1


# ---------------------------------------------------------------------------------------------------
# 4. What's written, and the check.

def literal_ids(text):
    """The item numbers a script's own text hands in and rewards, found without running it."""
    text = re.sub(r"--\[(=*)\[.*?\]\1\]|--[^\n]*", "", text, flags=re.S)
    wanted = {int(n) for call in re.findall(r"check_turn_in\s*\([^{}]*\{([^}]*)\}", text) for n in re.findall(r"item\d\s*=\s*(\d+)", call)}
    wanted |= {int(n) for call in re.findall(r"count_handed_item\s*\([^{}]*\{([^}]*)\}", text) for n in re.findall(r"\d+", call)}
    wanted |= {int(n) for n in re.findall(r"\bitem\w*:GetID\(\)\s*==\s*(\d+)", text)}
    given = {int(n) for n in re.findall(r"QuestReward\s*\([^,()]*,[^,(){}]*,[^,(){}]*,[^,(){}]*,[^,(){}]*,\s*(\d+)", text)}
    given |= {int(n) for n in re.findall(r"QuestReward\s*\([^,()]*,\s*\{\s*(?:exp\s*=\s*\d+\s*,\s*)?itemid\s*=\s*(\d+)", text)}
    given |= {int(n) for call in re.findall(r"QuestReward\s*\([^,()]*,\s*\{[^{}]*items\s*=\s*\{([^}]*)\}", text) for n in re.findall(r"\d+", call)}
    given |= {int(n) for n in re.findall(r"Summon(?:Cursor)?Item\s*\(\s*(\d+)", text)}
    return wanted - {0}, given - {0}


def standing(op, points):
    """What GetFactionValue compares with, as the standing it means: (best, worst) of STANDINGS, both in."""
    best, worst = 1, 9
    for i, least in enumerate(STANDING_POINTS, 1):
        most = STANDING_POINTS[i - 2] - 1 if i > 1 else 99999
        if op == ">=" and most < points or op == ">" and most <= points:
            worst = min(worst, i - 1)
        if op == "<" and least >= points or op == "<=" and least > points:
            best = max(best, i + 1)
    return best, max(worst, 1)


def faction_range(cond):
    """(best, worst) of a faction condition, or None."""
    turned = {">=": "<", "<": ">=", ">": "<=", "<=": ">"}
    if cond[0] == "not" and cond[1][0] in ("standing", "faction") and cond[1][1] in turned:
        cond = (cond[1][0], turned[cond[1][1]], cond[1][2])
    if not isinstance(cond[-1], (int, float)):
        return None
    if cond[0] == "standing" and cond[1] in turned:
        return standing(cond[1], cond[2])
    if cond[0] == "faction":
        n = int(cond[2])
        return {"<=": (1, n), "<": (1, n - 1), ">=": (n, 9), ">": (n + 1, 9), "==": (n, n)}.get(cond[1])
    return None


def flat(cond):
    """A condition's parts that all have to hold."""
    if cond[0] == "and":
        return [p for c in cond[1] for p in flat(c)]
    if cond[0] == "not" and cond[1][0] == "or":
        return [p for c in cond[1][1] for p in flat(("not", c))]
    return [cond]


def words(cond, world):
    """A condition for people, or None for one that only says what came before didn't happen."""
    if found := faction_range(cond):
        best, worst = found
        if best <= 1:
            return f"{STANDINGS[worst]} or better" if worst < 9 else None
        return f"{STANDINGS[best]} or worse" if worst >= 9 else f"{STANDINGS[best]} to {STANDINGS[worst]}" if best < worst else STANDINGS[best]
    kind = cond[0]
    item = lambda id: f"{world.items.get(id, '?')} ({id})"
    if kind == "not":
        inner = cond[1]
        if inner[0] in ("say", "turnin", "anyof", "chance", "other", "and"):
            return None
        said = words(inner, world)
        return said and f"not {said}"
    if kind in ("and", "or"):
        parts = [w for c in cond[1] if (w := words(c, world))]
        return f" {kind} ".join(parts) if parts else None
    if kind == "say":
        return f'say "{cond[1].replace(".*", " .. ")}"'
    if kind == "turnin":
        parts = [" or ".join(map(item, slot)) if isinstance(slot, tuple) else item(slot) for slot in cond[1]]
        parts = [f"{n} x {part}" if n > 1 else part for part, n in Counter(parts).items()]
        return "hand in " + " + ".join(parts + ([coins(cond[2])] if cond[2] else []))
    if kind == "anyof":
        return f"hand in {cond[2]} of " + ", ".join(map(item, cond[1]))
    if kind == "has":
        return "carrying " + ", ".join(map(item, cond[1]))
    if kind == "global":
        return f"flag {cond[1]} {cond[2]} {cond[3]}"
    if kind == "era":
        return f"[{cond[1]}]"
    if kind in ("class", "race", "level", "deity", "gender", "standing", "faction"):
        return f"{kind} {cond[1]} {cond[2]}".replace("== ", "")
    return f"({cond[1]})"


def points(cond):
    """A standing's points that aren't where one of the names begins, as (">=" or "<", points)."""
    if cond[0] == "not" and cond[1][0] == "standing":
        cond = ("standing", {">=": "<", "<": ">=", ">": "<=", "<=": ">"}.get(cond[1][1]), cond[1][2])
    if cond[0] != "standing" or not isinstance(cond[2], int) or cond[1] not in (">=", "<", ">", "<="):
        return None
    op, least = {">": (">=", cond[2] + 1), "<=": ("<", cond[2] + 1)}.get(cond[1], (cond[1], cond[2]))
    return None if least in STANDING_POINTS else (op, least)


def coins(copper):
    if not isinstance(copper, int):
        return str(copper)
    parts = [(copper // 1000, "p"), (copper // 100 % 10, "g"), (copper // 10 % 10, "s"), (copper % 10, "c")]
    return " ".join(f"{n}{unit}" for n, unit in parts if n) or "0c"


def under(conds, world):
    """The conditions above something as lines, those on faction made one."""
    best, worst, lines, exact = 1, 9, [], []
    for part in [p for c in conds for p in flat(c)]:
        if found := faction_range(part):
            best, worst = max(best, found[0]), min(worst, found[1])
            if at := points(part):
                exact.append(f"{at[1]} or more" if at[0] == ">=" else f"under {at[1]}")
        elif (line := words(part, world)) and line not in lines:
            lines.append(line)
    if (best, worst) != (1, 9) and best <= worst:
        lines.append(words(("faction", "==", best), world) if best == worst else f"{STANDINGS[worst]} or better" if best == 1
                     else f"{STANDINGS[best]} or worse" if worst == 9 else f"{STANDINGS[best]} to {STANDINGS[worst]}")
        if exact:
            lines[-1] += f" ({', '.join(dict.fromkeys(exact))} points)"
    return lines


def show(script, world):
    lines = [f"## {script.path}"]
    for npc, done in script.runs:
        ids = npc if isinstance(npc, list) else [npc]
        where = sorted({world.zone_name(z) for id in ids for z in world.spawns[id]})
        lines.append(f"{world.npc_name(ids[0]) if ids else '(no NPC of that name)'} {ids} in {', '.join(where) or 'no spawn point'}")
        for name, node in done.items():
            last = None
            for did, above in walk(node):
                conds = under(above, world)
                if conds != last:
                    lines.append(f"  {name[6:]}: " + ("; ".join(conds) or "always"))
                    last = conds
                kind, rest = did[0], did[1:]
                lines.append("      " + {
                    "give": lambda: "gives " + " or ".join(f"{world.items.get(i, '?')} ({i})" for i in rest[0]),
                    "faction": lambda: f"faction {world.factions.get(rest[0], rest[0])} {rest[1]:+}" if isinstance(rest[1], int) else f"faction {rest}",
                    "coin": lambda: f"coin {coins(rest[0])}", "experience": lambda: f"experience {rest[0]}",
                    "taken": lambda: "takes them",
                    "spawn": lambda: f"spawns {world.npc_name(rest[0])}", "global": lambda: f"flag {rest[0]} = {rest[1]}",
                }.get(kind, lambda: f"{kind}: " + " | ".join(str(r)[:150] for r in rest))())
    return "\n".join(lines + [f"  ! {n}" for n in script.notes])


def as_json(node):
    return {"if": node.cond, "do": [as_json(d) if isinstance(d, Node) else d for d in node.does]}

# ---------------------------------------------------------------------------------------------------
# 5. The client's tables.

# server/common/skills.h's, those a recipe takes.
TRADESKILLS = {55: "Fishing", 56: "Make Poison", 57: "Tinkering", 58: "Research", 59: "Alchemy", 60: "Baking", 61: "Tailoring", 63: "Blacksmithing",
               64: "Fletching", 65: "Brewing", 68: "Jewelry Making", 69: "Pottery", QUEST_COMBINE: ""}
EVENTS = {"event_click_door": "On clicking a door", "event_death_complete": "When it dies", "event_death": "When it dies", "event_timer": "After a while",
          "event_signal": "When another one calls it", "event_enter_zone": "On entering the zone", "event_enter": "On coming near"}
COMPARED = {">=": "{} or more", ">": "more than {}", "<": "less than {}", "<=": "{} or less", "==": "{}", "~=": "not {}"}


def quoted(text):
    """A C++ string literal, in the ASCII the client's fonts are sure to have."""
    text = text.translate({0x91: "'", 0x92: "'", 0x93: '"', 0x94: '"', 0x96: "-", 0x97: "-", 0x85: "..."})
    text = unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode()
    return '"' + "".join(c if c.isprintable() or c == "\n" else " " for c in text).replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def turnins(cond):
    """What a condition wants handed in: each way it can be met, a list of turnin and anyof atoms."""
    if cond[0] in ("turnin", "anyof"):
        return [[cond]]
    if cond[0] == "or":
        return [way for c in cond[1] for way in turnins(c)]
    ways = [[]]
    if cond[0] == "and":
        for c in cond[1]:
            ways = [a + b for a in ways for b in turnins(c)]
    return ways


class Journal:
    """The tables in quest_data.h's terms: its comments say what's in each string."""

    def __init__(self, world, scripts, parts, wanted_by, given_by):
        self.world, self.zones, self.npcs, self.steps = world, {}, [], []
        self.parts, self.wanted_by, self.given_by = parts, wanted_by, given_by
        self.ingredients = defaultdict(set)  # a recipe's, by name; one word ("Ale", "Torch") is too often just talk
        for recipe in world.recipes.values():
            for id, _ in recipe["takes"]:
                if " " in (name := world.items.get(id, "").lower().replace("`", "'")):
                    self.ingredients[name].add(id)
        self.pages = {}  # NPC id -> its first page
        runs = []
        for script in scripts:
            for npc, done in script.runs:
                ids = npc if isinstance(npc, list) else [npc] if npc else []
                runs.append((script, ids, done))
                self.zones[script.zone] = world.zone_name(script.zone)
                for id in ids:
                    self.pages.setdefault(id, len(runs) - 1)
        self.bringers = defaultdict(list)  # an NPC's number -> the pages of those whose doings bring it
        for index, (script, ids, done) in enumerate(runs):
            for id in {did[1] for node in done.values() for did, _ in walk(node) if did[0] == "spawn"}:
                self.bringers[id].append(index)
            self.npcs.append((world.npc_name(ids[0]) if ids else "Doors and other things", script.zone, self.where(ids)))
            self.steps += [(index, *step) for step in self.steps_of(done)]
        self.made = self.assembled({int(i) for *_, names, _ in self.steps for i in names.split()})
        self.known = {i for i in set(wanted_by) | set(given_by) | self.parts | self.made if i in world.items}

    def assembled(self, named):
        """What's made of the ingredients NPCs name, with the kit, pattern or mold a quest gives; the ingredients
        and all but the last of what's made are parts."""
        world = self.world
        crafted = {i for r in world.recipes.values() for i, _ in r["makes"]}
        quest_only = {i for i in self.given_by if i not in crafted and not (world.dropped.get(i) or world.sold.get(i) or world.found.get(i))}
        made, used, more = set(), set(), True
        while more:
            more = False
            for r in world.recipes.values():
                takes = {i for i, _ in r["takes"]}
                makes = {i for i, _ in r["makes"]} - takes
                if takes & (named | made) and (takes | set(r["in"])) & quest_only and not makes <= made:
                    made |= makes
                    more = True
                    used |= takes
        self.parts = self.parts | ((named | (used & made)) - set(self.wanted_by))
        return made

    def names(self, text, given):
        """The ingredients an NPC tells of as it gives what they're combined in or with."""
        talk = "\n".join(line[1:] for line in text.split("\n") if line[:1] in ("Q", "E", "T")).lower().replace("`", "'")
        if not given or not re.search(r"combin|assembl|craft|forge|sew|\bkit\b", talk):
            return ""
        said, found = re.findall(r"[a-z0-9'-]+", talk), set()
        for n in range(2, 7):
            for at in range(len(said) - n + 1):
                name = " ".join(said[at:at + n])
                found |= self.ingredients.get(name, set()) | self.ingredients.get(name.removesuffix("s"), set())
        return " ".join(map(str, sorted(found)))

    def item(self, id):
        return f"{{i{id}}}"  # only its name in the end, if it has no page (`final`)

    def final(self, text):
        return re.sub(r"\{i(\d+)\}", lambda m: m[0] if int(m[1]) in self.known else self.world.items.get(int(m[1]), f"item {m[1]}"), text)

    def zone(self, short):
        return f"{{z{short}}}" if short in self.zones else self.world.zone_name(short)

    def npc(self, id):
        return f"{{n{self.pages[id]}}}" if id in self.pages else self.world.npc_name(id)

    def where(self, ids):
        places = sorted({p for id in ids for p in self.world.places[id]})
        by_zone = defaultdict(list)
        for zone, y, x in places:
            by_zone[zone].append(f"{y}, {x}")
        return "; ".join(self.zone(zone) + (f" at {' or '.join(at)}" if len(at) <= 3 else f", {len(at)} places") for zone, at in by_zone.items())

    def condition(self, cond):
        """One for the player to read; None for what goes without saying."""
        kind = cond[0]
        if kind == "not" and cond[1][0] == "level" and cond[1][1] in (">=", ">") and isinstance(cond[1][2], int):
            return f"level {cond[1][2] - (cond[1][1] == '>=')} or lower"
        if kind == "not":
            inner = self.condition(cond[1]) if cond[1][0] in ("class", "race", "level", "deity", "gender", "has", "global", "era") else None
            return inner and f"not: {inner}"
        if kind in ("and", "or"):
            parts = [p for c in cond[1] if (p := self.condition(c))]
            return f" {kind} ".join(dict.fromkeys(parts)) or None
        if kind in ("say", "turnin", "anyof"):
            return None
        if kind == "class" and cond[1] == "==" and cond[2] in CLASSES:
            return f"{{c{CLASSES.index(cond[2])}}}"
        if kind == "level" and cond[1] in (">=", ">") and isinstance(cond[2], int):
            return f"{{l{cond[2] + (cond[1] == '>')}}}"
        if kind in ("class", "race", "level", "deity", "gender"):
            return f"{kind} {COMPARED.get(cond[1], '{}').format(cond[2])}"
        if kind == "has":
            return "carrying " + " or ".join(map(self.item, cond[1]))
        if kind == "global":
            return f"quest flag {cond[1]} is {COMPARED.get(cond[2], '{}').format(cond[3])}"
        if kind == "era":
            return f"only in {re.sub('(?<!^)(?=[A-Z][a-z])', ' ', cond[1]).replace('_', ' ')}" if cond[1][:1].isupper() else f"only in {cond[1]}"
        if kind == "chance":
            return "by chance"
        if kind == "other":
            if cond[1] == "something it doesn't want":
                return "handing in something else"
            if door := re.fullmatch(r"door:GetDoorID\(\) == (\d+)", cond[1]):
                return f"door {door[1]}"
            if up := re.fullmatch(r"entities:IsMobSpawnedByNpcTypeID\((\d+)\)", cond[1]):
                return f"{self.npc(int(up[1]))} is there"
            return "" if cond[1] == "true/false" else f"the script's {cond[1]}"
        return words(cond, self.world)

    def said(self, cond):
        """The phrases, any of which will do."""
        if cond[0] == "say":
            return [cond[1].replace(".*", " .. ")]
        return [p for c in cond[1] for p in self.said(c)] if cond[0] in ("and", "or") else []

    def slots(self, way):
        """A turn-in as "id" or "id|id" (either), with "xN" when it's more than one, and "$copper"."""
        out, coin = Counter(), 0
        for atom in way:
            if atom[0] == "anyof":
                out["|".join(map(str, atom[1]))] += atom[2]
            else:
                coin += atom[2] if isinstance(atom[2], int) else 0
                for slot in atom[1]:
                    out["|".join(map(str, slot)) if isinstance(slot, tuple) else str(slot)] += 1
        return [f"{slot}x{n}" if n > 1 else slot for slot, n in out.items()] + ([f"${coin}"] if coin else [])

    def wants(self, conds):
        """Each way to hand in what's asked; those that differ in one item only, as one."""
        ways = [[]]
        for cond in conds:
            ways = [a + b for a in ways for b in turnins(cond)]
        ways = list(dict.fromkeys(tuple(self.slots(way)) for way in ways))
        if len(ways) > 1 and len({len(w) for w in ways}) == 1:
            differ = [i for i in range(len(ways[0])) if len({w[i] for w in ways}) > 1]
            if len(differ) == 1 and not any(c in w[differ[0]] for w in ways for c in "x$"):
                i = differ[0]
                ways = [ways[0][:i] + ("|".join(dict.fromkeys(p for w in ways for p in w[i].split("|"))),) + ways[0][i + 1:]]
        return [" ".join(way) for way in ways]

    def steps_of(self, done):
        """(phrases, wanted, given, named, text) for each different set of conditions."""
        steps = []
        for event, node in done.items():
            groups = []  # [conditions, effects]: together when they read the same, however far apart
            for did, above in walk(node):
                conds = [p for c in above for p in flat(c)]
                said = "\n".join(dict.fromkeys(" or ".join(dict.fromkeys(phrases)) for c in conds if (phrases := self.said(c))))
                lines = [EVENTS[event]] if event in EVENTS else []
                for cond in conds:
                    if not faction_range(cond) and (line := self.condition(cond)) and line not in lines:
                        lines.append(line)
                if standing := under([c for c in conds if faction_range(c)], self.world):
                    lines += standing
                key = (said, tuple(self.wants(conds)), tuple(lines))
                at = next((g for g in groups if g[0] == key), None)
                if at is None:
                    groups.append(at := [key, []])
                if did not in at[1]:
                    at[1].append(did)
            for (said, ways, lines), effects in groups:
                given = list(dict.fromkeys(i for d in effects if d[0] == "give" for i in d[1]))
                if len(ways) > 1 and len({w.split("x")[0] for w in ways}) == 1 and not any(c in w for w in ways for c in " $"):
                    counts = sorted(int(w.partition("x")[2] or 1) for w in ways)  # 1 to 4 of them, for the same
                    lines = (f"up to {counts[-1]} at once, each counted",) + lines
                    ways = (ways[0].split("x")[0] + (f"x{counts[0]}" if counts[0] > 1 else ""),)
                text = "\n".join([f"C{line}" for line in lines] + self.effects(effects))
                steps += [(said, wanted, " ".join(map(str, given)), self.names(text, given), text) for wanted in ways]
        return list(dict.fromkeys(steps))

    def effects(self, effects):
        lines, factions = [], []
        for kind, *rest in effects:
            if kind == "faction":
                factions.append(f"{self.world.factions.get(rest[0], f'faction {rest[0]}')} {rest[1]:+}" if isinstance(rest[1], int) else
                                f"{self.world.factions.get(rest[0], rest[0])} ({rest[1]})")
            elif kind in ("say", "emote", "shout", "text"):
                mark = {"say": "Q", "shout": "Q", "emote": "E", "text": "T"}[kind]
                lines += [mark + ("or: " if i else "") + re.sub(r"\s+", " ", t).replace("{", "(").replace("}", ")") for i, t in enumerate(rest)]
            elif kind == "give":
                lines.append("G" + " or ".join(map(self.item, rest[0])))
            elif kind == "coin":
                lines.append("X" + coins(rest[0]))
            elif kind == "experience":
                lines.append(f"X{rest[0]} experience")
            elif kind == "spawn":
                lines.append(f"N{self.npc(rest[0])} comes")
            elif kind == "global":
                lines.append(f"NQuest flag {rest[0]} " + ("is cleared" if rest[1] is None else f"becomes {rest[1]}"))
            elif kind == "zoneflag":
                name = next((n for n, i in self.world.zone_ids.items() if i == rest[0]), None)
                lines.append(f"NYou may enter {self.zone(name) if name else f'zone {rest[0]}'}")
            elif kind == "taken":
                lines.append("NTakes it")
        return lines + (["F" + ", ".join(factions)] if factions else [])

    def source(self, id):
        """Where an item comes from, but for the quests."""
        world, lines = self.world, []
        pages = {(name, zone): i for i, (name, zone, _) in reversed(list(enumerate(self.npcs)))}
        npc = lambda name, zone: f"{{n{pages[name, zone]}}}" if (name, zone) in pages else name
        drops = sorted(world.dropped.get(id, {}).items(), key=lambda d: (-d[1], d[0]))
        for who, chance in drops[:SOURCES]:
            line = f"{npc(*who)}, {self.zone(who[1])} ({f'{chance:.0f}' if chance >= 1 else 'under 1'}%)"
            if who in world.brought and who not in {(world.npc_name(i), z) for i in self.pages for z in world.spawns[i]}:
                by = [f"{{n{page}}}" for page in self.bringers[world.brought[who]][:3]]
                lines.append(f"B{line}" + (f", whom {' or '.join(by)} brings" if by else ", who isn't always there"))
            else:
                lines.append("D" + line)
        if len(drops) > SOURCES:
            lines.append(f"Dand {len(drops) - SOURCES} more")
        sold = sorted(world.sold.get(id, ()))
        lines += [f"M{npc(*who)}, {self.zone(who[1])}" for who in sold[:SOURCES]]
        if len(sold) > SOURCES:
            lines.append(f"Mand {len(sold) - SOURCES} more")
        if ("start", "") in world.found.get(id, ()):
            lines.append("OA new character may start with it")
        ways = {"ground": "On the ground", "forage": "Foraged", "fishing": "Fished up"}
        lines += [f"O{ways[how]}: {self.zone(zone) if zone != 'any' else 'any zone'}" for how, zone in sorted(world.found.get(id, ())) if how in ways]
        return "\n".join(lines)

    def recipes(self):
        """Those that make something a quest is about, or of the ingredients it names: (what, of what, in what, the skill)."""
        count = lambda pairs: " ".join(f"{i}x{n}" if n > 1 else str(i) for i, n in pairs)
        out = []
        for r in self.world.recipes.values():
            makes = [(i, n) for i, n in r["makes"] if i in self.known and i not in {t for t, _ in r["takes"]}]
            if makes and r["takes"]:
                out.append((count(makes), count(r["takes"]), " ".join(str(i) for i in r["in"] if i in self.world.items), "" if r["nofail"] else TRADESKILLS[r["skill"]]))
        return list(dict.fromkeys(out))

    def write(self, path, dump_name):
        recipes = self.recipes()
        # What the recipes take besides has a name and where it's from, but isn't a quest's.
        others = {int(p.split("x")[0]) for _, takes, within, _ in recipes for p in (takes + " " + within).split()} - self.known
        zone_index = {short: i for i, short in enumerate(sorted(self.zones, key=lambda z: self.zones[z].lower().removeprefix("the ")))}
        text = lambda *fields: ", ".join(quoted(f) for f in fields)
        out = ["// Generated by tools/generate-quest-index.py: don't edit, change that and run it again (it says how).",
               f"// The quests in the server's scripts and its {dump_name}.", "", '#include "quest_data.h"', "", "#include <iterator>", "", "using namespace QuestData;", "",
               "// By id: id, kind, name, where it's from.", "static const Item ItemTable[] = {"]
        for id in sorted(self.known | (others & set(self.world.items))):
            kind = ("Wanted" if id in self.wanted_by else "Part" if id in self.parts else "Given" if id in self.given_by or id in self.made else "Other")
            out.append(f"\t{{{id}, Item::{kind}, {text(self.world.items[id], self.source(id))}}},")
        out += ["};", "", "// By name: short name, name.", "static const Zone ZoneTable[] = {"]
        out += [f"\t{{{text(short, self.zones[short])}}}," for short in zone_index]
        out += ["};", "", "// Name, zone, where it is.", "static const Npc NpcTable[] = {"]
        out += [f"\t{{{quoted(name)}, {zone_index[zone]}, {quoted(where)}}}," for name, zone, where in self.npcs]
        out += ["};", "", "// By NPC: the NPC, what's said, what's handed in, what's given, what's named, the rest.", "static const Step StepTable[] = {"]
        out += [f"\t{{{npc}, {self.final(text(*rest))}}}," for npc, *rest in self.steps]
        out += ["};", "", "// What it makes, of what, in what, the skill.", "static const Recipe RecipeTable[] = {"]
        out += [f"\t{{{text(*recipe)}}}," for recipe in recipes]
        out += ["};", "", *(f"Table<{kind}> QuestData::{kind}s() {{ return {{{kind}Table, std::size({kind}Table)}}; }}" for kind in ("Item", "Zone", "Npc", "Step", "Recipe")), ""]
        path.write_text("\n".join(out), encoding="ascii")
        print(f"{path}: {len(self.known)} items, {len(self.npcs)} NPCs in {len(self.zones)} zones, {len(self.steps)} steps, {len(recipes)} recipes")


def main():
    parser = argparse.ArgumentParser(description="Work out the quests from the server's scripts and database.")
    parser.add_argument("--dump", type=Path, default=DUMP)
    parser.add_argument("--output", type=Path, help="a folder for quests.json and report.txt")
    parser.add_argument("--cpp", type=Path, default=CPP)
    parser.add_argument("--show", action="append", default=[], metavar="NAME", help="print what this NPC's scripts do (part of the file's path)")
    args = parser.parse_args()
    sys.setrecursionlimit(20000)

    paths = sorted(p for p in QUESTS.rglob("*.lua") if "lua_modules" not in p.parts)
    in_scripts = {int(n) for path in paths for n in re.findall(r"\b\d{4,6}\b", path.read_text(encoding="latin-1") + path.stem)}
    dump, dump_name = open_dump(args.dump)
    with dump:
        world = World(read_tables(dump, TABLES), in_scripts)
    if args.show:
        wanted = [w.replace(" ", "_").lower() for w in args.show]
        for path in paths:
            if any(w in path.relative_to(QUESTS).as_posix().lower() for w in wanted):
                print(show(run_script(path, world), world), end="\n\n")
        return
    scripts = [run_script(path, world) for path in paths]
    wanted_by, given_by = defaultdict(set), defaultdict(set)
    missing, noted, unplaced, unspawned = [], [], [], []
    kept, counts = [], Counter()
    for path, script in zip(paths, scripts):
        wanted, given = set(), set()
        quest = False
        for npc, done in script.runs:
            for node in done.values():
                w, g = ids_in(node)
                wanted |= w
                given |= g
                quest |= bool(w or g) or any(d[0] in ("zoneflag", "global") for d, _ in walk(node)) or any(
                    a[0] == "turnin" for _, above in walk(node) for c in above for a in atoms(c))
        text_wanted, text_given = literal_ids(path.read_text(encoding="latin-1"))
        counts["wanted in the text"] += len(text_wanted)
        counts["given in the text"] += len(text_given)
        if lost := (sorted(text_wanted - wanted), sorted(text_given - given)):
            if lost[0] or lost[1]:
                missing.append((script.path, *lost))
        if script.notes:
            noted.append(script)
        for id in wanted:
            wanted_by[id].add(script.path)
        for id in given:
            given_by[id].add(script.path)
        if quest:
            kept.append(script)
            if path.stem != "player" and any(ids == [] for ids, _ in script.runs):  # a zone's player.lua has no NPC
                unplaced.append(script.path)
            elif not any(world.spawns[id] for ids, _ in script.runs for id in (ids if isinstance(ids, list) else [ids])):
                unspawned.append(script.path)

    # The parts of a quest's own combines, back from what's handed in.
    parts, more = set(wanted_by), True
    while more:
        more = {i for r in world.recipes.values() if r["skill"] == QUEST_COMBINE and any(m in parts for m, _ in r["makes"]) for i, _ in r["takes"]} - parts
        parts |= more
    parts -= set(wanted_by)

    Journal(world, kept, parts, wanted_by, given_by).write(args.cpp, dump_name)

    def source(id):
        drops = sorted(world.dropped.get(id, {}).items(), key=lambda d: (-d[1], d[0]))
        return {"name": world.items.get(id), "wanted": sorted(wanted_by.get(id, ())), "given": sorted(given_by.get(id, ())),
                "drops": [[n, z, round(c, 1)] for (n, z), c in drops[:SOURCES]], "drops_in_all": len(drops),
                "sold": sorted(world.sold.get(id, ()))[:SOURCES], "found": sorted(world.found.get(id, ())),
                "made": [r for r in world.recipes.values() if any(m == id for m, _ in r["makes"])][:SOURCES]}
    if args.output:
        every = set(wanted_by) | set(given_by) | parts
        args.output.mkdir(parents=True, exist_ok=True)
        data = {"dump": dump_name, "items": {id: source(id) for id in sorted(every)},
                "scripts": [{"file": s.path, "zone": s.zone, "notes": s.notes,
                             "npcs": [{"ids": npc if isinstance(npc, list) else [npc], "does": {n: as_json(d) for n, d in done.items()}} for npc, done in s.runs]} for s in kept]}
        (args.output / "quests.json").write_text(json.dumps(data, separators=(",", ":")))

    nowhere = [id for id in sorted(wanted_by) if id in world.items and not (world.dropped.get(id) or world.sold.get(id) or world.found.get(id) or given_by.get(id)
               or any(m == id for r in world.recipes.values() for m, _ in r["makes"]))]
    no_item = sorted(id for id in wanted_by if id not in world.items)
    report = [
        f"Quests from {dump_name}: {len(paths)} scripts, {len(kept)} with a quest in them",
        f"Items handed in: {len(wanted_by)}; parts of a quest's combine: {len(parts)}; only given: {len(set(given_by) - set(wanted_by) - parts)}",
        f"Check against the scripts' text: {sum(len(m[1]) for m in missing)} of {counts['wanted in the text']} handed-in and "
        f"{sum(len(m[2]) for m in missing)} of {counts['given in the text']} given numbers not found, in {len(missing)} scripts",
        "", f"== Item numbers in a script that weren't worked out ({len(missing)} scripts): file, handed in, given"]
    report += [f"{p}: {w} {g}" for p, w, g in missing]
    report += ["", f"== Couldn't be followed all the way ({len(noted)})"] + [f"{s.path}: {'; '.join(s.notes)}" for s in noted]
    report += ["", f"== Quest scripts for no NPC in the database ({len(unplaced)})"] + unplaced
    report += ["", f"== Quest scripts whose NPC has no spawn point: another script or an encounter brings them ({len(unspawned)})"] + unspawned
    report += ["", f"== Handed in, but not an item in the database ({len(no_item)})"] + [f"{i}: {', '.join(sorted(wanted_by[i]))}" for i in no_item]
    report += ["", f"== Handed in, and nothing says where it comes from ({len(nowhere)})"] + [f"{i} {world.items[i]}: {', '.join(sorted(wanted_by[i])[:3])}" for i in nowhere]
    if args.output:
        (args.output / "report.txt").write_text("\n".join(report) + "\n")
    print("\n".join(report[:3]))
    for line in report:
        if line.startswith("=="):
            print(line)


if __name__ == "__main__":
    main()
