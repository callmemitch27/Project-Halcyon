#!/usr/bin/env python3
"""Writes components/trade/trade_data.c: the facts about species and moves that
the trade partner's creator needs, in a format of its own.

    python3 trade_data.py POKECRYSTAL POKERED > ../components/trade/trade_data.c

POKECRYSTAL and POKERED are local copies of github.com/pret/pokecrystal and
github.com/pret/pokered. They are read as a source of facts; nothing is copied.
Released under the GNU General Public License v3.0."""
import pathlib
import re
import subprocess
import sys

crystal, red = (pathlib.Path(p) for p in sys.argv[1:3])


def read(root, path):
    return re.sub(r";.*", "", (root / path).read_text())


def constants(path, stop=None):
    """Names of a const list, in order."""
    out, value = {}, None
    for line in read(crystal, path).splitlines():
        m = re.match(r"\s*const_def\s*(\d*)\s*$", line)
        if m:
            if value is not None and out:
                break
            value = int(m[1] or 0)
        m = re.match(r"\s*const (\w+)", line)
        if m and value is not None:
            out[m[1]] = value
            value += 1
        if stop and stop in out:
            break
    return out


species = constants("constants/pokemon_constants.asm", "CELEBI")
moves = constants("constants/move_constants.asm", "BEAT_UP")
assert species["CELEBI"] == 251 and moves["BEAT_UP"] == 251
names = re.findall(r'dname "(.+?)"', read(crystal, "data/pokemon/names.asm"))[:251]
move_names = re.findall(r'li "(.+?)"', read(crystal, "data/moves/names.asm"))[:251]
pps = [int(m) for m in re.findall(r"^\s*move (?:[^,]+,){5}\s*(\d+),", read(crystal, "data/moves/moves.asm"), re.M)]
assert len(names) == len(move_names) == len(pps) == 251
items = read(crystal, "constants/item_constants.asm")
machines = re.findall(r"^\s*add_(?:tm|hm|mt) (\w+)", items, re.M)
assert len(machines) == 60
ITEMS = {"-1": 0, "KINGS_ROCK": 0x52, "METAL_COAT": 0x8F, "DRAGON_SCALE": 0x97, "UP_GRADE": 0xAC}
GROWTH = re.findall(r"^\s*const (GROWTH_\w+)", read(crystal, "constants/pokemon_data_constants.asm"), re.M)

# ---- evolutions and moves by level, in species order
pointers = re.findall(r"dw (\w+)", read(crystal, "data/pokemon/evos_attacks_pointers.asm"))[:251]
blocks = {}
for m in re.finditer(r"^(\w+)EvosAttacks:\n(.*?)(?=^\w+:|\Z)", read(crystal, "data/pokemon/evos_attacks.asm"), re.M | re.S):
    blocks[m[1] + "EvosAttacks"] = re.findall(r"db (.+?)\s*$", m[2], re.M)
evos, learn = {}, {}
for s, p in enumerate(pointers, 1):
    rows = [[f.strip() for f in r.split(",")] for r in blocks[p]]
    end = rows.index(["0"])
    evos[s], learn[s] = [], []
    for r in rows[:end]:
        target = species[r[2] if r[0] != "EVOLVE_STAT" else r[3]]
        kind = {"EVOLVE_LEVEL": "kEvolve_Level", "EVOLVE_STAT": "kEvolve_Level", "EVOLVE_ITEM": "kEvolve_Stone",
                "EVOLVE_TRADE": "kEvolve_Trade", "EVOLVE_HAPPINESS": "kEvolve_Happy"}[r[0]]
        param = int(r[1]) if kind == "kEvolve_Level" else ITEMS[r[1]] if kind == "kEvolve_Trade" else 0
        evos[s].append((kind, param, target))
    rest = rows[end + 1:]
    assert rest[-1] == ["0"]
    learn[s] = [(int(a), moves[b]) for a, b in rest[:-1]]
    if [a for a, _ in learn[s]] != sorted(a for a, _ in learn[s]):
        print("out of order:", names[s - 1], learn[s], file=sys.stderr)

# ---- base stats
order = [m.split("/")[-1] for m in re.findall(r'INCLUDE "(data/pokemon/base_stats/\w+)\.asm"', read(crystal, "data/pokemon/base_stats.asm"))]
assert len(order) == 251
base, growth, machine, breeds = {}, {}, {}, {}
for s, f in enumerate(order, 1):
    text = read(crystal, f"data/pokemon/base_stats/{f}.asm")
    base[s] = [int(v) for v in re.search(r"db\s+(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)", text).groups()]
    growth[s] = GROWTH.index(re.search(r"db (GROWTH_\w+)", text)[1])
    learnable = [v.strip() for v in re.search(r"tmhm(.*)", text)[1].split(",") if v.strip()]
    assert all(v in machines for v in learnable)
    machine[s] = sum(1 << machines.index(v) for v in learnable)
    breeds[s] = "EGG_NONE" not in text and "EGG_DITTO" not in text

parent = {t: s for s in evos for _, _, t in evos[s]}


def root(s):
    while s in parent:
        s = parent[s]
    return s


def last_four(s, level, start=()):
    got = list(start)
    for at, move in learn[s]:
        if at <= level and move not in got:
            got = (got + [move])[-4:]
    return got


# ---- where the families that can't be bred come from
def crystal_level(path, name):
    return int(re.search(name + r",\s*(\d+)", read(crystal, path))[1])


roam = int(re.search(r"wRoamMon1Species.*?ld a, (\d+)\s*\n\s*ld \[wRoamMon1Level\]", read(crystal, "engine/overworld/wildmons.asm"), re.S)[1])
ditto = min(int(v) for f in (crystal / "data/wild").glob("*.asm") for v in re.findall(r"db (?:\d+,\s*)?(\d+), DITTO", read(crystal, f.relative_to(crystal))))
unown = min(int(v) for v in re.findall(r"db (\d+), UNOWN", read(crystal, "data/wild/johto_grass.asm")))
starts = {"DITTO": (ditto, "Crystal, wild"), "UNOWN": (unown, "Crystal, Ruins of Alph"),
          "RAIKOU": (roam, "Crystal, roaming"), "ENTEI": (roam, "Crystal, roaming"),
          "SUICUNE": (crystal_level("maps/TinTower1F.asm", "SUICUNE"), "Crystal, Tin Tower"),
          "LUGIA": (crystal_level("maps/WhirlIslandLugiaChamber.asm", "LUGIA"), "Crystal, Whirl Islands"),
          "HO_OH": (crystal_level("maps/TinTowerRoof.asm", "HO_OH"), "Crystal, Tin Tower"),
          "CELEBI": (crystal_level("maps/IlexForest.asm", "CELEBI"), "Crystal, GS Ball event")}
record = {species[n]: (lv, last_four(species[n], lv), why) for n, (lv, why) in starts.items()}


def gen1(name, level, why):
    title = name.capitalize()
    first = re.search(r"db (.+?)\s*\n\s*db GROWTH", read(red, f"data/pokemon/base_stats/{name.lower()}.asm"))[1]
    got = [moves[m.strip()] for m in first.split(",") if m.strip() != "NO_MOVE"]
    body = re.search(rf"^{title}EvosMoves:(.*?)(?=^\w+:)", read(red, "data/pokemon/evos_moves.asm"), re.M | re.S)[1]
    for at, move in re.findall(r"db (\d+), (\w+)", body):
        if int(at) <= level and moves[move] not in got:
            got = (got + [moves[move]])[-4:]
    record[species[name]] = (level, got, why)


for name, where in (("ARTICUNO", "SeafoamIslandsB4F"), ("ZAPDOS", "PowerPlant"), ("MOLTRES", "VictoryRoad2F"), ("MEWTWO", "CeruleanCaveB1F")):
    level = int(re.search(name + r",\s*(\d+)\s*$", read(red, f"data/maps/objects/{where}.asm"), re.M)[1])
    gen1(name, level, "Red and Blue, where it is caught")
gen1("MEW", 5, "Nintendo's Red and Blue distributions (bulbapedia.bulbagarden.net/wiki/Nintendo_Power_Mew)")

for s in range(1, 252):
    family = [t for t in range(1, 252) if root(t) == root(s)]
    hatched = any(breeds[t] for t in family)
    assert hatched != (root(s) in record), names[s - 1]

# ---- the file
blob, at = [], []
for s in range(1, 252):
    at.append(len(blob))
    for kind, param, target in evos[s]:
        blob += [kind, param, target]
    blob.append(0)
    for level, move in learn[s]:
        blob += [level, move]
    blob.append(0)


def rev(p):
    return subprocess.run(["git", "-C", str(p), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()


def wrap(values, width=24):
    return "\n".join("    " + " ".join(f"{v}," for v in values[i:i + width]) for i in range(0, len(values), width))


def ascii_name(n):
    return n.replace("♀", "f").replace("♂", "m").replace("#", "POKE")


print(f"""// trade_data.c: names, stats, evolutions and moves of the 251 species, for the
// trade partner's creator. Leave this file out of the build and the creator is
// gone; the other two ways to receive a Pokemon still work.
// GENERATED by mcu/tools/trade_data.py. Do not edit.
// These are facts about the games, read from pret/pokecrystal ({rev(crystal)}) and, for
// five Gen 1 start records, pret/pokered ({rev(red)}), and written in a format of this
// project. Pokemon and the names here are trademarks of Nintendo, Creatures,
// Game Freak and The Pokemon Company, which have nothing to do with this project.
#include "trade_data.h"

// Base HP, attack, defence, speed, special attack, special defence; growth;
// machines and tutors it can use, as bits in the order of TradeData_Machines.
const TradeSpecies_t TradeData_Species[kTrade_Species] = {{""")
for s in range(1, 252):
    print(f"    {{{{{', '.join(map(str, base[s]))}}}, {growth[s]}, {at[s - 1]}, 0x{machine[s]:015X}}},  // {s} {ascii_name(names[s - 1])}")
print("};\n\n// Per species: evolutions (kind, level or item, species), 0, moves (level, move), 0.")
print(f"const uint8_t TradeData_Life[] = {{\n{wrap(blob)}\n}};")
print("\n// Families that can't be bred: where they begin instead.")
print("const TradeStart_t TradeData_Starts[] = {")
for s in sorted(record):
    level, got, why = record[s]
    got = (got + [0] * 4)[:4]
    print(f"    {{{s}, {level}, {{{', '.join(map(str, got))}}}}},  // {names[s - 1]}: {why}")
print("};\nconst unsigned TradeData_StartCount = sizeof(TradeData_Starts) / sizeof(TradeData_Starts[0]);")
print(f"\n// TM01 to TM50, HM01 to HM07 and the three tutor moves.\nconst uint8_t TradeData_Machines[kTradeData_MachineCount] = {{\n{wrap([moves[m] for m in machines])}\n}};")
print(f"const uint8_t TradeData_MovePp[kTrade_Moves] = {{\n{wrap(pps)}\n}};")
print("\n// In capitals, one after the other. f and m stand for the two gender signs.")
print("const char TradeData_Names[] =\n" + "\n".join("    " + " ".join(f'"{ascii_name(n)}\\0"' for n in names[i:i + 8]) for i in range(0, 251, 8)) + ";")
print("const char TradeData_MoveNames[] =\n" + "\n".join("    " + " ".join(f'"{n}\\0"' for n in move_names[i:i + 7]) for i in range(0, 251, 7)) + ";")
