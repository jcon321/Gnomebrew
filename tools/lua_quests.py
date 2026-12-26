"""Runs the server's Lua quest scripts without a server, to learn what they'd do: for generate-quest-index.py.

A small Lua 5.1 interpreter. What a script can know from its own text (tables, item numbers, helper
modules, encounters' registrations) is worked out as Lua would. What only a game knows (what the player
said, handed in, their faction) is a Sym, and an `if` on one goes down every branch. What each branch does
is written into a tree of Nodes, each with the condition that leads there:

    Node(turn-in of 12267 and 13109)
        say "Peace.. I can rest now...", faction 226 +25, reward 9312 and 2000 experience

Where branches meet again, a variable they set differently is a Choice of the values it may have.
Conditions are tuples: ("and", [..]), ("or", [..]), ("not", c), or an atom:
    ("say", pattern)  ("turnin", (item, ..), copper)  ("anyof", (item, ..), count)
    ("faction", op, level 1..9)  ("standing", op, points)  ("level", op, n)  ("class"|"race"|"deity", op, value)
    ("has", item)  ("global", name, op, value)  ("era", name)  ("chance", text)  ("other", text)
"""

import re

LOOPS = 300        # a loop on known values stops here
DEPTH = 24         # calls inside calls
STEPS = 200_000    # statements for one handler


class LuaError(Exception):
    pass


# ---------------------------------------------------------------------------------------------------
# 1. The text into tokens, and those into a tree of tuples.

TOKEN = re.compile(r"""
    (?P<space>\s+|--\[(?P<ceq>=*)\[.*?\](?P=ceq)\]|--[^\n]*)
  | (?P<long>\[(?P<eq>=*)\[.*?\](?P=eq)\])
  | (?P<number>0[xX][0-9a-fA-F]+|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)
  | (?P<name>[A-Za-z_]\w*)
  | (?P<string>"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*')
  | (?P<op>\.\.\.|\.\.|==|~=|<=|>=|[-+*/%^\#<>=(){}\[\];:,.])
""", re.X | re.S)
KEYWORDS = set("and break do else elseif end false for function if in local nil not or repeat return then true until while".split())
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\n": "\n", "a": "", "b": "", "f": "", "v": ""}


def unescape(text):
    return re.sub(r"\\(\d{1,3}|.)", lambda m: chr(int(m[1])) if m[1].isdigit() else ESCAPES.get(m[1], m[1]), text, flags=re.S)


def tokens(source):
    at, line, out = 0, 1, []
    while at < len(source):
        m = TOKEN.match(source, at)
        if not m:
            raise LuaError(f"line {line}: can't read {source[at:at + 20]!r}")
        kind, text = m.lastgroup, m.group()
        if m["space"] is not None:
            pass
        elif m["long"] is not None:
            skip = len(m["eq"]) + 2
            out.append(("string", text[skip:-skip].removeprefix("\n"), line))
        elif m["number"] is not None:
            value = int(text, 16) if text[:2] in ("0x", "0X") else float(text) if re.search(r"[.eE]", text) else int(text)
            out.append(("number", value, line))
        elif m["name"] is not None:
            out.append((text if text in KEYWORDS else "name", text, line))
        elif m["string"] is not None:
            out.append(("string", unescape(text[1:-1]), line))
        else:
            out.append((text, text, line))
        line += text.count("\n")
        at = m.end()
    out.append(("eof", "", line))
    return out


BINARY = {"or": (1, 1), "and": (2, 2), "<": (3, 3), ">": (3, 3), "<=": (3, 3), ">=": (3, 3), "~=": (3, 3), "==": (3, 3),
          "..": (5, 4), "+": (6, 6), "-": (6, 6), "*": (7, 7), "/": (7, 7), "%": (7, 7), "^": (10, 9)}
UNARY = 8


class Parser:
    def __init__(self, source):
        self.tokens, self.at = tokens(source), 0

    def peek(self):
        return self.tokens[self.at][0]

    def next(self):
        self.at += 1
        return self.tokens[self.at - 1]

    def take(self, kind):
        if self.peek() == kind:
            self.at += 1
            return True
        return False

    def need(self, kind):
        token = self.next()
        if token[0] != kind:
            raise LuaError(f"line {token[2]}: {kind!r} wanted, not {token[1]!r}")
        return token[1]

    def chunk(self):
        body = self.block()
        self.need("eof")
        return body

    def block(self):
        body = []
        while self.peek() not in ("end", "else", "elseif", "until", "eof"):
            if self.take(";"):
                continue
            body.append(self.statement())
            if body[-1][0] == "return":
                self.take(";")
        return body

    def names(self):
        found = [self.need("name")]
        while self.take(","):
            found.append(self.need("name"))
        return found

    def exprs(self):
        found = [self.expr()]
        while self.take(","):
            found.append(self.expr())
        return found

    def statement(self):
        kind = self.peek()
        if kind == "if":
            self.next()
            arms = []
            cond = self.expr()
            self.need("then")
            arms.append((cond, self.block()))
            other = []
            while True:
                if self.take("elseif"):
                    cond = self.expr()
                    self.need("then")
                    arms.append((cond, self.block()))
                    continue
                if self.take("else"):
                    other = self.block()
                self.need("end")
                return ("if", arms, other)
        if kind == "while":
            self.next()
            cond = self.expr()
            return ("while", cond, self.do_block())
        if kind == "do":
            return ("do", self.do_block())
        if kind == "for":
            self.next()
            names = self.names()
            if self.take("="):
                bounds = self.exprs()
                return ("fornum", names[0], bounds, self.do_block())
            self.need("in")
            exprs = self.exprs()
            return ("forin", names, exprs, self.do_block())
        if kind == "repeat":
            self.next()
            body = self.block()
            self.need("until")
            return ("repeat", body, self.expr())
        if kind == "function":
            self.next()
            target = ("name", self.need("name"))
            method = False
            while self.peek() in (".", ":"):
                method = self.next()[0] == ":"
                target = ("index", target, ("const", self.need("name")))
            return ("assign", [target], [self.function(method)])
        if kind == "local":
            self.next()
            if self.take("function"):
                name = self.need("name")
                return ("localfunc", name, self.function(False))
            names = self.names()
            return ("local", names, self.exprs() if self.take("=") else [])
        if kind == "return":
            self.next()
            done = self.peek() in ("end", "else", "elseif", "until", "eof", ";")
            return ("return", [] if done else self.exprs())
        if kind == "break":
            self.next()
            return ("break",)
        first = self.suffixed()
        if self.peek() in ("=", ","):
            targets = [first]
            while self.take(","):
                targets.append(self.suffixed())
            self.need("=")
            return ("assign", targets, self.exprs())
        if first[0] not in ("call", "method"):
            raise LuaError(f"line {self.tokens[self.at][2]}: a statement that does nothing")
        return ("call", first)

    def do_block(self):
        self.need("do")
        body = self.block()
        self.need("end")
        return body

    def function(self, method):
        self.need("(")
        params, more = ["self"] if method else [], False
        while not self.take(")"):
            if self.take("..."):
                more = True
            else:
                params.append(self.need("name"))
            self.take(",")
        body = self.block()
        self.need("end")
        return ("function", params, more, body)

    def primary(self):
        if self.take("("):
            inner = self.expr()
            self.need(")")
            return ("paren", inner)
        return ("name", self.need("name"))

    def suffixed(self):
        value = self.primary()
        while True:
            kind = self.peek()
            if kind == ".":
                self.next()
                value = ("index", value, ("const", self.need("name")))
            elif kind == "[":
                self.next()
                value = ("index", value, self.expr())
                self.need("]")
            elif kind == ":":
                self.next()
                name = self.need("name")
                value = ("method", value, name, self.args())
            elif kind in ("(", "string", "{"):
                value = ("call", value, self.args())
            else:
                return value

    def args(self):
        if self.peek() == "string":
            return [("const", self.next()[1])]
        if self.peek() == "{":
            return [self.table()]
        self.need("(")
        if self.take(")"):
            return []
        found = self.exprs()
        self.need(")")
        return found

    def table(self):
        self.need("{")
        items = []
        while not self.take("}"):
            if self.take("["):
                key = self.expr()
                self.need("]")
                self.need("=")
                items.append((key, self.expr()))
            elif self.peek() == "name" and self.tokens[self.at + 1][0] == "=":
                key = ("const", self.next()[1])
                self.next()
                items.append((key, self.expr()))
            else:
                items.append((None, self.expr()))
            if not self.take(","):
                self.take(";")
        return ("table", items)

    def simple(self):
        kind = self.peek()
        if kind in ("number", "string"):
            return ("const", self.next()[1])
        if kind in ("nil", "true", "false"):
            self.next()
            return ("const", {"nil": None, "true": True, "false": False}[kind])
        if kind == "...":
            self.next()
            return ("more",)
        if kind == "{":
            return self.table()
        if kind == "function":
            self.next()
            return self.function(False)
        return self.suffixed()

    def expr(self, limit=0):
        if self.peek() in ("not", "-", "#"):
            op = self.next()[0]
            left = ("unary", op, self.expr(UNARY))
        else:
            left = self.simple()
        while (powers := BINARY.get(self.peek())) and powers[0] > limit:
            op = self.next()[0]
            left = ("binary", op, left, self.expr(powers[1]))
        return left


# ---------------------------------------------------------------------------------------------------
# 2. Values. nil, true, numbers and strings are Python's own.

class Table:
    def __init__(self, items=None):
        self.items = dict(items or {})

    def get(self, key):
        return self.items.get(key)

    def length(self):
        n = 0
        while self.items.get(n + 1) is not None:
            n += 1
        return n


class Function:
    def __init__(self, params, more, body, scope):
        self.params, self.more, self.body, self.scope = params, more, body, scope


class Builtin:
    def __init__(self, call):
        self.call = call


class Thing:
    """The NPC, the player, eq, an entity list: something of the game's, asked by its methods."""
    def __init__(self, kind, name=""):
        self.kind, self.name = kind, name or kind


class Sym:
    """What only a game knows. `text` is how it reads; `ask` makes a condition of a comparison with it;
    `cond` is its own condition, when it's a yes or no."""
    def __init__(self, text, ask=None, cond=None):
        self.text, self.ask, self.cond = text[:200], ask, cond  # one made in a loop would grow without end


class Choice:
    """One of these, which one the game decides. `why`, when it's from an if: the condition each comes under."""
    def __init__(self, values, why=None):
        self.values, self.why = values, why


def choice(values):
    flat = []
    for value in values:
        for one in value.values if isinstance(value, Choice) else [value]:
            if not any(one is kept or (type(one) is type(kept) and not isinstance(one, (Table, Sym, Thing, Function, Builtin)) and one == kept) for kept in flat):
                flat.append(one)
    return flat[0] if len(flat) == 1 else Choice(flat)


def branched(ends):
    """What a variable is after an if: [(its value, the branch's condition or None)]."""
    merged = choice([value for value, _ in ends])
    if isinstance(merged, Choice) and all(cond for _, cond in ends):
        values, why = [], []
        for value, cond in ends:
            if isinstance(value, Choice) and value.why:
                values += value.values
                why += [("and", [cond, inner]) for inner in value.why]
            else:
                values.append(value)
                why.append(cond)
        if not any(isinstance(v, Choice) for v in values) and len(values) <= 64:
            return Choice(values, why)
    return merged


def unknown(value):
    return isinstance(value, (Sym, Choice))


def text_of(value):
    if value is None:
        return "nil"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, float) and value == int(value):
        return str(int(value))
    if isinstance(value, (int, float, str)):
        return str(value)
    if isinstance(value, Sym):
        return value.text
    if isinstance(value, Choice):
        return "/".join(text_of(v) for v in value.values[:6])
    return getattr(value, "name", "?") if isinstance(value, Thing) else "?"


def negated(cond):
    return cond[1] if cond[0] == "not" else ("not", cond)


def condition(value):
    """An unknown value as the condition it's true under."""
    if isinstance(value, Sym) and value.cond:
        return value.cond
    return ("other", text_of(value))


FLIPPED = {"<": ">", ">": "<", "<=": ">=", ">=": "<=", "==": "==", "~=": "~="}


# ---------------------------------------------------------------------------------------------------
# 3. What a handler does.

def takes(cond):
    """Whether something's handed in, for it to hold."""
    return cond[0] in ("turnin", "anyof") or cond[0] in ("and", "or") and any(takes(c) for c in cond[1])


def set_later(body, inside=False):
    """The names a script's functions set that aren't their own: what it keeps from one event to the next."""
    found = set()
    if isinstance(body, tuple) and body and body[0] == "function":
        return set_later(body[3], True)
    if inside and isinstance(body, tuple) and body and body[0] == "assign":
        found |= {target[1] for target in body[1] if target[0] == "name"}
    if isinstance(body, (tuple, list)):
        for part in body:
            if isinstance(part, (tuple, list)):
                found |= set_later(part, inside)
    return found


class Node:
    def __init__(self, cond=None):
        self.cond, self.does = cond, []  # effects (tuples) and Nodes, in order

    def same(self, other):
        return (self.cond == other.cond and len(self.does) == len(other.does)
                and all(a.same(b) if isinstance(a, Node) and isinstance(b, Node) else a == b for a, b in zip(self.does, other.does)))

    def tidy(self):
        """Without the branches that do nothing; one that takes items is ("taken",)."""
        kept = []
        for did in self.does:
            if isinstance(did, Node):
                did.tidy()
                if not did.does:
                    if not did.cond or not takes(did.cond):
                        continue
                    did.does.append(("taken",))
                if any(isinstance(k, Node) and k.same(did) for k in kept):
                    continue  # the same for each of the trade window's slots
            kept.append(did)
        self.does = kept
        return self


class Scope:
    def __init__(self, parent=None):
        self.names, self.parent = {}, parent

    def find(self, name):
        scope = self
        while scope is not None:
            if name in scope.names:
                return scope
            scope = scope.parent
        return None


NEXT, RETURN, BREAK = "next", "return", "break"
ABSENT = object()


def lua_pattern(pattern):
    """A Lua pattern as Python's."""
    classes = {"a": "[A-Za-z]", "d": r"\d", "s": r"\s", "w": r"\w", "l": "[a-z]", "u": "[A-Z]", "p": r"[^\w\s]", "x": "[0-9a-fA-F]"}
    out, i, item = "", 0, False
    while i < len(pattern):
        c = pattern[i]
        if c == "%" and i + 1 < len(pattern):
            i += 1
            out += classes.get(pattern[i], re.escape(pattern[i]))
            item = True
        elif c == "[" and "]" in pattern[i + 1:]:
            end = pattern.index("]", i + 2)
            out += pattern[i:end + 1].replace("%", "\\")
            i, item = end, True
        elif c == "-" and item:
            out, item = out + "*?", False
        elif c in "*+?" and item:
            out, item = out + c, False
        elif c in "()" or (c == "^" and i == 0) or (c == "$" and i == len(pattern) - 1):
            out, item = out + c, False
        else:
            out, item = out + ("." if c == "." else re.escape(c)), True
        i += 1
    return out


class Lua:
    """The interpreter. `game` answers for the game's things: method(lua, thing, name, args) and the globals."""

    def __init__(self, game, load_module):
        self.game, self.load_module = game, load_module
        self.modules = {}
        self.globals = Scope()
        self.trail = None      # (container, key, old) of what's been set since the branch began
        self.node = Node()
        self.depth = self.steps = 0
        self.frames = []
        self.notes = []        # what couldn't be followed
        self.globals.names.update(self.library())
        self.globals.names.update(game.globals(self))

    # The parts of Lua's library the scripts use.
    def library(self):
        def table_of(**calls):
            return Table({name: Builtin(call) for name, call in calls.items()})

        def tonumber(value=None, base=10, *_):
            if isinstance(value, str):
                try:
                    return int(value, base) if re.fullmatch(r"\s*-?\w+\s*", value) else float(value)
                except ValueError:
                    return None
            return value

        def rand(low=None, high=None, *_):
            text = "random" if low is None else f"random 1-{text_of(low)}" if high is None else f"random {text_of(low)}-{text_of(high)}"
            return Sym(text, lambda op, other: ("chance", f"{text} {op} {text_of(other)}"))

        def rounded(how):
            return lambda value=None, *_: how(value) if isinstance(value, (int, float)) else value

        def insert(table=None, at=None, value=ABSENT, *_):
            if isinstance(table, Table):
                n = table.length()
                if value is ABSENT:
                    self.put(table.items, n + 1, at)
                elif isinstance(at, int):
                    for i in range(n, at - 1, -1):
                        self.put(table.items, i + 1, table.get(i))
                    self.put(table.items, at, value)

        def remove(table=None, at=None, *_):
            if not isinstance(table, Table) or not (n := table.length()):
                return None
            at = at if isinstance(at, int) else n
            gone = table.get(at)
            for i in range(at, n + 1):
                self.put(table.items, i, table.get(i + 1))
            return gone

        def concat(table=None, between="", *_):
            return text_of(between).join(text_of(table.get(i + 1)) for i in range(table.length())) if isinstance(table, Table) else Sym("list")

        def kind(value=None, *_):
            if unknown(value):
                return Sym("type")
            return ("nil" if value is None else "boolean" if isinstance(value, bool) else "number" if isinstance(value, (int, float))
                    else "string" if isinstance(value, str) else "table" if isinstance(value, Table)
                    else "function" if isinstance(value, (Function, Builtin)) else "userdata")

        import math
        return {
            "tonumber": Builtin(tonumber), "tostring": Builtin(lambda value=None, *_: value if unknown(value) else text_of(value)),
            "type": Builtin(kind), "print": Builtin(lambda *_: None), "error": Builtin(lambda *_: None),
            "require": Builtin(self.require), "setmetatable": Builtin(lambda table=None, *_: table),
            "pairs": Builtin(lambda table=None, *_: ("pairs", table)), "ipairs": Builtin(lambda table=None, *_: ("ipairs", table)),
            "unpack": Builtin(lambda table=None, *_: tuple(table.get(i + 1) for i in range(table.length())) if isinstance(table, Table) else Sym("list")),
            "math": table_of(random=rand, floor=rounded(math.floor), ceil=rounded(math.ceil), abs=rounded(abs), randomseed=lambda *_: None,
                             min=lambda *a: Sym("min") if any(not isinstance(v, (int, float)) for v in a) else min(a),
                             max=lambda *a: Sym("max") if any(not isinstance(v, (int, float)) for v in a) else max(a)),
            "table": table_of(insert=insert, remove=remove, concat=concat, sort=lambda *_: None,
                              getn=lambda table=None, *_: table.length() if isinstance(table, Table) else Sym("n")),
            "string": table_of(**{name: (lambda s=None, *a, name=name: self.string(s, name, a)) for name in
                                  ("find", "findi", "lower", "upper", "gsub", "format", "match", "gmatch", "sub", "len", "rep")}),
            "os": table_of(time=lambda *_: Sym("time"), date=lambda *_: Sym("date"), clock=lambda *_: Sym("time")),
        }

    def string(self, s, name, args):
        if isinstance(s, Sym) and s.ask and name in ("find", "findi", "match", "matchi"):
            return Sym(s.text, cond=s.ask("find", args[0] if args else None))
        if isinstance(s, (int, float)) and not isinstance(s, bool):
            s = text_of(s)
        if name in ("lower", "upper") and isinstance(s, Sym):
            return s
        if not isinstance(s, str) or any(unknown(a) and name not in ("format", "gsub") for a in args):
            return Sym(text_of(s))
        if name in ("lower", "upper"):
            return s  # shown to people: as it's written
        if name == "len":
            return len(s)
        if name == "rep":
            return s * args[0] if isinstance(args[0], int) else s
        if name == "sub":
            start, end = args[0], args[1] if len(args) > 1 else -1
            return s[start - 1 if start > 0 else max(len(s) + start, 0) if start else 0:end if end >= 0 else len(s) + end + 1]
        if name == "format":
            given = iter(args)
            return re.sub(r"%[-+ #0]*[\d.]*([a-zA-Z%])", lambda m: "%" if m[1] == "%" else text_of(next(given, None)), s)
        found = re.compile(lua_pattern(text_of(args[0])), re.I if name == "findi" else 0)
        if name == "gsub":
            return found.sub(lambda m: text_of(args[1]), s) if not isinstance(args[1], (Table, Function)) else s
        if name == "gmatch":
            return Sym("matches")
        m = found.search(s)
        if name == "match":
            return m and (m.group(1) if m.groups() else m.group())
        return m and m.start() + 1

    def require(self, name=None, *_):
        if name not in self.modules:
            self.modules[name] = True
            made = self.game.module(self, name)
            if made is None and (body := self.load_module(name)) is not None:
                returned = self.call(Function([], False, body, self.globals), [])
                made = True if returned is None else returned
            self.modules[name] = made
        return self.modules[name]

    # Setting something, remembered while a branch runs so it can be undone.
    def put(self, container, key, value):
        if self.trail is not None:
            self.trail.append((container, key, container.get(key, ABSENT)))
        container[key] = value

    def fork(self, runs, conds):
        """Each of `runs` from the same state; then the state is any of theirs that goes on. [status]"""
        outer = self.trail
        ends, statuses = [], []
        for run, cond in zip(runs, conds):
            self.trail = []
            status = run()
            statuses.append(status)
            changed = {}
            for container, key, old in self.trail:
                changed.setdefault((id(container), key), (container, key, old))
            ends.append((status, cond, {at: (c, k, c.get(k, ABSENT), old) for at, (c, k, old) in changed.items()}))
            for container, key, old in reversed(self.trail):
                if old is ABSENT:
                    container.pop(key, None)
                else:
                    container[key] = old
        self.trail = outer
        on = [(cond, state) for status, cond, state in ends if status == NEXT] or [(cond, state) for _, cond, state in ends]
        for at in {at: None for _, state in on for at in state}:
            container, key, _, old = next(state[at] for _, state in on if at in state)
            values = [(state[at][2] if at in state else old, cond) for cond, state in on]
            self.put(container, key, branched([(None if v is ABSENT else v, cond) for v, cond in values]))
        return statuses

    def under(self, cond, run):
        """run(), with what it does written under `cond`."""
        outer = self.node
        self.node = Node(cond)
        outer.does.append(self.node)
        try:
            return run()
        finally:
            self.node = outer

    def do(self, *effect):
        self.node.does.append(effect)

    # Statements.
    def block(self, body, scope):
        for statement in body:
            status = self.statement(statement, scope)
            if status != NEXT:
                return status
        return NEXT

    def statement(self, s, scope):
        self.steps += 1
        if self.steps > STEPS:
            raise LuaError("too long")
        kind = s[0]
        if kind == "local":
            for name, value in zip(s[1], self.values(s[2], scope, len(s[1]))):
                self.put(scope.names, name, value)
        elif kind == "assign":
            for target, value in zip(s[1], self.values(s[2], scope, len(s[1]))):
                self.assign(target, value, scope)
        elif kind == "call":
            self.eval(s[1], scope)
        elif kind == "localfunc":
            self.put(scope.names, s[1], None)
            self.put(scope.names, s[1], self.eval(s[2], scope))
        elif kind == "if":
            return self.branches(s[1], s[2], scope)
        elif kind == "do":
            return self.block(s[1], Scope(scope))
        elif kind == "return":
            values = self.values(s[1], scope, None)
            self.frames[-1].append(values[0] if len(values) == 1 else tuple(values) if values else None)
            return RETURN
        elif kind == "break":
            return BREAK
        else:
            return self.loop(s, scope)
        return NEXT

    def assign(self, target, value, scope):
        if target[0] == "name":
            where = scope.find(target[1]) or self.globals
            self.put(where.names, target[1], value)
        elif target[0] == "index":
            table, key = self.eval(target[1], scope), self.eval(target[2], scope)
            if isinstance(table, Table) and not unknown(key):
                self.put(table.items, self.key(key), value)

    def branches(self, arms, other, scope):
        """An if: a condition that's known picks its branch; the others are all gone down."""
        paths, before = [], []
        for cond, body in arms:
            value = self.eval(cond, scope)
            sure = self.truth(value)
            if sure is False:
                continue
            if sure is None:
                own = condition(value)
                paths.append((before + [own], body))
                before = before + [negated(own)]
            else:
                paths.append((before, body))
                break
        else:
            paths.append((before, other))
        if len(paths) == 1 and not paths[0][0]:
            return self.block(paths[0][1], Scope(scope))
        conds = [("and", c) if len(c) > 1 else c[0] if c else None for c, _ in paths]
        statuses = self.fork([lambda c=c, b=b: self.under(c, lambda: self.block(b, Scope(scope))) for c, (_, b) in zip(conds, paths)], conds)
        gone = [status for status in statuses if status != NEXT]
        if len(gone) == len(statuses):
            return RETURN if RETURN in gone else BREAK
        if gone:  # what follows is only for those that went on
            left = [c for c, status in zip(conds, statuses) if status == NEXT and c]
            if left:
                node = Node(left[0] if len(left) == 1 else ("or", left))
                self.node.does.append(node)
                self.node = node  # till the function ends (call puts it back)
        return NEXT

    def loop(self, s, scope):
        kind = s[0]
        if kind == "while":
            for _ in range(LOOPS):
                value = self.eval(s[1], scope)
                sure = self.truth(value)
                if sure is False:
                    break
                if sure is None:  # as an if: once
                    return NEXT if self.branches([(("value", value), s[2])], [], scope) == BREAK else NEXT
                if (status := self.block(s[2], Scope(scope))) != NEXT:
                    return NEXT if status == BREAK else status
        elif kind == "repeat":
            for _ in range(LOOPS):
                inner = Scope(scope)
                if (status := self.block(s[1], inner)) != NEXT:
                    return NEXT if status == BREAK else status
                if self.truth(self.eval(s[2], inner)) is not False:
                    break
        elif kind == "fornum":
            bounds = [self.eval(e, scope) for e in s[2]]
            step = bounds[2] if len(bounds) > 2 else 1
            if all(isinstance(b, (int, float)) for b in bounds) and step:
                values = []
                at = bounds[0]
                while (at <= bounds[1] if step > 0 else at >= bounds[1]) and len(values) < LOOPS:
                    values.append(at)
                    at += step
            else:
                values = [Sym(s[1])]
            return self.each([[v] for v in values], [s[1]], s[3], scope)
        elif kind == "forin":
            over = self.eval(s[2][0], scope)
            if isinstance(over, tuple) and over and over[0] in ("pairs", "ipairs") and isinstance(over[1], Table):
                table = over[1]
                rows = ([[k, v] for k, v in table.items.items() if v is not None] if over[0] == "pairs"
                        else [[i + 1, table.get(i + 1)] for i in range(table.length())])
            else:
                rows = [[Sym(name) for name in s[1]]]
            return self.each(rows[:LOOPS], s[1], s[3], scope)
        return NEXT

    def each(self, rows, names, body, scope):
        for row in rows:
            inner = Scope(scope)
            inner.names.update(zip(names, row + [None] * len(names)))
            status = self.block(body, inner)
            if status == BREAK:
                break
            if status == RETURN:
                return status
        return NEXT

    # Expressions.
    def values(self, exprs, scope, wanted):
        out = []
        for i, e in enumerate(exprs):
            value = self.eval(e, scope, many=i == len(exprs) - 1)
            if isinstance(value, tuple) and not (value and value[0] in ("pairs", "ipairs")):
                out.extend(value)
            else:
                out.append(value)
        if wanted is not None:
            out = (out + [None] * wanted)[:wanted]
        return out

    def truth(self, value):
        """True, False, or None when only a game knows."""
        if isinstance(value, Choice):
            sure = {self.truth(v) for v in value.values}
            return sure.pop() if len(sure) == 1 else None
        if isinstance(value, Sym):
            return None if value.cond or value.ask else True  # some thing or other of the game's: it's there
        return value is not None and value is not False

    def key(self, key):
        return int(key) if isinstance(key, float) and key == int(key) else key

    def index(self, table, key):
        if isinstance(table, Table):
            if isinstance(key, Sym):
                return choice(list(table.items.values())) if table.items else None  # any of them
            if isinstance(key, Choice):
                return choice([table.get(self.key(k)) for k in key.values if not unknown(k)])
            return table.get(self.key(key))
        if isinstance(table, Choice):
            return choice([self.index(t, key) for t in table.values])
        if isinstance(table, Thing):
            return self.game.field(self, table, key)
        if isinstance(table, str):
            return self.globals.names["string"].get(key)
        return Sym(f"{text_of(table)}.{text_of(key)}" if table is not None else "nil")

    def eval(self, e, scope, many=False):
        kind = e[0]
        if kind == "const" or kind == "value":
            return e[1]
        if kind == "name":
            where = scope.find(e[1])
            return where.names[e[1]] if where else None
        if kind == "index":
            return self.index(self.eval(e[1], scope), self.eval(e[2], scope))
        if kind == "paren":
            return self.eval(e[1], scope)
        if kind == "call":
            f = self.eval(e[1], scope)
            value = self.call(f, self.values(e[2], scope, None))
        elif kind == "method":
            thing = self.eval(e[1], scope)
            value = self.method(thing, e[2], self.values(e[3], scope, None))
        elif kind == "function":
            return Function(e[1], e[2], e[3], scope)
        elif kind == "table":
            made, at = Table(), 1
            for i, (key, item) in enumerate(e[1]):
                if key is not None:
                    k = self.eval(key, scope)
                    if not unknown(k):
                        made.items[self.key(k)] = self.eval(item, scope)
                    continue
                for value in self.values([item], scope, None if i == len(e[1]) - 1 else 1):
                    made.items[at] = value
                    at += 1
            return made
        elif kind == "more":
            value = scope.find("...").names["..."] if scope.find("...") else None
        elif kind == "unary":
            return self.unary(e[1], self.eval(e[2], scope))
        else:
            return self.binary(e, scope)
        if isinstance(value, tuple) and not many and not (value and value[0] in ("pairs", "ipairs")):
            return value[0] if value else None
        return value

    def method(self, thing, name, args):
        if isinstance(thing, Choice):
            found = [self.method(t, name, args) for t in thing.values[:1]]
            return found[0] if found else None
        if isinstance(thing, Table):
            return self.call(thing.get(name), [thing] + args)
        if isinstance(thing, Thing):
            return self.game.method(self, thing, name, args)
        if isinstance(thing, str) or isinstance(thing, Sym) and thing.ask and name in ("find", "findi", "match", "matchi", "lower", "upper"):
            return self.string(thing, name, args)
        return self.game.method(self, Thing("some", text_of(thing)), name, args)

    def call(self, f, args):
        if isinstance(f, Choice):
            f = f.values[0]
        if isinstance(f, Builtin):
            return f.call(*args)
        if not isinstance(f, Function):
            return Sym("?")
        if self.depth >= DEPTH:
            self.notes.append("calls too deep")
            return Sym("?")
        scope = Scope(f.scope)
        for i, name in enumerate(f.params):
            scope.names[name] = args[i] if i < len(args) else None
        if f.more:
            scope.names["..."] = tuple(args[len(f.params):])
        self.depth += 1
        self.frames.append([])
        node = self.node
        try:
            status = self.block(f.body, scope)
        finally:
            self.node = node
            self.depth -= 1
            returned = self.frames.pop()
        if status == NEXT and returned:
            returned.append(None)
        if len(returned) > 1:
            return choice([r[0] if isinstance(r, tuple) and r else r for r in returned])
        return returned[0] if returned else None

    def unary(self, op, value):
        if op == "not":
            sure = self.truth(value)
            return Sym("not " + text_of(value), cond=negated(condition(value))) if sure is None else not sure
        if op == "#":
            return value.length() if isinstance(value, Table) else len(value) if isinstance(value, str) else Sym("number of " + text_of(value))
        return -value if isinstance(value, (int, float)) else Sym("-" + text_of(value))

    def binary(self, e, scope):
        op = e[1]
        left = self.eval(e[2], scope)
        if op in ("and", "or"):
            sure = self.truth(left)
            if sure is not None:
                return self.eval(e[3], scope) if sure == (op == "and") else left
            right = self.eval(e[3], scope)
            if self.truth(right) is None or isinstance(right, bool):
                if isinstance(right, bool):
                    return left if right == (op == "and") else right
                parts = []
                for cond in (condition(left), condition(right)):
                    parts.extend(cond[1] if cond[0] == op else [cond])
                return Sym(f"{text_of(left)} {op} {text_of(right)}", cond=(op, parts))
            return choice([left, right])
        right = self.eval(e[3], scope)
        if op == "..":
            return text_of(left) + text_of(right)
        if op in FLIPPED:
            return self.compare(op, left, right)
        if isinstance(left, str) or isinstance(right, str):
            try:
                left, right = float(left), float(right)
            except (TypeError, ValueError):
                return Sym(f"{text_of(left)} {op} {text_of(right)}")
        if isinstance(left, (int, float)) and isinstance(right, (int, float)):
            try:
                return {"+": lambda: left + right, "-": lambda: left - right, "*": lambda: left * right, "/": lambda: left / right,
                        "%": lambda: left % right, "^": lambda: left ** right}[op]()
            except (ZeroDivisionError, OverflowError):
                return Sym("?")
        if isinstance(left, Choice) or isinstance(right, Choice):
            pairs = [(a, b) for a in (left.values if isinstance(left, Choice) else [left]) for b in (right.values if isinstance(right, Choice) else [right])]
            if len(pairs) <= 16 and all(isinstance(v, (int, float)) and not isinstance(v, bool) for pair in pairs for v in pair):
                return choice([self.binary(("binary", op, ("value", a), ("value", b)), scope) for a, b in pairs])
            return Sym("some number")
        # A count of what's been handed in, less one, is still that.
        for one in (left, right):
            if isinstance(one, Sym) and one.ask and getattr(one, "counts", False):
                return one
        return Sym(f"{text_of(left)} {op} {text_of(right)}")

    def compare(self, op, left, right):
        if isinstance(left, Choice) or isinstance(right, Choice):
            pairs = [(a, b) for a in (left.values if isinstance(left, Choice) else [left]) for b in (right.values if isinstance(right, Choice) else [right])]
            answers = [self.compare(op, a, b) for a, b in pairs]
            why = left.why if isinstance(left, Choice) and not isinstance(right, Choice) else None
            if why and all(isinstance(a, bool) for a in answers) and len(set(answers)) > 1:
                ways = [cond for cond, answer in zip(why, answers) if answer]
                return Sym("", cond=ways[0] if len(ways) == 1 else ("or", ways))
            if all(a is True for a in answers) or all(a is False for a in answers):
                return answers[0]
            return Sym("", cond=("other", f"{text_of(left)} {op} {text_of(right)}"))
        if isinstance(left, Sym) or isinstance(right, Sym):
            if not isinstance(left, Sym) or (not left.ask and right.__class__ is Sym and right.ask):
                left, right, op = right, left, FLIPPED[op]
            if isinstance(right, bool) and left.cond and op in ("==", "~="):
                return left if right == (op == "==") else Sym("", cond=negated(left.cond))
            if right is None and op in ("==", "~=") and not left.ask and not left.cond:
                return op == "~="
            cond = left.ask(op, right) if left.ask else None
            return Sym("", cond=cond or ("other", f"{text_of(left)} {op} {text_of(right)}"))
        if op in ("==", "~="):
            same = left is right if isinstance(left, (Table, Thing, Function)) else type(left) in (int, float) and type(right) in (int, float) and left == right or type(left) is type(right) and left == right
            return same == (op == "==")
        if isinstance(left, (int, float)) and isinstance(right, (int, float)) or isinstance(left, str) and isinstance(right, str):
            return {"<": left < right, ">": left > right, "<=": left <= right, ">=": left >= right}[op]
        return Sym("", cond=("other", f"{text_of(left)} {op} {text_of(right)}"))
