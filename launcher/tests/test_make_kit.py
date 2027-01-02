"""The Windows kit keeps only the compiler files that compiling and linking use."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import make_kit

MINGW = "x86_64-w64-mingw32"


class CompilerFilter(unittest.TestCase):
    def test_keeps_only_what_the_build_uses(self):
        keep = ["bin/clang.exe", "bin/clang-23.exe", f"bin/{MINGW}-clang.exe", "bin/ld.lld.exe", "bin/llvm-ar.exe",
                "bin/used.dll", "bin/mingw32-common.cfg", "include/windows.h", f"{MINGW}/lib/libm.a",
                "lib/clang/23/include/stddef.h", "lib/clang/23/lib/windows/libclang_rt.builtins-x86_64.a"]
        drop = ["bin/clangd.exe", "bin/clang-tidy.exe", "bin/lldb.exe", "bin/liblldb.dll", "bin/libpython3.dll",
                "include/oaidl.idl", f"{MINGW}/bin/libc++.dll", "lib/clang/23/lib/linux/a.a",
                "lib/clang/23/lib/windows/libclang_rt.builtins-aarch64.a", "python/a.py", "aarch64-w64-mingw32/lib/a.a"]
        with tempfile.TemporaryDirectory() as td:
            src, dst = Path(td, "src"), Path(td, "dst")
            for f in keep + drop:
                (src / f).parent.mkdir(parents=True, exist_ok=True)
                (src / f).write_bytes(b"")
            with mock.patch.object(make_kit, "dll_closure", return_value={"used.dll"}):
                make_kit.copy_tree(src, dst, ignore=make_kit.win_compiler_ignore(src, MINGW, "objdump"))
            got = {p.relative_to(dst).as_posix() for p in dst.rglob("*") if p.is_file()}
        self.assertEqual(got, set(keep))

class LgplCheck(unittest.TestCase):
    def test_windows_dll(self):
        for data, ok in ((b"--disable-gpl\0LGPL version 2.1 or later", True),
                         (b"--enable-gpl\0GPL version 2 or later", False),
                         (b"--enable-nonfree\0LGPL version 2.1 or later", False),
                         (b"GPL version 3 or later", False)):
            with tempfile.TemporaryDirectory() as td:
                Path(td, "bin").mkdir()
                Path(td, "bin", "avcodec-62.dll").write_bytes(data)
                if ok:
                    make_kit.check_lgpl(Path(td))
                else:
                    with self.assertRaises(SystemExit):
                        make_kit.check_lgpl(Path(td))


if __name__ == "__main__":
    unittest.main()
