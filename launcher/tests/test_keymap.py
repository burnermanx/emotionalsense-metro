import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import metro_config  # noqa: E402
import metro_keymap as km  # noqa: E402


class Keymap(unittest.TestCase):
    def test_swap_reserved_and_round_trip(self):
        m = km.parse("")
        self.assertEqual(km.set_key(m, "cross", "x"), km.OK)
        self.assertEqual(km.serialize(m), "cross=x,circle=z")
        self.assertEqual(km.set_key(m, "cross", "F11"), km.RESERVED_KEY)
        self.assertEqual(km.set_key(m, "cross", "none"), km.UNKNOWN)
        for key in ("=", "\\", '"', "\u00e7"):
            self.assertEqual(km.normalize("l=" + key), "l=" + key)
        self.assertEqual(km.normalize("junk,cross=z,l=Escape"), "")

    def test_capture_names(self):
        for keysym, char, name in (("Return", "\r", "Return"), ("Up", "", "Up"), ("A", "A", "a"), ("dead_acute", "", "'"), ("ccedilla", "\u00e7", "\u00e7")):
            self.assertEqual(km.from_tk(keysym, char), name)
        self.assertIsNone(km.from_tk("dead_circumflex", ""))

    def test_config_keeps_the_map(self):
        with tempfile.TemporaryDirectory() as d:
            cfg = metro_config.load_config(Path(d))
            cfg["keymap"] = "l=\u00e7,cross=x,circle=z"
            metro_config.save_config(Path(d), cfg)
            self.assertEqual(metro_config.load_config(Path(d))["keymap"], "cross=x,circle=z,l=\u00e7")

    def test_file_entries(self):
        # RecompLauncher's names, 0.1.0's "keymap" text under the new entries, PlayStation button names
        keys, pad = km.from_file({"keymap": "up=i,cross=k", "key_cross": "Shift", "key_r": "Numpad 1", "key_match": "strict",
                                  "pad_cross": "Circle", "pad_l": "L2", "pad_up": "Z"})
        self.assertEqual((keys, pad), ("up=i,cross=Left Shift,r=Keypad 1,stick_spin=k", "cross=B,circle=A,l=LT"))
        self.assertEqual(km.from_file(km.to_file(keys, pad)), (keys, pad))
        self.assertEqual(km.set_key(km.parse(""), "cross", "Mouse Left"), km.UNKNOWN)

    def test_stick_spin_is_on_shift(self):
        self.assertEqual(km.DEFAULTS["stick_spin"], "Left Shift")
        self.assertEqual(km.from_file({**km.to_file("", ""), "key_stick_spin": "F"})[0], "stick_spin=f")

    def test_a_change_made_in_recomplauncher(self):
        """It writes only the changed action over a file that has every one: the swap is resolved and written back."""
        with tempfile.TemporaryDirectory() as d:
            f = metro_config.save_config(Path(d), metro_config.CONFIG_DEFAULTS)
            f.write_text(json.dumps({**json.loads(f.read_text()), "pad_cross": "B", "key_cross": "X", "other": 1}))
            cfg = metro_config.load_config(Path(d))
            self.assertEqual((cfg["keymap"], cfg["padmap"]), ("cross=x,circle=z", "cross=B,circle=A"))
            got = json.loads(f.read_text())
            self.assertEqual([got[k] for k in ("key_circle", "pad_circle", "padmap", "key_match", "other")], ["Z", "A", "cross=B,circle=A", "strict", 1])
            # its "Reset to Default" writes every default back
            f.write_text(json.dumps({**got, **{k: v for k, v in km.to_file("", "").items() if k not in ("keymap", "padmap")}}))
            cfg = metro_config.load_config(Path(d))
            self.assertEqual((cfg["keymap"], cfg["padmap"]), ("", ""))

    def test_controller_screen_changes_the_config(self):
        import metro_gui
        with tempfile.TemporaryDirectory() as d:
            ui = metro_gui.Ui(Path(d), Path(d))
            ui.screen, ui.km_pad, ui.sel["keymap"] = "keymap", True, 4       # cross
            ui.km_got("B")
            self.assertEqual(metro_config.load_config(Path(d))["padmap"], "cross=B,circle=A")
            ui.sel["keymap"] = len(ui.km_rows()) - 1
            ui.key("ok", None)
            self.assertEqual((ui.cfg["padmap"], ui.cfg["keymap"]), ("", ""))


class NumberPad(unittest.TestCase):
    def test_from_tk(self):
        self.assertEqual(km.from_tk("4", "4", 100, windows=True), "Keypad 4")
        self.assertEqual(km.from_tk("4", "4", 52, windows=True), "4")
        self.assertEqual(km.from_tk("KP_Left", "", 83, windows=False), "Keypad 4")


if __name__ == "__main__":
    unittest.main()
