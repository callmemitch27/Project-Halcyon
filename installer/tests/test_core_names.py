"""The bundled cores carry Project Halcyon names (1.5.0); the hashes, not the names, say what is installed."""
import hashlib, sys, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import core, make_firmware_manifest  # noqa: E402

NAMES = (('fpga_gb', 'halcyon-gb-gbc.fs'), ('fpga_gg', 'halcyon-game-gear.fs'),
         ('fpga_nes', 'halcyon-nes.fs'), ('fpga_lynx', 'halcyon-lynx.fs'))


class CoreNamesTest(unittest.TestCase):
    def test_bundled_cores_have_halcyon_names(self):
        for key, name in NAMES:
            self.assertEqual(core.IMAGES[key][0], name)
            self.assertTrue((core.FIRMWARE_DIR / name).is_file(), name)
            self.assertEqual(hashlib.sha256((core.FIRMWARE_DIR / name).read_bytes()).hexdigest(), core.IMAGES[key][1])

    def test_no_magic_trick_core_left_in_the_bundle(self):
        self.assertEqual(sorted(p.name for p in core.FIRMWARE_DIR.glob('magic-trick-*.fs')), [])

    def test_release_assets_use_the_new_names(self):
        m = make_firmware_manifest.build('v9.9.9')
        self.assertEqual(m.images['fpga_gg'][0], 'halcyon-game-gear.fs')
        self.assertEqual(m.images['fpga_gb'][0], 'halcyon-gb-gbc.fs')


if __name__ == '__main__':
    unittest.main()
