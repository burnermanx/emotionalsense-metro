"""Save import: synthetic data only. The decryption cases need the patched tool in METRO_PSPDECRYPT."""

from __future__ import annotations

import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import metro_config  # noqa: E402
import metro_gui  # noqa: E402
import metro_launcher  # noqa: E402
import metro_saveimport as si  # noqa: E402

TOOL = os.environ.get("METRO_PSPDECRYPT")
PLAIN = bytes(range(256)) * 47 + bytes(48)     # 12080, the Clazziquai size


def sfo(folder: str, params: int = 0x41, mac: bytes = bytes(16)) -> bytes:
    entry = b"SD.BIN".ljust(13, b"\0") + mac + bytes(3)
    items = [("SAVEDATA_DIRECTORY", 0x0204, folder.encode() + b"\0", 64),
             ("SAVEDATA_FILE_LIST", 0x0004, entry.ljust(3168, b"\0"), 3168),
             ("SAVEDATA_PARAMS", 0x0004, bytes([params]).ljust(128, b"\0"), 128)]
    keys, data, index = b"", b"", b""
    for name, fmt, value, room in items:
        index += struct.pack("<HHIII", len(keys), fmt, len(value), room, len(data))
        keys += name.encode() + b"\0"
        data += value.ljust(room, b"\0")
    keys = keys.ljust((len(keys) + 3) & ~3, b"\0")
    at = 20 + len(index)
    return b"\x00PSF" + struct.pack("<IIII", 0x101, at, at + len(keys), len(items)) + index + keys + data


class Base(unittest.TestCase):
    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.root = Path(td.name)
        self.data = self.root / "data"
        self.src = self.root / "src"
        self.src.mkdir()
        self.target = metro_config.edition_save(self.data, "ce_kr")
        self.target.parent.mkdir(parents=True)
        self.target.write_bytes(b"old")

    def put(self, save: bytes, folder: str = "ULKS46190", **kw):
        (self.src / "SD.BIN").write_bytes(save)
        (self.src / "PARAM.SFO").write_bytes(sfo(folder, **kw))

    def refused(self, *a, **kw):
        with self.assertRaises(si.SaveImportError) as c:
            si.import_save(self.data, "ce_kr", self.src, *a, **kw)
        self.assertEqual(self.target.read_bytes(), b"old")
        return str(c.exception)


class TestImport(Base):
    def test_plain_save_from_folder_or_file_keeps_a_backup(self):
        self.put(PLAIN)
        backup = si.import_save(self.data, "ce_kr", self.src)
        self.assertEqual((self.target.read_bytes(), backup.read_bytes()), (PLAIN, b"old"))
        (self.src / "PARAM.SFO").unlink()                       # plain and exact: no SFO needed
        second = si.import_save(self.data, "ce_kr", self.src / "SD.BIN")
        self.assertNotEqual(second, backup)

    def test_command_line(self):
        self.put(PLAIN)
        cli = ["--data", str(self.data), "--import-save", str(self.src)]
        self.assertEqual(metro_launcher.main(cli), 2)          # which game is never guessed
        self.assertEqual(metro_launcher.main(cli + ["--edition", "ce_kr"]), 0)
        self.assertEqual(self.target.read_bytes(), PLAIN)
        self.assertEqual(metro_launcher.main(cli + ["--edition", "bs_kr"]), 1)

    def test_refusals_keep_the_current_save(self):
        self.refused()                                          # nothing there
        self.put(PLAIN[:-1])
        self.refused()                                          # wrong size
        self.put(PLAIN + bytes(16), folder="ULKS46189")
        self.assertIn("Black Square", self.refused())           # the other game
        self.put(PLAIN + bytes(16))
        (self.src / "PARAM.SFO").write_bytes(sfo("ULKS46190")[:40])
        self.refused()                                          # truncated SFO
        (self.src / "PARAM.SFO").unlink()
        self.refused()                                          # encrypted without it

    def test_a_failure_in_the_swap_keeps_the_old_save(self):
        self.put(PLAIN)
        with mock.patch.object(si.os, "replace", side_effect=OSError("disk full")):
            self.refused()
        self.assertEqual([p.name for p in self.target.parent.iterdir()], ["SD.BIN"])


class TestScreen(Base):
    def test_from_play_to_an_imported_save(self):
        self.put(PLAIN)
        ui = metro_gui.Ui(self.data, system_theme="light")
        ui.cfg["edition"], ui.screen = "ce_kr", "play"
        with mock.patch.object(metro_gui.Ui, "game_ready", return_value=True), \
                mock.patch.object(si, "ppsspp_dirs", return_value=[self.src]):
            ui.sel["play"] = [r for r, _ in ui.play_items()].index("import_save")
            ui.running = object()
            ui.key("ok", None)
            self.assertEqual(ui.screen, "play")                    # refused with the game open
            ui.running = None
            ui.key("ok", None)
            self.assertEqual((ui.screen, [p.name for _, p in ui.browse_rows]), ("browse", ["SD.BIN"]))
            ui.frame()
            ui.key("ok", None)
            self.assertEqual(ui.screen, "import_confirm")
            ui.frame()
            ui.key("ok", None)                                     # "Cancel" comes first
            self.assertEqual((ui.screen, self.target.read_bytes()), ("play", b"old"))
            ui.key("ok", None)
            ui.key("ok", None)
            ui.key("up", None)
            ui.key("ok", None)
            ui.frame()
        self.assertEqual((ui.screen, self.target.read_bytes()), ("play", PLAIN))


@unittest.skipUnless(TOOL, "METRO_PSPDECRYPT is not set")
class TestDecrypt(Base):
    def setUp(self):
        super().setUp()
        module = self.data / "module"
        module.mkdir(parents=True)
        (module / "eboot.raw.elf").write_bytes(os.urandom(16) + b"<>\0\0%s\0\0SD.BIN\0")

    def encrypt(self, mode: int) -> tuple:
        (self.root / "plain").write_bytes(PLAIN)
        p = subprocess.run([TOOL, "--savedata-encrypt", "plain", "--mode", str(mode), "--elf", str(self.data / "module" / "eboot.raw.elf"),
                            "-o", "enc"], cwd=self.root, capture_output=True, text=True, check=True)
        return (self.root / "enc").read_bytes(), bytes.fromhex(p.stdout.split()[-1])

    def test_modes_1_3_5(self):
        for mode, params in ((1, 0x01), (3, 0x21), (5, 0x41)):
            with self.subTest(mode=mode):
                enc, mac = self.encrypt(mode)
                self.assertEqual(len(enc), len(PLAIN) + 16)
                self.target.write_bytes(b"old")
                self.put(enc, params=params, mac=mac)
                si.import_save(self.data, "ce_kr", self.src, Path(TOOL))
                self.assertEqual(self.target.read_bytes(), PLAIN)
                (self.src / "SD.BIN").rename(self.src / "SD.BIN.psp")
                si.import_save(self.data, "ce_kr", self.src / "SD.BIN.psp", Path(TOOL))
                (self.src / "SD.BIN.psp").unlink()

    def test_wrong_mac_and_truncated_sfo(self):
        enc, mac = self.encrypt(5)
        self.put(enc, mac=bytes([mac[0] ^ 1]) + mac[1:])
        self.refused(Path(TOOL))
        self.put(enc[:-1] + bytes([enc[-1] ^ 1]), mac=mac)
        self.refused(Path(TOOL))
        (self.src / "PARAM.SFO").write_bytes(sfo("ULKS46190", mac=mac)[:-200])
        self.refused(Path(TOOL))


if __name__ == "__main__":
    unittest.main()
