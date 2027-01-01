import hashlib
import json
import os
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
from generate_toolkit_manifest import build_manifest, encode_manifest  # noqa: E402


def binary_headers():
    # Minimal header fixtures, not runnable plugins.
    pe = bytearray(240)
    pe[:2] = b"MZ"
    struct.pack_into("<I", pe, 60, 64)
    pe[64:70] = b"PE\0\0\x64\x86"
    struct.pack_into("<H", pe, 70, 1)
    struct.pack_into("<H", pe, 84, 112)
    pe[88:90] = b"\x0b\x02"
    elf = bytearray(120)
    elf[:6] = b"\x7fELF\x02\x01"
    elf[16:20] = b"\x03\0\x3e\0"
    struct.pack_into("<Q", elf, 32, 64)
    struct.pack_into("<HH", elf, 54, 56, 1)
    mac = bytearray(128)
    struct.pack_into(">II", mac, 0, 0xcafebabe, 2)
    for pos, cpu, offset in ((8, 0x01000007, 48), (28, 0x0100000c, 88)):
        struct.pack_into(">IIIII", mac, pos, cpu, 0, offset, 40, 0)
        struct.pack_into("<6I", mac, offset, 0xfeedfacf, cpu, 0, 8, 1, 8)
    return bytes(pe), bytes(elf), bytes(mac)


class ManifestTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.archive = Path(temp.name) / "BetterPushback_V1.18.zip"
        pe, elf, mac = binary_headers()
        self.files = {
            "win_x64/BetterPushback.xpl": pe,
            "lin_x64/BetterPushback.xpl": elf,
            "mac_x64/BetterPushback.xpl": mac,
            "skunkcrafts_updater.cfg": b"\xef\xbb\xbfname|BetterPushBack\r\nversion|1.18\r\n",
            "objects/tugs/TEVY-Towbar.tug/info.cfg": b"tug",
            "data/empty.txt": b"",
        }

    def write_zip(self, *extra):
        with zipfile.ZipFile(self.archive, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("BetterPushback/", b"")
            for path, data in self.files.items():
                archive.writestr("BetterPushback/" + path, data)
            for path in extra:
                archive.writestr(path, b"extra")

    def build(self):
        return build_manifest(self.archive, "v1.18", "stable")

    def test_exact_manifest(self):
        self.write_zip()
        expected = {
            "schemaVersion": 1,
            "packageId": "olivierbutler.betterpushback",
            "packageVersion": "1.18",
            "releaseTag": "v1.18",
            "channel": "stable",
            "repository": "https://github.com/olivierbutler/BetterPusbackMod",
            "installScope": "xPlaneInstallation",
            "targetPath": "Resources/plugins/BetterPushback",
            "supportedProducts": ["zibo-737ng", "levelup-737ng"],
            "restartRequired": True,
            "protectedPaths": [],
            "archive": {
                "fileName": self.archive.name,
                "rootPath": "BetterPushback",
                "size": self.archive.stat().st_size,
                "sha256": hashlib.sha256(self.archive.read_bytes()).hexdigest(),
            },
            "files": [
                {"path": path, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
                for path, data in sorted(self.files.items())
            ],
        }
        self.assertEqual(self.build(), expected)

    def test_beta_cli_is_deterministic(self):
        self.archive = self.archive.with_name("BetterPushback_V1.18.3.zip")
        self.files["skunkcrafts_updater.cfg"] = b"version|1.18.3\n"
        self.write_zip()
        output = self.archive.with_name("BetterPushback-1.18.3-manifest.json")
        cmd = [sys.executable, "-B", str(TOOLS / "generate_toolkit_manifest.py"),
               "--archive", str(self.archive), "--release-tag", "v1.18.3",
               "--channel", "beta", "--output", str(output)]
        subprocess.run(cmd, check=True, capture_output=True)
        first = output.read_bytes()
        self.assertEqual(json.loads(first)["channel"], "beta")
        self.assertNotIn(b"\r", first)
        subprocess.run(cmd, check=True, capture_output=True)
        self.assertEqual(output.read_bytes(), first)
        before = self.archive.read_bytes()
        alias = self.archive.with_name("alias.json")
        os.link(self.archive, alias)
        for unsafe_output in (self.archive, alias):
            cmd[-1] = str(unsafe_output)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            self.assertEqual(self.archive.read_bytes(), before)

    def test_missing_platform_or_version(self):
        for path in list(self.files)[:4]:
            with self.subTest(path=path):
                data = self.files.pop(path)
                self.write_zip()
                with self.assertRaisesRegex(ValueError, "Missing required files"):
                    self.build()
                self.files[path] = data

    def test_wrong_platform_or_empty_binary(self):
        for path, arch_offset in zip(list(self.files)[:3], (68, 18, 8)):
            original = self.files[path]
            wrong_arch = bytearray(original)
            wrong_arch[arch_offset] ^= 1
            for data in (b"", b"not a binary", original[:4], original[:-1], wrong_arch):
                with self.subTest(path=path, data=data):
                    self.files[path] = data
                    self.write_zip()
                    with self.assertRaisesRegex(ValueError, "platform binary"):
                        self.build()

    def test_bad_header_offsets(self):
        for path, offset, fmt in zip(list(self.files)[:3], (60, 32, 16), ("<I", "<Q", ">I")):
            data = bytearray(self.files[path])
            struct.pack_into(fmt, data, offset, len(data))
            self.files[path] = data
            self.write_zip()
            with self.subTest(path=path), self.assertRaisesRegex(ValueError, "platform binary"):
                self.build()

    def test_toolkit_limits(self):
        self.write_zip()
        manifest = self.build()
        size = len(encode_manifest(manifest))
        with patch("generate_toolkit_manifest.MAX_MANIFEST", size):
            encode_manifest(manifest)
        with patch("generate_toolkit_manifest.MAX_MANIFEST", size - 1):
            with self.assertRaisesRegex(ValueError, "limit"):
                encode_manifest(manifest)
        for limit, boundary in (("MAX_ENTRIES", 1 + len(self.files)),
                                ("MAX_ARCHIVE", self.archive.stat().st_size),
                                ("MAX_EXPANDED", sum(map(len, self.files.values())))):
            with self.subTest(limit=limit), patch("generate_toolkit_manifest." + limit, boundary):
                self.build()
            with patch("generate_toolkit_manifest." + limit, boundary - 1):
                with self.assertRaisesRegex(ValueError, "limit"):
                    self.build()

    def test_invalid_version_marker(self):
        for marker in (b"version|1.17", b"version|1.18\nversion|1.18", b"name|BPB", b"\xff"):
            with self.subTest(marker=marker):
                self.files["skunkcrafts_updater.cfg"] = marker
                self.write_zip()
                with self.assertRaises(ValueError):
                    self.build()

    def test_invalid_release_identity(self):
        self.write_zip()
        for tag in ("v1.17", "v1.18.3", "v1.18/../x", "v1.18\n", "1.18"):
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                build_manifest(self.archive, tag, "stable")
        with self.assertRaises(ValueError):
            build_manifest(self.archive, "v1.18", "unknown")

    def test_unsafe_and_conflicting_paths(self):
        for path in ("../escape", "/absolute", "Other/file", "BetterPushback/../escape",
                     "BetterPushback/data/./x", "BetterPushback/data//x",
                     "BetterPushback/C:drive", "BetterPushback/CON.txt", "BetterPushback/a. ",
                     "BetterPushback/data/empty.txt", "BetterPushback/data/EMPTY.TXT",
                     "BetterPushback/DATA/other", "BetterPushback/data", "BetterPushback/data/empty.txt/x"):
            with self.subTest(path=path), warnings.catch_warnings():
                warnings.simplefilter("ignore", UserWarning)
                self.write_zip(path)
                with self.assertRaises(ValueError):
                    self.build()

    def test_raw_zip_names(self):
        # zipfile normalizes backslashes on Windows and truncates NULs on write.
        for separator in (b"\\", b"\0"):
            self.write_zip("BetterPushback/a/b")
            raw = self.archive.read_bytes()
            self.archive.write_bytes(raw.replace(b"BetterPushback/a/b", b"BetterPushback/a" + separator + b"b"))
            with self.assertRaisesRegex(ValueError, "Unsafe ZIP member"):
                self.build()

    def test_reject_links_and_special_files(self):
        for attributes in (stat.S_IFLNK << 16, stat.S_IFIFO << 16, 0x400):
            entry = zipfile.ZipInfo("BetterPushback/link")
            entry.external_attr = attributes
            self.write_zip(entry)
            with self.assertRaisesRegex(ValueError, "Unsupported ZIP member"):
                self.build()

    def test_unsupported_compression(self):
        with zipfile.ZipFile(self.archive, "w", zipfile.ZIP_BZIP2) as archive:
            archive.writestr("BetterPushback/file", b"compressed")
        with self.assertRaisesRegex(ValueError, "Unsupported ZIP member"):
            self.build()

    def test_corrupt_archive(self):
        self.write_zip()
        self.archive.write_bytes(self.archive.read_bytes()[:-20])
        with self.assertRaises(zipfile.BadZipFile):
            self.build()


if __name__ == "__main__":
    unittest.main()
