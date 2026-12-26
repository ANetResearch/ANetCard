#!/usr/bin/env python3
"""Asks GBIF, the Global Biodiversity Information Facility (www.gbif.org), which of the animals of "Tidings" have been recorded round each of its waters.

    where_tidings.py <folder for the answers>

Reads content/tidings/{latin,stops}.txt, writes content/tidings/where.txt: how many records of each species lie in the box of each water. Only this run needs the network;
the game is built from where.txt. Answers are kept in the folder, so that a second run asks only what is new. What records cannot say (the deep, shy animals) is added
by hand in content/tidings/also.txt, with the reason.
"""
import json, pathlib, sys, time, urllib.parse, urllib.request, zlib
here = pathlib.Path(__file__).resolve().parent.parent / "content" / "tidings"; store = pathlib.Path(sys.argv[1]); store.mkdir(parents=True, exist_ok=True)
API = "https://api.gbif.org/v1/"
def ask(name, url):
    f = store / (name.replace(" ", "_").replace("/", "_") + ".json")
    if f.exists(): return json.loads(f.read_text())
    for k in range(5):
        try:
            with urllib.request.urlopen(urllib.request.Request(API + url, headers={"User-Agent": "tidings-build/1.0"}), timeout=90) as r: d = json.load(r)
            f.write_text(json.dumps(d)); time.sleep(0.15); return d
        except Exception as e: print("again:", name, e, file=sys.stderr); time.sleep(3 * (k + 1))
    raise SystemExit("no answer for " + name)
def rows(n): return [[x.strip() for x in l.split(" | ")] for l in (here / n).read_text().split("\n") if l.strip() and l[0] != "#"]
keys = {}
for en, latin in rows("latin.txt"):
    d = ask("name " + latin, "species/match?strict=true&kingdom=Animalia&name=" + urllib.parse.quote(latin))
    if d.get("rank") != "SPECIES" or "speciesKey" not in d: print(f"UNKNOWN  {en}: {latin}: {d.get('matchType')} {d.get('rank')} {d.get('canonicalName')}")
    else: keys[en] = d["speciesKey"]
basis = "&".join("basisOfRecord=" + b for b in ("HUMAN_OBSERVATION", "OBSERVATION", "MACHINE_OBSERVATION", "PRESERVED_SPECIMEN", "MATERIAL_SAMPLE", "OCCURRENCE", "MATERIAL_CITATION"))
found = {en: {} for en in keys}; back = {}
for en, k in keys.items(): back.setdefault(str(k), []).append(en)
for s in rows("stops.txt"):
    lat, lon = s[5].split(); a, b = lat.split(".."); c, d = lon.split("..")
    n = total = 0; all_ = sorted(set(keys.values()))
    for part in range(0, len(all_), 125):      # exactly our species, some at a time: a list of all that lives there is cut off after a thousand
        some = zlib.crc32(repr(all_[part:part + 125]).encode())      # the answer belongs to this group and no other
        q = ask(f"at {s[0]} {some:x}", f"occurrence/search?limit=0&hasGeospatialIssue=false&occurrenceStatus=PRESENT&decimalLatitude={a},{b}&decimalLongitude={c},{d}&{basis}&" + "&".join(f"speciesKey={k}" for k in all_[part:part + 125]) + "&facet=speciesKey&facetLimit=1000")
        total += q["count"]
        for e in (q["facets"] or [{"counts": []}])[0]["counts"]:
            for en in back.get(e["name"], []): found[en][s[0]] = e["count"]; n += 1
    print(f"{s[0]:11} {total:9} records, {n:4} of ours", flush=True)
o = ["# How many records of each animal lie in the box of each water (stops.txt). Source: GBIF, the Global Biodiversity Information Facility, www.gbif.org,", "# asked by tools/where_tidings.py on " + time.strftime("%Y-%m-%d") + ". Do not edit; additions belong into also.txt.", "# name | water:records ..."]
for en, _ in rows("latin.txt"): o.append(f"{en} | " + " ".join(f"{k}:{v}" for k, v in found.get(en, {}).items()))
(here / "where.txt").write_text("\n".join(o) + "\n")
