#!/usr/bin/env python3
"""Compare ten native AIVERSE sprite recipes and remember one in the review folder."""
import argparse
import base64
import colorsys
import hashlib
import json
from pathlib import Path
import random
import re
import secrets
import subprocess
import sys


STYLES = ("auto", "modern", "flat", "illustrated", "fantasy", "sci-fi", "candy", "pixel", "relic", "neon")
PAINTED = {"illustrated": range(20), "fantasy": range(10), "sci-fi": range(10, 20)}


def accents(rng, base):
    # A full hue wheel with alternating brightness. A requested anchor is always first.
    start = colorsys.rgb_to_hsv(*bytes.fromhex(base[1:]))[0] if base else rng.random()
    for i in range(10):
        if i == 0 and base:
            yield base
            continue
        rgb = colorsys.hsv_to_rgb((start + i * .3) % 1, rng.uniform(.56, .84), .94 - .13 * (i % 2))
        yield "#" + bytes(round(v * 255) for v in rgb).hex()


def recipes(style, seed, accent):
    rng = random.Random(seed)
    if style in PAINTED:
        # The 100 painted buttons come in groups of five sharing a frame.
        for group in rng.sample(PAINTED[style], 10):
            yield "illustrated", accent, [rng.getrandbits(32), group * 5 + rng.randint(1, 5)]
    elif style == "auto":
        for style_seed in (rng.getrandbits(32) for _ in range(10)):
            yield style, accent, [style_seed]
    else:
        for color in accents(rng, accent):
            yield style, color, []


def describe(folder, number):
    data = json.loads((folder / "sprites.json").read_text(encoding="utf-8"))
    png = (folder / "sprites.png").read_bytes()
    if (png[:8] != b"\x89PNG\r\n\x1a\n" or len(data["sprites"]) != 59
            or not data["expanded"] or data["scale"] != 1
            or not (folder / "sprites.rcss").is_file()
            or not re.fullmatch(r"#[a-fA-F0-9]{6}", data["accent"])):
        raise ValueError("Invalid expanded pack")
    recipe = {k: data[k] for k in ("style", "scale", "accent", "seed", "variant", "expanded") if k in data}
    return {"number": number, "recipe": recipe, "sha256": hashlib.sha256(png).hexdigest()}, png


def save(path, data):
    with path.open("x", encoding="utf-8") as file:
        json.dump(data, file, indent=2)
        file.write("\n")


def generate(args):
    seed = args.seed if args.seed is not None else secrets.randbits(32)
    if not 0 <= seed < 2**32 or (args.accent is not None and not re.fullmatch(r"#[a-fA-F0-9]{6}", args.accent)):
        raise ValueError("Expected uint32 seed and #RRGGBB accent")
    args.out.mkdir(parents=True, exist_ok=False)
    cards, choices = [], []
    for n, (style, accent, params) in enumerate(recipes(args.style, seed, args.accent), 1):
        folder = args.out / f"{n:02}"
        subprocess.run([args.cli, style, str(folder), "1", accent or "-", *map(str, params), "--expanded"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=90)
        item, png = describe(folder, n)
        recipe = item["recipe"]
        if (style != recipe["style"] or (accent and recipe["accent"].lower() != accent.lower())
                or params != [recipe[key] for key in ("seed", "variant") if key in recipe]):
            raise ValueError("Baker returned another recipe")
        choices.append(item)
        save(folder / "recipe.json", recipe)
        color = recipe["accent"]
        image = base64.b64encode(png).decode("ascii")
        cards.append(f'<figure><figcaption><b>№ {n:02}</b><span style="--accent:{color}">{color}</span>'
                     f'</figcaption><img alt="{n:02}" src="data:image/png;base64,{image}"></figure>')
    if len({item["sha256"] for item in choices}) != 10:
        raise ValueError("Duplicate previews")
    save(args.out / "choices.json", {"style": args.style, "seed": seed, "accent": args.accent, "choices": choices})
    page = """<!doctype html><html lang="ru"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>AIVERSE · UI</title>
<style>
*{box-sizing:border-box}body{margin:24px auto;width:94%;max-width:1392px;background:#10141e;color:#edf2fc;font:16px system-ui}
h1{font-size:clamp(22px,4vw,36px);margin-bottom:8px}p{color:#bbc9de;margin-top:0}
main{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(520px,100%),1fr));gap:16px}
figure{margin:0;padding:16px;background:#192130;border:1px solid #354057;border-radius:16px}
figcaption{display:flex;justify-content:space-between;margin-bottom:12px}
span{font:15px monospace}span:before{content:'';display:inline-block;width:12px;height:12px;border-radius:50%;margin-right:8px;background:var(--accent)}
img{display:block;width:100%;height:auto}
</style>"""
    page += f"<h1>AIVERSE / {args.style} · 10 вариантов</h1><p>Напишите в чате номер от 1 до 10.</p>"
    (args.out / "index.html").write_text(page + "<main>" + "".join(cards) + "</main></html>", encoding="utf-8")
    print(f"10 unique previews · index.html · choices.json · seed {seed}")


def choose(args):
    choices = json.loads((args.out / "choices.json").read_text(encoding="utf-8"))["choices"]
    item, _ = describe(args.out / f"{args.number:02}", args.number)
    if len(choices) != 10 or item != choices[args.number - 1]:
        raise ValueError("Preview changed")
    save(args.out / "selection.json", item)
    print(f"Selected {args.number:02} · selection.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    create = commands.add_parser("generate")
    create.add_argument("--cli", default="aiverse_ui_sprites")
    create.add_argument("--out", type=Path, required=True)
    create.add_argument("--style", choices=STYLES, required=True)
    create.add_argument("--seed", type=int)
    create.add_argument("--accent")
    select = commands.add_parser("choose")
    select.add_argument("--out", type=Path, required=True)
    select.add_argument("--number", type=int, choices=range(1, 11), required=True)
    args = parser.parse_args()
    try:
        (generate if args.action == "generate" else choose)(args)
    except FileExistsError:
        sys.exit("Review directory or selection already exists. Existing files were preserved.")
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError) as error:
        # Never expose the local command line, file paths or system diagnostics.
        sys.exit(f"Review failed ({type(error).__name__}). Check the CLI, arguments and review files.")


if __name__ == "__main__":
    main()
