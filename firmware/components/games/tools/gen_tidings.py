#!/usr/bin/env python3
"""Checks and packs what "Tidings" is made of: content/tidings/*.txt -> src/angler/{fish_rows,pack,pack_ids}.inc.

    gen_tidings.py            check and write
    gen_tidings.py --check    check only

It stops at the first kind of fault: a row with a wrong number of columns or an unknown word, two animals with the same name, or with a drawing that differs in colour
only, a text that stands twice, a sentence that is too long for its page, an exclamation mark.
"""
import pathlib, re, struct, subprocess, sys, tempfile, zlib

here = pathlib.Path(__file__).resolve().parent.parent; src = here / "content" / "tidings"; out = here / "src" / "angler"
faults = []
def fault(s): faults.append(s)
def rows(name, n):
    for i, l in enumerate((src / name).read_text().split("\n"), 1):
        if not l.strip() or l[0] == "#": continue
        c = [x.strip() for x in l.split(" | ")]
        if len(c) != n: fault(f"{name}:{i}: {len(c)} columns, not {n}: {l[:60]}"); continue
        yield i, c

# ---- the texts ----
sections = {}                                   # name -> list of texts
seen = {}
def width(s): return sum(12 if ord(c) > 0x2E7F else 6 for c in s)
def say(section, s, most=0, twice=False):
    if "!" in s or "！" in s: fault(f"{section}: an exclamation mark: {s}")
    if most and width(s) > most: fault(f"{section}: {width(s)} pixels, at most {most}: {s}")
    if not twice and s and len(s) > 12:
        if s in seen: fault(f"{section}: stands twice (also in {seen[s]}): {s}")
        seen[s] = section
    sections.setdefault(section, []).append(s); return len(sections[section]) - 1

# ---- the families and the animals ----
kin = {}
for i, (key, en, zh) in rows("kin.txt", 3): kin[key] = len(kin); say("KinEn", en); say("KinZh", zh)
h = (out / "fish.h").read_text()
def names(prefix, enum): return {m for m in re.findall(rf"\b{prefix}([A-Z]\w*)\b", re.search(enum + r"[^{]*\{(.*?)\};", h, re.S)[1])}
places, hours, seasons, skies = names("k", "enum Place"), names("h", "enum Hours"), names("s", "enum Seasons"), names("w", "enum Skies")
hues, forms, pats, fins, tails, more = names("k", "enum Hue"), names("f", "enum FormId"), names("p", "enum Pat"), names("d", "enum FinId"), names("t", "enum TailId"), names("m", "enum More")
rares, baits, bites, fights = names("k", "enum Rare"), names("b", "enum Bait"), names("i", "enum BiteWay"), names("g", "enum FightWay")
def bits(where, s, known, wrap):
    v = s.split("+")
    for x in v:
        if x not in known: fault(f"{where}: unknown word {x}")
    return " | ".join(wrap(x) for x in v)
# ---- the words of the harbour: a table for each kind, its fields one after the other (Mark, Sign, Why, Ware, Word, Find) ----
WORDS_ = {"Mark": 4, "Sign": 6, "Why": 2, "Ware": 4, "Word": 2, "Find": 4}
for i, l in enumerate((src / "words.txt").read_text().split("\n"), 1):
    if not l or l[0] == "#": continue
    k, *v = [x.strip() for x in l.split("|")]
    if WORDS_.get(k) != len(v): fault(f"words.txt:{i}: {k} with {len(v)} fields"); continue
    for x in v: say(k, x, 0, True)
# ---- the radio: who speaks, and what is said when ----
CALLS = {m[1]: i for i, m in enumerate(re.finditer(r"\brc([A-Z]\w*)", re.search(r"enum Call[^{]*\{(.*?)\};", (out / "radio.h").read_text(), re.S)[1]))}
who_, radio_rows = {}, []
for i, l in enumerate((src / "radio.txt").read_text().split("\n"), 1):
    if not l or l[0] == "#": continue
    c = [x.strip() for x in l.split(" | ")]
    if l[0] == "@" and len(c) == 4: who_[c[0][2:]] = len(who_); say("RadioWho", c[1]); say("RadioWho", c[2]); say("RadioWho", c[3]); continue
    call = "".join(x.capitalize() for x in c[0].split("_"))
    if len(c) != 4 or call not in CALLS or c[1] not in who_: fault(f"radio.txt:{i}: {l[:60]}"); continue
    a = say("Radio", c[2], 330); say("Radio", c[3], 330); radio_rows.append((CALLS[call], who_[c[1]], a))
for n in set(CALLS) - {k for k in CALLS if any(r[0] == CALLS[k] for r in radio_rows)}: fault(f"radio.txt: nothing is said at {n}")
if len(radio_rows) > 128: fault("radio.txt: more than 128 lines (Radio::said_)")
# ---- the waters, and who was recorded there ----
waters, homes, water_rows = [], [], []
scenes = names("k", "enum Place")
for i, (key, en, zh, lat, lon, box, home, scene, route, layers, metres, se, sz) in rows("stops.txt", 13):
    w = f"stops.txt:{i} {key}"; bits(w, home, places, str)
    if scene not in scenes: fault(f"{w}: unknown scene {scene}")
    waters.append(key); homes.append(set(home.split("+")))
    say("WaterEn", en, 180); say("WaterZh", zh, 150); say("WaterSayEn", se, 600); say("WaterSayZh", sz, 600)
    water_rows.append(f"    {{{lat}f, {lon}f, P(k{') | P(k'.join(home.split('+'))}), k{scene}, {route}, {layers}, {metres}}},      // {key}")
if len(waters) > 64: fault("more than 64 waters")
seen_at = {}
for l in (src / "where.txt").read_text().split("\n"):
    if l and l[0] != "#": n, _, v = l.partition(" |"); seen_at[n] = {k: int(c) for k, c in (x.split(":") for x in v.split())}
also = {}
for i, (n, how, why) in rows("also.txt", 3):
    for x in how.split():
        if x[0] not in "+-" or x[1:] not in waters: fault(f"also.txt:{i}: {x}")
    also.setdefault(n, []).extend(how.split())
count_at = [0] * len(waters); nowhere = []
def where(name, place):      # recorded there (more than a single stray), and there is water of its kind
    mask = 0; at = seen_at.get(name, {}); most = max(at.values(), default=0); mine = set(place.split("+"))
    for k, w in enumerate(waters):
        few = 1 if mine & {"Trench"} else 2
        ok = at.get(w, 0) >= max(few, most * 0.0004) and bool(mine & homes[k])      # two cod in Hawaii, of a million elsewhere, are a mistake or a museum
        for x in also.get(name, []):
            if x[1:] == w: ok = x[0] == "+"
        if ok: mask |= 1 << k; count_at[k] += 1
    if not mask: nowhere.append(name)
    return mask
looks, fish_names, fish = {}, set(), []
for i, (en, zh, cm, pl, ho, se, sk, la, how, look, family, le, lz) in rows("fish.txt", 13):
    w = f"fish.txt:{i} {en}"
    for x in (en, zh):
        if x in fish_names: fault(f"{w}: the name {x} stands twice")
        fish_names.add(x)
    a, z = map(int, cm.split("-"));
    if not a < z: fault(f"{w}: sizes {cm}")
    ra, ba, bi, fi, force = how.split()
    for x, k in ((ra, rares), (ba, baits), (bi, bites), (fi, fights)):
        if x not in k: fault(f"{w}: unknown word {x}")
    if not 1 <= int(force) <= 20: fault(f"{w}: force {force}")
    guard = family.endswith("!"); family = family.rstrip("!")
    if family not in kin: fault(f"{w}: unknown family {family}"); continue
    t = look.split(); plain, named = [], {"fin": "Form", "tail": "Form", "more": ""}
    for x in t:
        if x.startswith("+"): named["more"] = x[1:]
        elif "=" in x: k, v = x.split("=", 1); named[k] = v
        else: plain.append(x)
    plain += [] if len(plain) > 7 else ["None", "0"]; plain += [] if len(plain) > 9 else ["None", "0", "InkH"]
    if len(plain) != 12: fault(f"{w}: a look of {len(plain)} words"); continue
    if plain[0] not in forms: fault(f"{w}: unknown outline {plain[0]}")
    for x in plain[2:7] + [plain[11]]:
        if x not in hues: fault(f"{w}: unknown colour {x}")
    for x in (plain[7], plain[9]):
        if x not in pats: fault(f"{w}: unknown pattern {x}")
    if named["fin"] not in fins: fault(f"{w}: unknown fin {named['fin']}")
    if named["tail"] not in tails: fault(f"{w}: unknown tail {named['tail']}")
    for x in filter(None, named["more"].split("+")):
        if x not in more: fault(f"{w}: unknown {x}")
    # the same outline, about the same height, pattern, fins and extras: then only the colours tell them apart
    key = (plain[0], int(plain[1]) // 8, plain[7], int(plain[8]) // 3, plain[9], named["fin"], named["tail"], named["more"])
    if key in looks: fault(f"{w}: drawn like {looks[key]}, but for the colours")
    looks[key] = en
    say("FishEn", en, 150); say("FishZh", zh, 150); say("LineEn", le, 420); say("LineZh", lz, 420)
    m = " | ".join("m" + x for x in named["more"].split("+") if x) or "0"
    mask = where(en, pl) if ra != "Legend" else 1 << list(waters).index({"Pier": "pier", "Reed": "reed", "Brook": "brook", "Mangrove": "mangrove", "Kelp": "kelp", "Ferry": "ferry", "Reef": "reef", "Rain": "rain", "IceEdge": "ice", "BlueWater": "blue", "Trench": "trench", "FarLight": "light"}[pl])
    fish.append(f"    {{0x{mask:x}ull, {a}, {z}, {bits(w, pl, places, lambda x: f'P(k{x})')}, {bits(w, ho, hours, lambda x: 'h' + x)}, {bits(w, se, seasons, lambda x: 's' + x)}, {bits(w, sk, skies, lambda x: 'w' + x)}, {la}, k{ra}, b{ba}, i{bi}, g{fi}, {force}, {kin[family]}, {int(guard)}, "
                f"{{f{plain[0]}, {plain[1]}, {', '.join('k' + x for x in plain[2:7])}, p{plain[7]}, {plain[8]}, p{plain[9]}, {plain[10]}, k{plain[11]}, d{named['fin']}, t{named['tail']}, {m}}}}},      // {en}")

# ---- the tales (src/angler/tale.h) ----
th = (out / "tale.h").read_text(); MOM = {m[1:].lower(): i for i, m in enumerate(re.search(r"enum Moment[^{]*\{ (.*?), kMoments", th)[1].split(", "))}
OP = {m[1:]: i for i, m in enumerate(re.search(r"enum CondOp[^{]*\{ (.*?), kConds", th)[1].split(", "))}; ST = {m[1:]: i for i, m in enumerate(re.search(r"enum StepOp[^{]*\{ (.*?), kSteps", th)[1].split(", "))}
finds, find_block = {}, b""                      # what bites and is no fish: its picture, and its number
for part in (here / "content" / "tidings" / "finds.txt").read_text().split("\n@ ")[1:]:
    n, *art = part.strip().split("\n"); finds[n] = len(finds); find_block += bytes((len(art), len(art[0]))) + b"".join(l.encode() + b"\0" for l in art)
    if len({len(l) for l in art}) != 1: fault(f"finds.txt: the rows of {n} differ in length")
if len(finds) != len(sections["Find"]) // 4: fault("finds.txt and the table Find in words.txt differ")
earth_block = bytes.fromhex("".join(l for l in (here / "content" / "tidings" / "earth.txt").read_text().split("\n") if l[:1] != "#"))
marks = {m.lower(): i for i, m in enumerate(re.search(r"enum MarkId \{ (.*?), mkMarkCount", (out / "world.cc").read_text(), re.S)[1].replace("mk", "").replace("\n", "").replace(" ", "").split(","))}
folk = {n: i for i, n in enumerate(("ink", "bo", "fen", "seven", "pip", "keeper"))}
fish_at = {l.split(" | ")[0].strip(): i for i, l in enumerate(x for x in (src / "fish.txt").read_text().split("\n") if x.strip() and x[0] != "#")}
scene_at = {m: i for i, m in enumerate(("pier", "reed", "brook", "mangrove", "kelp", "ferry", "reef", "rain", "ice", "blue", "trench", "light"))}
WORDS = {"hour": ("Hour", {"Dawn": 1, "Day": 2, "Dusk": 4, "Night": 8}), "sky": ("Sky", {"Clear": 1, "Cloud": 2, "Rain": 4, "Fog": 8, "Storm": 16, "Snow": 32}), "season": ("Season", {"Spring": 1, "Summer": 2, "Autumn": 4, "Winter": 8})}
CONDS = {"kinds": "Kinds", "day": "Day", "lamps": "Lamps", "boat": "Boat", "landed": "Landed", "empty": "Empty", "empties": "Empties", "size": "Size", "year": "Year", "visits": "Visits", "stamps": "Stamps", "sailed": "Sailed", "models": "Models",
         "works": "Works", "labels": "Labels", "gilts": "Gilts", "golds": "Golds", "forms": "Forms", "freed": "Freed", "orders": "Orders"}      # with a number: kinds>=30; sailed: thousands of km
SOUNDS = "foghorn gull splash bubbles horn door cat frog fanfare drip".split(); FEELS = "tick peck pull lift slow bite strike thud snap new rare old coin heart page lamp".split()
slots_file = src / "slots.txt"; slots = {}
if slots_file.exists(): slots = {k: int(v) for k, v in (l.split() for l in slots_file.read_text().split("\n") if l and l[0] != "#")}
names_file = src / "flags.txt"; flags, counts, tales, waiting = {}, {}, [], []      # flags and counts keep their numbers as well
if names_file.exists():
    for l in names_file.read_text().split("\n"):
        if l and l[0] != "#": k, n, v = l.split(); (flags if k == "flag" else counts)[n] = int(v)
PIECES = "ferry sextant glass clock compass spyglass hole well fall calm".split()      # enum PieceSet
CRAFTS = "pluck jig pump give rush twice shake trace".split()      # enum Craft
def flag(n): return flags.setdefault(n, len(flags))
def slot(n):
    if n not in slots: slots[n] = max(slots.values(), default=-1) + 1
    return slots[n]
def look(w, table, k, what):
    if k not in table: fault(f"{w}: unknown {what} {k}"); return 0
    return table[k]
def tale_text(w, s, most_en, most_zh):
    c = [x.strip() for x in s.split(" | ")]
    if len(c) != 2 or not all(c): fault(f"{w}: not two languages: {s[:50]}"); return 0
    if re.search(r"[\u3000-\u9fff]", c[0]): fault(f"{w}: Chinese on the English side")
    for x in re.findall(r"\{(\w+)\}", s):
        if x not in ("fish", "place", "name", "day", "kinds", "empty", "empties", "landed", "far", "mine", "when", "ago"): fault(f"{w}: unknown slot {x}")
    n = say("Tale", c[0], most_en, len(c[0]) < 24); say("Tale", c[1], most_zh, len(c[1]) < 12); return n // 2
def speaker(w, s):
    if not s: return 255
    if s == "me": return 254
    if s.startswith("guest"): return 16 + int(s[5:] or 0)
    return look(w, folk, s, "speaker")
known_flags, set_flags = {}, set(); film_of = []; FILMS = re.findall(r"^@ (\w+)", (src / "films.txt").read_text(), re.M)
for f in sorted(src.glob("tales*.txt"), key=lambda f: (len(f.name), f.name)):
    cur = None
    for i, l in enumerate(re.sub(r"\n\s*~ ", " ~ ", f.read_text()).split("\n"), 1):
        l = l.strip(); w = f"{f.name}:{i}"
        if not l or l[0] == "#": continue
        if l[0] == "@":
            c = l[1:].split(); cur = {"w": w, "id": c[1], "slot": slot(c[1]), "moment": look(w, MOM, c[0], "moment"), "who": 255, "odds": 50, "cool": 0, "gift": 0, "by": 0xffff, "cond": [], "step": []}
            if any(t["id"] == c[1] for t in tales): fault(f"{w}: {c[1]} stands twice")
            tales.append(cur)
            for x in c[2:]:
                no = x[0] == "!"; x = x.lstrip("!"); k, _, v = x.partition(":"); m = re.fullmatch(r"(\w+)>=(\d+)", x); a = None
                if k == "who": cur["who"] = speaker(w, v); continue
                if k in ("odds", "cool", "gift"): cur[k] = int(v); continue
                if k == "by": e, _, z = v.replace("_", " ").partition("/"); cur["by"] = tale_text(w, f"{e} | {z}", 100, 84); continue
                if m and m[1] in CONDS: a = (CONDS[m[1]], int(m[2]))
                elif m: a = ("Count", counts.setdefault(m[1], len(counts)) << 8 | int(m[2]))
                elif k in WORDS: a = (WORDS[k][0], sum(look(w, WORDS[k][1], q, k) for q in v.split("+")))
                elif k == "water": a = ("Water", waters.index(v) if v in waters else fault(f"{w}: unknown water {v}") or 0)
                elif k == "lamp": a = ("Lamp", waters.index(v) if v in waters else fault(f"{w}: unknown water {v}") or 0)
                elif k == "pieces": x = v.split("="); a = ("Pieces", PIECES.index(x[0]) << 8 | int(x[1]))      # pieces:ferry=6: six of its parts
                elif k == "skill": x = v.split("="); a = ("Skill", CRAFTS.index(x[0]) << 8 | int(x[1]))      # skill:pluck=3: good at it (craft.h: kMasters)
                elif k == "lesson": a = ("Lesson", CRAFTS.index(v))
                elif k == "been": a = ("Been", waters.index(v) if v in waters else fault(f"{w}: unknown water {v}") or 0)
                elif k == "scene": a = ("Scene", look(w, scene_at, v, "scene"))
                elif k == "moon": a = ("Moon", {"new": 0, "full": 4}[v])
                elif k in ("abroad", "none", "lantern"): a = (k.capitalize(), 0)
                elif k == "find": a = ("Find", look(w, finds, v, "find"))
                elif k == "flag": a = ("Flag", flag(v)); known_flags.setdefault(v, w)
                elif k in ("after", "done"): waiting.append((w, v)); a = (k.capitalize(), slot(v))
                elif k == "caught": a = ("Caught", look(w, fish_at, v.replace("_", " "), "animal"))
                elif k == "just": a = ("Just", look(w, kin, v, "family"))
                elif k == "mark": a = ("Mark", look(w, marks, v, "postmark"))
                elif k == "sday": a = ("SeasonDay", int(v))
                else: fault(f"{w}: unknown condition {x}"); continue
                cur["cond"].append((OP[a[0]], int(no), a[1]))
            continue
        if cur is None: fault(f"{w}: a step before the first tale"); continue
        b = 0; m = re.match(r"([1-4])>\s*", l)
        if m: b = int(m[1]); l = l[m.end():]
        letter = cur["moment"] >= MOM["post"] and not b; step = None; en, zh = (1600, 1300) if letter else (640, 500)
        if l[0] == "?":
            v = [x.strip() for x in l[1:].split("||")]; first = None
            if not 2 <= len(v) <= 3: fault(f"{w}: {len(v)} answers")
            for x in v: n = tale_text(w, x, 126, 126); first = n if first is None else first
            step = (ST["Ask"], b, 0, len(v), first, 0); cur["asks"] = len(v)
        elif l[0] == "+":
            c = l[1:].split(); k = c[0]; v = c[1]
            if k in ("stamps", "luck", "time", "lose"): step = (ST[k.capitalize()], b, 0, 0, int(v), 0)
            elif k == "find": step = (ST["Find"], b, 0, 0, look(w, finds, v, "find"), 0)
            elif k in ("flag", "clear"): step = (ST[k.capitalize()], b, 0, 0, flag(v), 0); set_flags.add(v)
            elif k == "count": step = (ST["Count"], b, 0, 0, counts.setdefault(v, len(counts)), int(c[2]))
            elif k == "post": waiting.append((w, v)); step = (ST["Post"], b, 0, 0, slot(v), int(c[2]))
            elif k == "fish": step = (ST["Catch"], b, 0, 0, look(w, fish_at, v.replace("_", " "), "animal"), int(float(c[2]) * 10))
            elif k == "piece": step = (ST["Piece"], b, 0, 0, PIECES.index(v), 0)
            elif k == "craft": step = (ST["Craft"], b, 0, 0, CRAFTS.index(v), 0)
            elif k == "film": film_of.append((w, v, len(cur["step"]))); step = (ST["Film"], b, 0, 0, FILMS.index(v) + 2 if v in FILMS else fault(f"{w}: unknown film {v}") or 0, 0)
            elif k == "sound": step = (ST["Sound"], b, 0, 0, SOUNDS.index(v), 0)
            elif k == "feel": step = (ST["Feel"], b, 0, 0, FEELS.index(v), 0)
            else: fault(f"{w}: unknown step {l}"); continue
        elif l.startswith("pic "):
            k, _, v = l[4:].partition(":"); step = (ST["PicFind"], b, 0, 0, look(w, finds, v, "find"), 0) if k == "find" else (ST["PicFish"], b, 0, 0, look(w, fish_at, v.replace("_", " "), "animal"), 0) if k == "fish" else (ST["PicWater"], b, 0, 0, 0, 0)
        else:
            m = re.match(r"(\w*):\s", l)
            if not m: fault(f"{w}: not a step: {l[:50]}"); continue
            if " // " in l:      # one after the other: "first // second | 先 // 后"
                e, _, z = l[m.end():].partition(" | "); e = e.split(" // "); z = z.split(" // ")
                if len(e) != len(z): fault(f"{w}: {len(e)} pages in English, {len(z)} in Chinese"); continue
                for x, y in zip(e, z): cur["step"].append((ST["Say"], b, speaker(w, m[1]), 1, tale_text(w, f"{x} | {y}", en, zh), 0))
                if b > cur.get("asks", 0): fault(f"{w}: an answer that is not offered")
                continue
            v = l[m.end():].split(" ~ "); first = None
            for x in v: n = tale_text(w, x, en, zh); first = n if first is None else first
            step = (ST["Say"], b, speaker(w, m[1]), len(v), first, 0)
        if b > cur.get("asks", 0): fault(f"{w}: an answer that is not offered")
        cur["step"].append(step)
# The neighbours live at home: what they say in person cannot happen elsewhere. (Unit 7 sails along; letters go everywhere.)
for t in tales:
    if t["moment"] in (MOM["dawn"], MOM["home"], MOM["night"]) and (t["id"].startswith("year.") or any(q[0] == ST["Say"] and q[2] in (0, 1, 2, 4, 5) for q in t["step"])) and not any(c[0] in (OP["Abroad"], OP["Water"]) for c in t["cond"]): t["cond"].append((OP["Abroad"], 1, 0))
# ---- the films (src/angler/film.h) ----
fh = (out / "film.h").read_text(); FOP = {m[1:].lower(): i for i, m in enumerate(re.search(r"enum FilmOp[^{]*\{ (.*?), kFilmOps", fh)[1].split(", "))}; FIF = {m[1:].lower().removeprefix("if"): i for i, m in enumerate(re.search(r"enum FilmIf[^{]*\{ (.*?) \}", fh)[1].split(", "))}
for a_, b_ in (("boat", "boatof"), ("paper", "paperof")): FOP[a_] = FOP[b_]
FSND = re.findall(r'"([a-z-]+)"', re.search(r"kNames\[\] = \{(.*?)\}", (out / "film.cc").read_text())[1]); INKS = "cream warm red berry sea glow white honey plum sky".split(); EASE = "soft even in out over".split()
MOODS = "calm stern shocked shut knowing reading blink rise doubt idea net".split(); POSES = "stand sit oh flat open shut tight walk".split(); films = []; film_part = []
# "= name" begins a group of lines, "+ name [seconds]" puts it into a film, so much later; "$" in it stands for what is written after the seconds
groups = {}; lines_ = []; into = None
for i, l in enumerate((src / "films.txt").read_text().split("\n"), 1):
    l = l.strip(); w = f"films.txt:{i}"
    if l[:1] == "=": into = groups.setdefault(l[1:].strip(), []); continue
    if l[:1] == "@": into = None
    if l[:1] == "+":
        c = l[1:].split(None, 2); later = float(c[1]) if len(c) > 1 else 0
        for g in groups.get(c[0]) or [fault(f"{w}: unknown group {c[0]}") or "0-0 black"]:
            t_, rest = g.split(None, 1); t_ = "-".join(f"{float(x) + later:g}" for x in t_.split("-")); (lines_ if into is None else into).append((w + "+", f"{t_} {rest}".replace("$", c[2] if len(c) > 2 else "")) if into is None else f"{t_} {rest}")
        continue
    if not l or l[0] == "#": continue
    if into is None: lines_.append((w, l))
    else: into.append(l)
for w, l in lines_:
    if l[0] == "@":
        c = l[1:].split(); films.append([c[0], round(float(c[1]) * 100), round(float(c[2]) * 100), len(film_part), 0]); continue
    c, _, words = l.partition(" | "); c = c.split(); a_, _, b_ = c[0].partition("-"); a_ = round(float(a_) * 100); b_ = round(float(b_) * 100) if b_ else a_; op = look(w, FOP, c[1], "part"); q = {k: (0, 0) for k in "xysk"}; q["k"] = (100, 100); ease = when = aux = 0; who = 254; text = 0xffff
    if w[-1] == "+": b_ = min(b_, films[-1][1])      # a group ends with the film
    if b_ > films[-1][1]: fault(f"{w}: longer than the film")
    for x in c[2:]:
        k, _, v = x.partition(":")
        if k in q and len(k) == 1: u, _, v2 = v.partition(">"); m_ = 100 if k == "k" else 10; q[k] = (round(float(u) * m_), round(float(v2 or u) * m_))
        elif k in EASE: ease = EASE.index(k)
        elif k == "if": when = look(w, FIF, v, "condition")
        elif k == "who": who = 253 if v == "it" else speaker(w, v)
        elif k == "of": text = look(w, fish_at, v.replace("_", " "), "animal")
        elif k == "ink": aux = INKS.index(v)
        elif k == "face": aux = MOODS.index(v)
        elif k == "pose": aux = POSES.index(v)
        elif k == "as": aux = int(v)
        elif k == "find": aux = look(w, finds, v, "find") | aux & 0xff00
        elif k == "times": aux = aux & 255 | {"1": 0, "2": 1, "4": 2, "8": 3}[v] << 8
        elif c[1] == "sound" and k in FSND: aux = FSND.index(k)
        elif c[1] == "feel" and k in FEELS: aux = FEELS.index(k)
        else: fault(f"{w}: unknown word {x}")
    if words:
        v = [x.strip() for x in words.split(" | ")]
        if len(v) != 2: fault(f"{w}: not two languages")
        else: text = say("Film", v[0], 380, len(v[0]) < 24) // 2; say("Film", v[1], 380, len(v[1]) < 12)
    film_part.append(struct.pack("<BBBBHH8hHH", op, ease, when, who, a_, b_, *(z for k in "xysk" for z in q[k]), text, aux)); films[-1][4] += 1
sections.setdefault("Film", [])
# ---- the certificates (src/angler/cert.h) ----
ch = (out / "cert.h").read_text(); CKEY = {m[2:].lower(): i for i, m in enumerate(re.search(r"enum CertKey[^{]*\{ (.*?), kCertKeys", ch)[1].split(", "))}; CGRADE = {m[2:].lower(): i for i, m in enumerate(re.search(r"enum CertGrade[^{]*\{ (.*?), kCertGrades", ch)[1].split(", "))}
cert_rows = []; pens = {"one": [], "two": []}
for i, l in enumerate((src / "certs.txt").read_text().split("\n"), 1):
    if not l.strip() or l[0] == "#": continue
    w = f"certs.txt:{i}"; c = [x.strip() for x in l.split(" | ")]
    if c[0] in pens and len(c) == 3: pens[c[0]].append((c[1], c[2])); continue
    if len(c) != 7: fault(f"{w}: {len(c)} columns"); continue
    cert_rows.append(struct.pack("<BBH", look(w, CKEY, c[0], "key"), look(w, CGRADE, c[2], "grade"), int(c[1])))
    say("Cert", c[3], 150, len(c[3]) < 24); say("Cert", c[4], 130, True); say("Cert", c[5], 560); say("Cert", c[6], 420)
if len(cert_rows) > 64: fault("more than 64 certificates")
for k, n in (("kinds", len(fish)), ("lamps", len(waters)), ("boxes", len(waters) * 4)):      # the last certificate of each is for all of them: it has to grow with them
    top = max(struct.unpack("<BBH", r)[2] for r in cert_rows if r[0] == look("certs.txt", CKEY, k, "key"))
    if top != n: fault(f"certs.txt: the last row of {k} says {top}, there are {n}")
if len(pens["one"]) != len(pens["two"]): fault("certs.txt: not as many first words as second ones")
for k in ("one", "two"):
    for e, z in pens[k]: say("Pen", e, 66, True); say("Pen", z, 66, True)
if len(films) > 120: fault("more than 120 films")
ids_told = {t["id"] for t in tales}
for w, n in waiting:
    if n not in ids_told: fault(f"{w}: there is no tale {n}")
for n, w in known_flags.items():
    if n not in set_flags: fault(f"{w}: nothing ever sets the flag {n}")
for t in tales:
    if not t["step"]: fault(f"{t['w']}: no steps")
if max(slots.values(), default=0) >= 1024: fault("more than 1024 slots")
if len(flags) > 128 or len(counts) > 16: fault("too many flags or counts")

if faults: print("\n".join(faults[:60])); print(len(faults), "faults"); sys.exit(1)

# ---- packing: blocks of at most 8 KB, each language by itself (it packs better, and only one is shown) ----
order = sorted(sections, key=lambda k: list(sections).index(k)); texts, ids = [], []
for k in order: ids.append((k, len(texts), len(sections[k]))); texts += [t.encode() + b"\0" for t in sections[k]]
print(len(fish), "animals in", len(kin), "families,", len(texts), "texts,", sum(map(len, texts)), "bytes")
print("kinds at each water: " + ", ".join(f"{w} {n}" for w, n in zip(waters, count_at)))
if nowhere: print(f"at home nowhere ({len(nowhere)}): " + ", ".join(nowhere))
if "--check" in sys.argv: sys.exit(0)
note = "// Written by tools/gen_tidings.py from content/tidings/. Do not edit.\n"
def put(path, data):      # a file that has not changed keeps its date, and nothing is built again because of it
    data = data if isinstance(data, bytes) else data.encode()
    if not path.exists() or path.read_bytes() != data: path.write_bytes(data)
put(out / "water_rows.inc", note + "\n".join(water_rows) + "\n")
# the table of the animals, as the compiler lays it out: both processors are little-endian and align alike (fish.h asserts the size)
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t); (t / "rows.cc").write_text('''#include <cstdio>
#include "angler/fish.h"
using namespace games; using namespace games::tide;
static Species k[] = {
%s
};
const Species* games::tide::kFish = k;
const char* games::tide::Text(int) { return ""; }
int main() {      // each is drawn once, to see how high it is
    for (int i = 0; i < int(sizeof k / sizeof *k); ++i) { Pen p(200, 200); p.Clear(); Dress d; d.t = 0.5f; d.plate = true; DrawFish(p, i, 100, 100, 60, d); int a = 999, b = -1; for (int j = 0; j < 40000; ++j) if (p.data[j]) a = std::min(a, j / 200), b = std::max(b, j / 200); k[i].high = uint8_t((b - a + 1) * 100 / 60); }
    fwrite(k, sizeof *k, sizeof k / sizeof *k, stdout);
}
''' % "\n".join(fish))
    subprocess.run(["g++", "-std=gnu++20", "-O1", "-w", "-I", here / "src", "-I", here / "include", "-o", t / "rows", t / "rows.cc", *(here / "src" / f for f in ("angler/fish_art.cc", "angler/fish_data.cc", "pen.cc", "parts.cc", "cards.cc", "keep.cc"))], check=True); table = subprocess.run([t / "rows"], check=True, capture_output=True).stdout
row_b, step_b, cond_b, n_s, n_c = b"", b"", b"", 0, 0
for t in tales:
    row_b += struct.pack("<HBBBBHHBBHH", t["slot"], t["moment"], t["who"], t["odds"], t["cool"], n_c, n_s, len(t["cond"]), len(t["step"]), t["by"], t["gift"])
    for op, no, a in t["cond"]: cond_b += struct.pack("<BBH", op, no, a)
    for x in t["step"]: step_b += struct.pack("<BBBBHH", *x)
    n_c += len(t["cond"]); n_s += len(t["step"])
tale_block = struct.pack("<4I", len(tales), n_s, n_c, 0) + row_b + step_b + cond_b
put(names_file, "# The numbers of the flags and counts in a saved game. Written by tools/gen_tidings.py; never change or remove a line.\n" + "".join(f"flag {k} {v}\n" for k, v in flags.items()) + "".join(f"count {k} {v}\n" for k, v in counts.items()))
put(slots_file, "# The number of every tale in a saved game. Written by tools/gen_tidings.py; never change or remove a line.\n" + "".join(f"{k} {v}\n" for k, v in slots.items()))
print(len(tales), "tales:", ", ".join(f"{k} {sum(t['moment'] == v for t in tales)}" for k, v in MOM.items()), "|", len(flags), "flags")
at, where_ = 0, []
for t in texts: where_.append(at); at += len(t)
# ---- how rare each kind is in each water: a table of its own for every water. The kinds that live there are put in order (how rare at all, and how few of all records of
# the kind were made here), and the order is cut: 40 % common, 28 % not so common, 19 % rare, the rest very rare; the last one is hardly believed there. ----
import math
fish_rows = [c for _, c in rows("fish.txt", 13)]; grade = bytearray(len(waters) * len(fish_rows)); RARE = {"Common": 0, "Uncommon": 1, "Rare": 2, "Prized": 3, "Legend": 4}
masks = [int(re.search(r"0x([0-9a-f]+)ull", f)[1], 16) for f in fish]; per = []
for k in range(len(waters)):
    v = []
    for i, c in enumerate(fish_rows):
        base = RARE[c[8].split()[0]]; grade[k * len(fish_rows) + i] = base
        if not masks[i] >> k & 1 or base == 4: continue
        at = seen_at.get(c[0], {}); most = max(at.values(), default=0); n = at.get(waters[k], 0); spread = min(2.0, -math.log10(n / most) * 0.55) if n and most else 1.2
        if k < 12: spread = 0.35 * (len(c[3].split("+")) - 1)      # at home there are no records to go by: who lives in several waters is at home in none
        v.append((base + spread + zlib.crc32(f"{waters[k]} {c[0]}".encode()) % 100 / 400, i))
    v.sort(); n = len(v); cut = [round(n * 0.4), round(n * 0.68), round(n * 0.87)]
    for r, (_, i) in enumerate(v): grade[k * len(fish_rows) + i] = 4 if r == n - 1 and k >= 12 else sum(r >= x for x in cut)
    per.append([sum(grade[k * len(fish_rows) + i] == g for _, i in v) for g in range(5)])
print("grades at each water:", ", ".join(f"{w} {'/'.join(map(str, p))}" for w, p in zip(waters, per)))
radio_at = next(b for k, b, _ in ids if k == "Radio"); radio_block = b"".join(struct.pack("<BBH", c, w, radio_at + a) for c, w, a in radio_rows)
blocks = {"radio": radio_block, "grade": bytes(grade), "finds": find_block, "earth": earth_block, "where": struct.pack(f"<{len(where_)}I", *where_), "text": b"".join(texts), "fish": table, "tales": tale_block, "certs": b"".join(cert_rows), "films": struct.pack("<2I", len(films), len(film_part)) + b"".join(struct.pack("<4H", *f[1:]) for f in films) + b"".join(film_part)}
ids_ = "enum TextId : int {\n" + "".join(f"    x{k} = {b}, n{k} = {n},\n" for k, b, n in ids) + f"    kTexts = {len(texts)}\n}};\nconstexpr int kFishCount = {len(fish)};\n"
ids_ += "enum Family : int {" + ", ".join(f"fam{k.capitalize()} = {v}" for k, v in kin.items()) + "};\n"
ids_ += "constexpr uint16_t kTrail[12][3] = {" + ", ".join("{" + ", ".join(str(slots.get(f"old.{q}{k}", 0xffff)) for k in (1, 2, 3)) + "}" for q in ("pier", "reed", "brook", "mangrove", "kelp", "ferry", "reef", "rain", "ice", "blue", "trench", "light")) + "};      // the letters that lead to the old one of each water of the home coast\n"
ids_ += "enum FilmTitle : int {" + ", ".join(f" fi{n[0].capitalize()}{n[1:]} = {i + 2}" for i, n in enumerate(f[0] for f in films)) + " };\n"
fish_h = re.sub(r"#if TIDE_POCKET\n.*?#else\n(.*?\n)#endif\n", r"\1", (here / "src/angler/fish.h").read_text(), flags=re.S)      # what only the pocket edition reads does not make a new file for the full one
key = zlib.crc32((ids_ + str(len(table)) + fish_h + fh + th + ch).encode()); blocks["id"] = struct.pack("<I", key)      # program and file must agree on the numbers, not on the words
put(out / "pack_ids.inc", note + ids_ + f"constexpr uint32_t kContentKey = 0x{key:08x};\n")
target = here / "content" / "tidings.pak"
if "--page" in sys.argv:      # for the page of the certificates (web/): the same numbers, but no letter, no event and no film, which nobody shall read before the sea brings them
    target = pathlib.Path(sys.argv[sys.argv.index("--page") + 1]); mute = {i for k, b, n in ids if k in ("Tale", "Film", "Mark", "Sign", "Why", "Ware", "Word", "Find", "LineEn", "LineZh", "WaterSayEn", "WaterSayZh", "Radio", "RadioWho") for i in range(b, b + n)}
    short = [b"\0" if i in mute else t for i, t in enumerate(texts)]; at = 0; places = []
    for t in short: places.append(at); at += len(t)
    blocks |= {"text": b"".join(short), "where": struct.pack(f"<{len(places)}I", *places), "tales": bytes(8), "films": bytes(8), "radio": b""}
if "--whole" in sys.argv: target = pathlib.Path(sys.argv[sys.argv.index("--whole") + 1])      # for the game in a browser (web/play): everything, elsewhere
def pack(target, blocks):
    body, table_ = b"", b""; begin = 16 + 24 * len(blocks); begin += -begin % 8
    for name, d in blocks.items(): table_ += struct.pack("<16sII", name.encode(), begin + len(body), len(d)); body += d + bytes(-len(d) % 8)
    rest = table_.ljust(begin - 16, b"\0") + body
    put(target, struct.pack("<4sIII", b"PACK", len(blocks), 16 + len(rest), zlib.crc32(rest)) + rest); print(target.name, 16 + len(rest), "bytes")
pack(target, blocks)

# ---- the pocket edition (edition.h, docs/pocket.md). Two contents with the same numbers: a small one that is a part of the program, with the old pier alone, and the
# whole one, which lies outside it, in parts, at the free ends of data partitions. Without the whole one the card plays the small one. ----
CONTENT = 1      # goes up by one whenever the parts are given out anew; the card shows it, and the check sum of every part
PARTS = (("uianim", 0x5C000, 0x64000), ("bootanim", 0x78000, 0x48000))      # and in reserve: ("fonts", 0xD0000, 0x30000). Partition, where in it, how much room: the same table as kParts in src/angler/text.cc
if target == here / "content" / "tidings.pak":
    def optional(n): q = here / "content" / "tidings" / n; return q.read_bytes() if q.exists() else b""      # made by host/pocket_sounds.cc and tools/gen_font.py
    WATERS = 1; first = {k: b for k, b, _ in ids}; have = [i for i, m in enumerate(masks) if m & (1 << WATERS) - 1]; row_of = {i: r + 1 for r, i in enumerate(have)}; size = len(table) // len(fish)
    want = {first[k] + i for k in ("FishEn", "FishZh", "LineEn", "LineZh") for i in have} | {first[k] + i for k in ("WaterEn", "WaterZh") for i in range(WATERS)} | {i for k, b, n in ids if k in ("Radio", "RadioWho", "Find") for i in range(b, b + n)}
    want |= {first["Mark"] + i for i in range(len(sections["Mark"])) if i % 4 < 2} | {first["Ware"] + i for i in range(100, 124)}      # the baits
    want = sorted(want); offs = []; text = b"\0"
    for i in want: offs.append(len(text)); text += texts[i]
    assert len(text) < 65536
    # The sounds of the program: what the pier needs, but for the long ones that are heard seldom; the mixer has something like them (kLike in pocket_sound.cc). The whole content has all.
    sounds = optional("pocket.snd"); SELDOM = {"lit", "lamp-on", "fanfare", "foghorn", "old", "morning", "postmark", "place", "thunder-near", "friend", "door", "built", "cat", "chat", "horn", "bubbles", "frog", "letter", "set-out", "step-left", "step-right", "creak"}
    def fewer(block):
        if not block: return block
        n, = struct.unpack_from("<I", block); grains = [struct.unpack_from("<14sBBII", block, 4 + 24 * i) for i in range(n)]; keep = [g for g in grains if g[0].split(b"\0")[0].decode() not in SELDOM and not (g[0].startswith(b"count") and g[1] & 15 > 3)]
        head = 4 + 24 * len(keep); rows_, data = b"", b""
        for name, step, begin, at, m in keep: rows_ += struct.pack("<14sBBII", name, step, begin, head + len(data), m); data += block[at:at + (m + 1) // 2]
        return struct.pack("<I", len(keep)) + rows_ + data
    small = {"id": blocks["id"], "number": struct.pack(f"<{2 * len(want)}H", *want, *offs), "text": text, "of": struct.pack("<720H", *(row_of.get(i, 0) for i in range(720))), "fish": bytes(size) + b"".join(table[i * size:(i + 1) * size] for i in have),
              "grade": b"".join(bytes([0]) + bytes(grade[w * len(fish_rows) + i] for i in have) for w in range(WATERS)), "finds": find_block, "radio": radio_block, "tales": bytes(16), "sounds": fewer(sounds), "font": optional("pocket_small.fnt")}
    print("pocket:", len(have), "animals,", len(want), "texts;", ", ".join(f"{k} {len(v)}" for k, v in small.items())); pack(here / "content" / "tidepock.pak", small)
    # The whole: the texts in pieces of less than 64 KB, so that two bytes say where one begins; those of the films, the certificates and the pen names stay at home.
    mute = {i for k, b, n in ids if k in ("Film", "Cert", "Pen") for i in range(b, b + n)}; pieces, begin, offs = [b"\0"], [0], []
    ours = {b"A boat that is also a lamp. Crosses oceans.": "A boat that is also a lamp. For the trench and the far light.", "既是船，也是灯，能过大洋。".encode(): "既是船，也是灯。能到海沟和远灯。"}; given = 0      # no voyages here yet
    for i, t in enumerate(texts):
        if t.rstrip(b"\0") in ours: t = ours[t.rstrip(b"\0")].encode() + b"\0"; given += 1
        if len(pieces[-1]) + len(t) > 65000: pieces.append(b"\0"); begin.append(i)
        offs.append(0 if i in mute or t == b"\0" else len(pieces[-1]))
        if offs[-1]: pieces[-1] += t
    if given != len(ours): sys.exit("a sentence of the pocket edition has nothing to stand for")
    whole = {"where": struct.pack(f"<{len(offs)}H", *offs), "begin": struct.pack(f"<{len(begin)}H", *begin), "fish": table} | {k: blocks[k] for k in ("grade", "finds", "radio", "tales")} | {"sounds": sounds, "font": optional("pocket.fnt")} | {f"text{k}": t for k, t in enumerate(pieces)}
    left = [room - 1024 for _, _, room in PARTS]; part = [{} for _ in PARTS]      # the largest first, each into the first part that has room for it
    for k, v in sorted(whole.items(), key=lambda q: -len(q[1])):
        n = next((i for i, r in enumerate(left) if r >= len(v) + 32), None)
        if n is None: sys.exit(f"the whole content of the pocket edition does not fit: {k}, {len(v)} bytes, left {left}")
        part[n][k] = v; left[n] -= len(v) + 32
    print("pocket, whole:", sum(map(len, whole.values())), "bytes in", len(pieces), "pieces of text; left in the parts:", left)
    for n, q in enumerate(part): pack(here / "content" / f"tidepock.{n}.pak", {"id": blocks["id"], "ver": struct.pack("<3I", CONTENT, n, len(PARTS))} | q)
