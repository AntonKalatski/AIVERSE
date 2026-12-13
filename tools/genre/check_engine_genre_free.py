#!/usr/bin/env python3
"""No genre in the engine (CTest genre_free_engine; owner rule: genres exist only as Studio project templates).

Scans engine code and engine libraries (engine/, libraries/include/, libraries/adapters/) for three kinds of debt:

  ident   identifiers (comments and string literals stripped) that carry a genre or a concrete game:
          Rts* / Fps* / rts:: / fps:: / isFps / isRts, any identifier with a Genre / Royale / Moba / TopDown /
          Platformer / Shooter / TowerDefense / Kingston / BwAI / Bw<Upper> segment (genreBots, allGenres, ...)
  game    names of concrete commercial or project games anywhere in the file, comments and strings included
          (Warcraft, StarCraft, Red Alert, Mushroom Wars, Kingston, Bunker Wars, ...)
  word    the word "genre" anywhere in the file, comments and strings included ("genre-independent" too:
          an engine that has no genres does not need to say so); also the genre acronyms RTS / FPS / MOBA / RPG / MMORPG as words
          (lines about frame rate and timing are skipped: FPS also means frames per second)

Known debt is recorded per file and kind in tools/genre/engine_genre_debt.json. A file or kind not listed, or a
count above its limit, fails. A limit above the real count also fails, so the debt only shrinks: after a cleanup run
`check_engine_genre_free.py --lower` to write the smaller limits (it never raises one).

File-format readers (FORMAT_READERS) may name the game a file format comes from (".mdx" of Warcraft III): a format is
an asset type, not a genre. Their `game` count is not checked; their identifiers and the word "genre" are.

Usage: check_engine_genre_free.py [REPO_ROOT] [--lower]"""
import json
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
LOWER = "--lower" in sys.argv[1:]
ROOT = args[0] if args else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEBT_PATH = os.path.join(ROOT, "tools", "genre", "engine_genre_debt.json")
SCAN = ("engine", os.path.join("libraries", "include"), os.path.join("libraries", "adapters"))
EXTENSIONS = (".h", ".hpp", ".cpp", ".mm", ".inc", ".c", ".lua", ".json", ".txt", ".cmake")
CODE = (".h", ".hpp", ".cpp", ".mm", ".inc", ".c")

LEGACY = re.compile(r"\b(Rts[A-Z]\w*|Fps[A-Z]\w*|isFps|isRts|fps::\w+|rts::\w+)\b")
IDENT = re.compile(r"\b[A-Za-z_]\w*\b")
SEGMENT = re.compile(r"(?:^|(?<=[a-z0-9_]))(Genres?|Royale|BattleRoyale|Moba|TopDown|Platformer|Shooter|TowerDefense|"
                     r"Kingston|BwAI|Bw(?=[A-Z]))|^(genres?|royale|moba|topDown|platformer|shooter|towerDefense|kingston|bwAI)(?=[A-Z_]|$)")
GAMES = re.compile(r"Warcraft|WarCraft|\bWC3\b|Red Alert|StarCraft|Starcraft|\bSC2\b|Brood War|Total Annihilation|"
                   r"Dungeon Keeper|Mushroom Wars|Age of Empires|\bAoE\b|They Are Billions|Command (?:&|and) Conquer|"
                   r"\bC&C\b|Company of Heroes|Stronghold|Dune II|Tiberian|Knights and Merchants|Northgard|Kingston|"
                   r"Bunker ?Wars|\bGTA ?2?\b|Grand Theft|Northgard|Stellaris|SimCity|Path of Exile|Dawn of War|Total War|Empire at War|State\.io|Hearthstone|Diablo|\bDota\b|League of Legends|"
                   r"Counter-Strike|PUBG|Fortnite|Mario|Zelda|Close Combat|Rise of Nations|Hearts of Iron|Cities: Skylines|Tropico|"
                   r"Factorio|Mindustry|OpenTTD|Minecraft|XCOM|Homeworld|Clash Royale|Advance Wars|Might and Magic|Tarkov|Drone Fall|"
                   r"Quake 3|Quake III|Unreal Tournament|Half-Life|agent-bw|\bBW\b(?!\*| \+|\))")
WORD = re.compile(r"(?<![A-Za-z])(?<!no-)[Gg]enres?(?![a-z])")   # "no-genre-split" names the rule and its docs
# Genre acronyms as words. FPS also means frames per second: lines about frames / timing are not counted.
ACRONYM = re.compile(r"\b(?:RTS|FPS|MOBA|RPG|MMORPG)\b")
FRAME_RATE = re.compile(r"frame|timing|wall time|CPU/FPS|target FPS|FPS or memory|FPS performance|FPS estimate|"
                        r"FPS guarantee|limit FPS|instance FPS|Flipbook FPS|Animation FPS|FPS timing|\d ?FPS", re.I)
FORMAT_READERS = {
    "engine/render/Model.h", "engine/render/Model.cpp", "engine/render/ModelMdx.cpp", "engine/render/ModelMdxData.h",
    "engine/render/ModelMdl.cpp", "engine/render/Model3do.cpp", "engine/render/ModelW3d.cpp", "engine/render/ModelVox.cpp",
    "engine/render/ImageBlp.cpp", "engine/render/ImageDds.cpp", "engine/render/ModelBsp.cpp", "engine/render/BspShaderImages.h",
    "engine/render/BspVisibility.h", "engine/render/TextureBcGpu.h",
}


def strip(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', text)


def scan():
    found = {}
    for top in SCAN:
        for base, dirs, files in os.walk(os.path.join(ROOT, top)):
            dirs.sort()
            for name in sorted(files):
                if not name.endswith(EXTENSIONS):
                    continue
                path = os.path.join(base, name)
                rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                with open(path, encoding="utf-8", errors="replace") as f:
                    text = f.read()
                counts = {}
                if name.endswith(CODE):
                    code = strip(text)
                    ident = len(LEGACY.findall(code))
                    ident += sum(1 for tok in IDENT.findall(code) if not LEGACY.fullmatch(tok) and SEGMENT.search(tok))
                    if ident:
                        counts["ident"] = ident
                if rel not in FORMAT_READERS:
                    game = len(GAMES.findall(text))
                    if game:
                        counts["game"] = game
                word = len(WORD.findall(text))
                if rel not in FORMAT_READERS:
                    word += sum(len(ACRONYM.findall(line)) for line in text.split("\n") if not FRAME_RATE.search(line))
                if word:
                    counts["word"] = word
                if counts:
                    found[rel] = counts
    return found


def main():
    found = scan()
    with open(DEBT_PATH, encoding="utf-8") as f:
        debt = json.load(f)
    errors, lowered = [], {}
    for rel in sorted(set(found) | set(debt)):
        have, limit = found.get(rel, {}), debt.get(rel, {})
        kept = {}
        for kind in sorted(set(have) | set(limit)):
            n, cap = have.get(kind, 0), limit.get(kind)
            if cap is None:
                errors.append(f"{rel}: {n} new {kind} hit(s); the engine must not know genres or games")
            elif n > cap:
                errors.append(f"{rel}: {n} {kind} hit(s), debt limit {cap}")
            elif n < cap and not LOWER:
                errors.append(f"{rel}: {kind} debt shrank to {n} (limit {cap}): run check_engine_genre_free.py --lower")
            if cap is not None and n:
                kept[kind] = min(n, cap)
        if kept:
            lowered[rel] = kept
    if LOWER:
        with open(DEBT_PATH, "w", encoding="utf-8") as f:
            json.dump(lowered, f, indent=1, sort_keys=True)
            f.write("\n")
    for e in errors:
        print("FAIL:", e)
    totals = {}
    for counts in found.values():
        for kind, n in counts.items():
            totals[kind] = totals.get(kind, 0) + n
    print(f"genre-free engine: {len(found)} files with debt, " +
          ", ".join(f"{k} {totals.get(k, 0)}" for k in ("ident", "game", "word")))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
