"""Check the repository build and the two-board archive without running firmware."""

import hashlib
import itertools
import json
from pathlib import Path
import re
import shutil
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"
ARCHIVE = "v3.30.3-ws2ch.12"


class ReleaseManifestTests(unittest.TestCase):
    def check_images(self, manifest, tag, boards, languages):
        self.assertEqual(manifest["tag"], tag)
        self.assertEqual(manifest["version"], tag.removeprefix("v"))
        offsets = {"app": "0x10000", "factory": "0x0"}
        expected = {
            f"T2CAN-{board}-{tag}-{lang}.{kind}.bin": (board, lang, kind)
            for board, lang, kind in itertools.product(boards, languages, offsets)
        }
        self.assertEqual(set(manifest["files"]), set(expected))
        self.assertEqual({p.name for p in DIST.glob(f"T2CAN-*-{tag}-*.bin")}, set(expected))
        for name, (board, lang, kind) in expected.items():
            with self.subTest(image=name):
                meta = manifest["files"][name]
                if tag == ARCHIVE:
                    self.assertEqual(meta["board"], board)
                    self.assertEqual(meta["lang"], lang)
                self.assertEqual(meta["offset"], offsets[kind])
                image = (DIST / name).read_bytes()
                self.assertGreater(len(image), 0)
                self.assertEqual(len(image), meta["bytes"])
                self.assertEqual(hashlib.sha256(image).hexdigest(), meta["sha256"])

    def test_repository_build(self):
        sketch, = ROOT.glob("*.ino")
        version = re.search(r'^#define\s+FW_VERSION\s+"(v[\w.-]+)"',
                            sketch.read_text(encoding="utf-8"), re.MULTILINE)
        self.assertIsNotNone(version, "Missing FW_VERSION in sketch")
        manifest = json.loads((DIST / "manifest.json").read_bytes())
        self.check_images(manifest, version[1], ["ws2ch"], ["zh"])

    def test_archived_dual_board_images(self):
        if not shutil.which("git") or not (ROOT / ".git").exists():
            self.skipTest("A Git checkout with the .12 tag is required")
        ref = f"refs/tags/{ARCHIVE}"
        status = subprocess.run(["git", "show-ref", "--verify", "--quiet", ref], cwd=ROOT)
        if status.returncode == 1:
            self.skipTest(f"Missing local tag {ARCHIVE}")
        status.check_returncode()
        data = subprocess.check_output(["git", "show", f"{ref}:dist/manifest.json"], cwd=ROOT)
        self.check_images(json.loads(data), ARCHIVE, ["ws2ch", "wsrs485"], ["en", "zh"])


if __name__ == "__main__":
    unittest.main()
