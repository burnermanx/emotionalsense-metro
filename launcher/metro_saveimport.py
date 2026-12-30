"""Bring a PSP or PPSSPP save into an edition. A PSP writes it encrypted; the recompiled game reads the plain buffer.

The decryption is `pspdecrypt --savedata` (packaging/pspdecrypt-savedata.patch), with the key read from the executable
prepared from the player's own disc. The current save is copied to <data>/save-backups first and replaced in one step.
"""

from __future__ import annotations

import os
import shutil
import struct
import subprocess
import tempfile
import time
from pathlib import Path
from typing import Optional

import metro_config
import metro_edition
import metro_env
import metro_pipeline
from metro_i18n import t

SAVE_SIZE = {"ce_kr": 12080, "bs_kr": 12900, "bs_jp": 12900}     # the game's buffer; a PSP's file is 16 bytes longer (the IV)
NAMES = ("SD.BIN.psp", "SD.BIN")        # the first: a PSP save the game itself set aside, so it is the one wanted
_TOOL_ERRORS = {2: "import.bad_sfo", 3: "import.no_key", 4: "import.bad_mac", 5: "import.bad_size"}


class SaveImportError(Exception):
    """The message is ready to show; nothing was changed."""


def ppsspp_dirs() -> list:
    """Where PPSSPP keeps its saves, the ones that exist."""
    home = Path.home()
    places = (home / ".config" / "ppsspp", home / ".var" / "app" / "org.ppsspp.PPSSPP" / "config" / "ppsspp",
              home / "Documents" / "PPSSPP")
    return [p / "PSP" / "SAVEDATA" for p in places if (p / "PSP" / "SAVEDATA").is_dir()]


def _find(source: Path) -> tuple:
    """(save file, its PARAM.SFO or None) from a save folder or the file in it."""
    if source.is_dir():
        sd = next((source / n for n in NAMES if (source / n).is_file()), None)
        if sd is None:
            raise SaveImportError(t("import.no_save", path=source))
    elif source.name in NAMES and source.is_file():
        sd = source
    else:
        raise SaveImportError(t("import.no_save", path=source))
    sfo = sd.with_name("PARAM.SFO")
    return sd, sfo if sfo.is_file() else None


def _check_game(sfo: Path, edition: str) -> None:
    try:
        with open(sfo, "rb") as f:
            info = metro_pipeline.parse_sfo(f.read(1 << 16))
        folder = str(info["SAVEDATA_DIRECTORY"])
    except (OSError, ValueError, KeyError, IndexError, struct.error) as e:
        raise SaveImportError(t("import.bad_sfo")) from e
    want = metro_edition.EDITIONS[edition].disc_id
    if not folder.startswith(want):
        other = next((metro_edition.short_name(k) for k, e in metro_edition.EDITIONS.items() if folder.startswith(e.disc_id)),
                     str(info.get("TITLE") or folder))
        raise SaveImportError(t("import.other_game", other=other, name=metro_edition.short_name(edition)))


def _decrypt(sd: Path, sfo: Path, data_dir: Path, edition: str, pspdecrypt: Optional[Path], kit_dir: Optional[Path]) -> bytes:
    module = metro_edition.edition_dir(data_dir, edition) / "module"
    elfs = [module / n for n in ("eboot.raw.elf", "eboot.elf") if (module / n).is_file()]
    if not elfs:
        raise SaveImportError(t("main.game_missing"))
    try:
        opts = metro_pipeline.PipelineOptions(iso=Path("."), data_dir=data_dir, edition=edition, pspdecrypt=pspdecrypt, kit_dir=kit_dir)
        tool = metro_pipeline.Pipeline(opts)._find_pspdecrypt().resolve()
        with tempfile.TemporaryDirectory() as td:
            # relative names: on Windows the tool's argv cannot carry every user name
            shutil.copyfile(sd, Path(td) / "in.bin")
            shutil.copyfile(sfo, Path(td) / "in.sfo")
            args = [str(tool), "--savedata", "in.bin", "--sfo", "in.sfo", "-o", "out.bin"]
            for e in elfs:
                shutil.copyfile(e, Path(td) / e.name)
                args += ["--elf", e.name]
            p = subprocess.run(args, cwd=td, env=metro_env.child_env(), capture_output=True, timeout=60)
            if p.returncode:
                raise SaveImportError(t(_TOOL_ERRORS.get(p.returncode, "import.failed"), error=f"pspdecrypt {p.returncode}"))
            return (Path(td) / "out.bin").read_bytes()
    except (OSError, subprocess.TimeoutExpired, metro_pipeline.PipelineError) as e:
        raise SaveImportError(t("import.failed", error=e)) from e


def _backup(data_dir: Path, target: Path) -> Path:
    folder = Path(data_dir) / "save-backups"
    folder.mkdir(parents=True, exist_ok=True)
    stem = f"SD-{target.parent.name}-{time.strftime('%Y%m%d-%H%M%S')}"
    dst, n = folder / f"{stem}.BIN", 1
    while dst.exists():
        n += 1
        dst = folder / f"{stem}-{n}.BIN"
    shutil.copy2(target, dst)
    return dst


def import_save(data_dir: Path, edition: str, source: Path, pspdecrypt: Optional[Path] = None,
                kit_dir: Optional[Path] = None) -> Optional[Path]:
    """Put the save at `source` (folder or file) in place of the edition's. Returns the backup of the old one, if any."""
    sd, sfo = _find(Path(source))
    if sfo:
        _check_game(sfo, edition)
    size, got = SAVE_SIZE[edition], sd.stat().st_size
    if got == size and sd.name == "SD.BIN":     # already plain (a save of this program)
        try:
            data = sd.read_bytes()
        except OSError as e:
            raise SaveImportError(t("import.failed", error=e)) from e
    elif got == size + 16:
        if not sfo:
            raise SaveImportError(t("import.need_folder"))
        data = _decrypt(sd, sfo, Path(data_dir), edition, pspdecrypt, kit_dir)
    else:
        raise SaveImportError(t("import.bad_size"))
    if len(data) != size:
        raise SaveImportError(t("import.bad_size"))
    target = metro_config.edition_save(data_dir, edition)
    tmp = target.with_name(target.name + ".import")
    try:
        target.parent.mkdir(parents=True, exist_ok=True)
        backup = _backup(data_dir, target) if target.is_file() else None
        with open(tmp, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, target)
    except OSError as e:
        tmp.unlink(missing_ok=True)
        raise SaveImportError(t("import.failed", error=e)) from e
    return backup
