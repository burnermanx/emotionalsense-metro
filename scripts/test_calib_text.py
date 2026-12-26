#!/usr/bin/env python3
"""The calibration's texts (game/calib_text.h): same printf fields in every language, every character in one of the game's fonts."""
import pathlib, re, sys

from fontTools.ttLib import TTFont

root = pathlib.Path(__file__).resolve().parents[1]
rows = re.findall(r'^\s+X\((\w+), (.*)\) *\\?$', (root / "game/calib_text.h").read_text(), re.M)
cmap = set()
for f in (root / "third_party/noto").glob("*.[ot]tf"):
    cmap |= set(TTFont(f).getBestCmap())
bad = []
for name, body in rows:
    texts = re.findall(r'"([^"]*)"', body)
    fields = [re.findall(r"%%|%\+?[ds]", t) for t in texts]
    if len(texts) != 5 or any(sorted(x) != sorted(fields[0]) or [y for y in x if y != "%%"] != [y for y in fields[0] if y != "%%"] for x in fields):
        bad.append(f"{name}: fields differ {fields}")
    missing = sorted({c for t in texts for c in t if ord(c) not in cmap})
    if missing:
        bad.append(f"{name}: no glyph for {''.join(missing)}")
if not rows or not cmap:
    bad.append("nothing read")
print("\n".join(bad) or f"OK: {len(rows)} calibration texts in 5 languages")
sys.exit(bool(bad))
