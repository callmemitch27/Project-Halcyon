import json, re, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core, fpga, halcyon_mcu
from test_safety import backup, put_app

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
    def perform(self, layout='three-systems', running=MT, after=HALCYON, backup_first=True):
        writes, events = [], []
        flash = backup(layout, '1.0.0-beta.17')

        def read_flash(port, offset, size, path, log):
            events.append('read' if offset == 0 else ('read', offset))
            Path(path).write_bytes(bytes(flash[offset:offset + size]))

        def run_tool(port, args, idle_timeout=None):
            if args[0] == 'verify_flash':
                events.append(('verify', int(args[1], 16)))
            else:
                writes.append(int(args[-2], 16)); events.append(('write', int(args[-2], 16)))

        versions = iter([running, after])
        with tempfile.TemporaryDirectory() as tmp, \
                patch.object(core, 'device_ports', return_value=['/dev/cu.test']), \
                patch.object(core, 'version', side_effect=lambda port: next(versions)), \
                patch.object(core, 'read_flash', read_flash), patch.object(core, 'run_tool', run_tool), \
                patch.object(fpga, 'run', side_effect=AssertionError('FPGA programmer used')):
            image = app_image(Path(tmp) / 'mcu_fw.bin')
            try:
                folder = halcyon_mcu.install(image, tmp, log=lambda s: None, sleep=lambda s: None, backup=backup_first)
            except ValueError as exc:
                return writes, events, exc, None
            return writes, events, None, json.loads((folder / 'installation.json').read_text())['stage']

    def test_backs_up_then_writes_only_the_app(self):
        writes, events, error, stage = self.perform()
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertEqual(writes, [core.THREE_SYSTEMS_APP[0]])
        self.assertEqual(events, ['read', ('verify', 0), ('write', 0x260000), ('verify', 0x260000)])

    def test_halcyon_over_halcyon(self):
        _, _, error, stage = self.perform(running=HALCYON)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')

    def test_without_backup_reads_only_the_partition_table(self):
        writes, events, error, stage = self.perform(running=HALCYON, backup_first=False)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertEqual(events, [('read', core.TABLE_OFFSET), ('write', 0x260000), ('verify', 0x260000)])
        writes, _, error, _ = self.perform(layout='stock', backup_first=False)
        self.assertIsNotNone(error); self.assertEqual(writes, [])

    def test_unconfirmed_version_is_reported_not_failed(self):
        _, _, error, stage = self.perform(after=MT)
        self.assertIsNone(error); self.assertEqual(stage, 'complete_unconfirmed')

    def test_refuses_stock_layout_and_firmware(self):
        writes, _, error, _ = self.perform(layout='stock')
        self.assertIsNotNone(error); self.assertEqual(writes, [])
        writes, events, error, _ = self.perform(running={'mcu': 'v0.13.4', 'fpga': '18.37', 'chromatic': 'v4.2'})
        self.assertIsNotNone(error); self.assertEqual(writes, []); self.assertEqual(events, [])


if __name__ == '__main__':
    unittest.main()
