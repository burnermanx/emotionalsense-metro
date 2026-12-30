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
# the host dialogs' texts (game/dialog_text.h)
table = [re.findall(r'"((?:[^"\\]|\\.)*)"', m) for m in re.findall(r'^    X\((.*)\)', (root / "game/dialog_text.h").read_text(), re.M)]
for t in table:
    if len(t) != 5 or len({x.count("%s") for x in t}) != 1:
        bad.append(f"dialog {t[0]}: not 5 texts with the same fields")
    missing = sorted({c for x in t for c in x if ord(c) not in cmap})
    if missing:
        bad.append(f"dialog {t[0]}: no glyph for {''.join(missing)}")
keys = [t[0] for t in table]
src = (root / "game/dialog.c").read_text()
names = {"Respect", "Portable 3", "PlayStation", "Xbox", "Steam Deck", "Nintendo", "avideo4", "DAT2", "Lanczos 4x",
         "L", "R", "START", "SELECT", "", "IN", "OUT", "English",
         "\\xed\\x95\\x9c\\xea\\xb5\\xad\\xec\\x96\\xb4", "\\xe6\\x97\\xa5\\xe6\\x9c\\xac\\xe8\\xaa\\x9e"} | {f"{n} Hz" for n in (75, 90, 120, 144, 240)}
shown = []
for head in ("k_cats", "k_kb_act", "k_kb_play"):
    shown += re.findall(r'"([^"]*)"', re.search(head + r"\[\] = \{(.*?)\};", src, re.S)[1])
for label, strs in re.findall(r'\{ "\w+", "([^"]*)", \d, LIVE_\w+, \d,\s*\{[^}]*\},\s*\{([^}]*)\}', src):
    shown += [label] + [x for x in re.findall(r'"([^"]*)"', strs) if not x.startswith("\\x")]
bad += [f"dialog: no row for {x!r}" for x in sorted(set(shown) - names - set(keys))]
bad += [f"dialog: row {k!r} is not in dialog.c" for k in keys if f'"{k}"' not in src]
bad += [f"dialog: two rows for {k!r}" for k in sorted(set(keys)) if keys.count(k) > 1]
print("\n".join(bad) or f"OK: {len(rows)} calibration and {len(table)} dialog texts in 5 languages")
sys.exit(bool(bad))
