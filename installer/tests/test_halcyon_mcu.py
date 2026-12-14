import contextlib, io, json, re, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core, fpga, halcyon_mcu
from test_safety import backup, put_app
from test_halcyon_cli import Chromatic, SILENT
import settings


def setUpModule():
    """Never look on GitHub for firmware here."""
    patcher = patch.object(settings, 'check_firmware', return_value=False)
    patcher.start()
    unittest.addModuleCleanup(patcher.stop)


MT = {'mcu': 'v' + halcyon_mcu.MAGIC_TRICK_RELEASE, 'fpga': '50.1', 'chromatic': 'Magic Trick 1.0 beta (ChroMagic)'}
HALCYON = {'mcu': 'v' + core.RELEASE, 'fpga': '50.1', 'chromatic': core.TARGET['chromatic']}


def app_image(path, version=core.RELEASE, size=0x1000, project=b'mcu_fw'):
    data = bytearray(b'\xff' * size)
    put_app(data, 0, version, project)
    Path(path).write_bytes(bytes(data))
    return path


class ReportedId(unittest.TestCase):
    """The installer's expected 'chromatic' value follows RELEASE and matches what the firmware build reports."""
    def test_follows_the_release(self):
        self.assertEqual(core.TARGET['chromatic'], 'Halcyon ' + core.RELEASE.removeprefix('halcyon-') + ' (ChroMagic)')
        self.assertLessEqual(len(core.TARGET['chromatic']), 32)
        self.assertIn('ChroMagic', core.TARGET['chromatic'])

    def test_matches_the_firmware_config(self):
        config = (Path(__file__).resolve().parents[2] / 'mcu' / 'sdkconfig.wifi.defaults').read_text()
        values = dict(re.findall(r'^(CONFIG_\w+)="(.*)"$', config, re.M))
        self.assertEqual(values['CONFIG_APP_PROJECT_VER'], core.RELEASE)
        self.assertEqual(values['CONFIG_CHROMATIC_FW_ID_STR'], core.TARGET['chromatic'])


class Image(unittest.TestCase):
    def test_accepts_halcyon_builds_and_the_magic_trick_release(self):
        with tempfile.TemporaryDirectory() as tmp:
            for version in ['halcyon-0.1.0', 'halcyon-1.2.3-rc.1', halcyon_mcu.MAGIC_TRICK_RELEASE]:
                self.assertEqual(halcyon_mcu.check_image(app_image(Path(tmp) / 'a.bin', version)), ('mcu_fw', version))
            # the bundled Halcyon build, and the Magic Trick firmware kept as the way back
            self.assertEqual(halcyon_mcu.check_image(core.image('mcu')), ('mcu_fw', core.RELEASE))
            mt = core.FIRMWARE_DIR / 'magic-trick-1.0.0-beta.17-mcu.bin'
            self.assertEqual(halcyon_mcu.check_image(mt), ('mcu_fw', halcyon_mcu.MAGIC_TRICK_RELEASE))

    def test_refuses_other_images(self):
        with tempfile.TemporaryDirectory() as tmp:
            for kwargs in [dict(size=core.THREE_SYSTEMS_APP[1] + 1), dict(version='9.9.9'), dict(project=b'other'),
                           dict(version='0.13.4'), dict(version='1.0.0-beta.9'), dict(version='halcyon-x')]:
                with self.assertRaises(ValueError):
                    halcyon_mcu.check_image(app_image(Path(tmp) / 'a.bin', **kwargs))
            empty = Path(tmp) / 'e.bin'; empty.write_bytes(b'')
            with self.assertRaises(ValueError):
                halcyon_mcu.check_image(empty)


class Install(unittest.TestCase):
    """halcyon_mcu.py IMAGE is now halcyon.py update --only mcu --mcu IMAGE: the same backup, write and check."""
    def perform(self, layout='three-systems', running=MT, after=HALCYON, backup_first=True, answer=None):
        chromatic = Chromatic(layout=layout, app='1.0.0-beta.17', running=running, record=None, after=after)
        out = io.StringIO()

        def ask(prompt=''):
            print(prompt)
            return answer
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected(), contextlib.redirect_stdout(out), \
                patch('builtins.input', side_effect=ask):
            image = app_image(Path(tmp) / 'mcu_fw.bin')
            argv = ['halcyon_mcu.py', str(image), '--backup-dir', tmp] + ['--no-backup'] * (not backup_first)
            code = halcyon_mcu.main(argv + ['--yes'] * (answer is None))
            folders = list(Path(tmp).glob('Halcyon-backup-*'))
            stage = json.loads((folders[0] / 'installation.json').read_text())['stage'] if folders else None
        self.output = out.getvalue()
        return chromatic, code, stage

    INSPECT = [(core.TABLE_OFFSET, 0xC00), (core.CORE_RECORD_OFFSET, core.CORE_RECORD_SIZE)]

    def test_backs_up_then_writes_only_the_app(self):
        chromatic, code, stage = self.perform()
        self.assertEqual(code, 0, self.output); self.assertEqual(stage, 'complete')
        self.assertEqual(chromatic.reads, self.INSPECT + [(0, 0x400000)])
        self.assertEqual(chromatic.events, [('verify', 0), ('write', 0x260000, 'mcu_fw.bin'), ('verify', 0x260000)])

    def test_halcyon_over_halcyon(self):
        _, code, stage = self.perform(running=HALCYON)
        self.assertEqual(code, 0, self.output); self.assertEqual(stage, 'complete')

    def test_without_backup_reads_only_the_partition_table(self):
        chromatic, code, stage = self.perform(running=HALCYON, backup_first=False)
        self.assertEqual(code, 0, self.output); self.assertEqual(stage, 'complete')
        self.assertEqual(chromatic.reads, self.INSPECT + [(core.TABLE_OFFSET, 0xC00)])
        self.assertEqual(chromatic.events, [('write', 0x260000, 'mcu_fw.bin'), ('verify', 0x260000)])
        chromatic, code, _ = self.perform(layout='stock', backup_first=False)
        self.assertEqual(code, 1); self.assertEqual(chromatic.writes(), [])

    def test_unconfirmed_version_is_reported_not_failed(self):
        _, code, stage = self.perform(after=SILENT)
        self.assertEqual(code, 0, self.output); self.assertEqual(stage, 'complete_unconfirmed')

    def test_other_version_answering_stops(self):
        _, code, stage = self.perform(after=MT)
        self.assertEqual(code, 1); self.assertEqual(stage, 'all_images_verified')

    def test_stock_layout_and_old_firmware_are_refused(self):
        # The alias stays MCU-only: a Chromatic that would need cores is refused before any question, even with
        # --yes, and pointed at halcyon.py update.
        for layout, running in (('stock', MT), ('three-systems', {'mcu': 'v0.13.4', 'fpga': '18.37', 'chromatic': 'v4.2'})):
            for answer in (None, 'y'):
                chromatic, code, _ = self.perform(layout=layout, running=running, answer=answer)
                self.assertEqual(code, 1); self.assertEqual(chromatic.writes(), [])
                self.assertNotIn((0, 0x400000), chromatic.reads)
                self.assertNotIn('Write this?', self.output)
                self.assertIn('python halcyon.py update', self.output)
                self.assertIn('Nothing was written.', self.output)


if __name__ == '__main__':
    unittest.main()
