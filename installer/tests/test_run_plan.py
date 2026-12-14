"""core.run executes a pick list plan with the install's own write calls; inspect and backup_only read only."""
import hashlib, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core, fpga, plan
from plan import Choice, Device
import test_safety as ts
import test_gb_next

GB, GG, NES, LYNX = ts.GB, ts.GG, ts.NES, ts.LYNX
OLD_GB = 'a' * 64
CURRENT = ts.BOTH_CORES
OLD_RELEASE = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1', 'chromatic': 'Halcyon 1.2.0 (ChroMagic)'}
UPDATE = dict(layout='three-systems', app='halcyon-1.2.0')
MCU = ('write', core.THREE_SYSTEMS_APP[0], core.IMAGES['mcu'][0])


def ticks(*keys, **kwargs):
    return Choice(ticks=frozenset(keys), **kwargs)


def seen(running, record):
    """The Device the pick list was shown for."""
    return Device('three-systems', running, dict(record), None, None)


class RunPlan(unittest.TestCase):
    perform = ts.Flows.perform
    fpga_writes = ts.Flows.fpga_writes

    def run_plan(self, choice, running=OLD_RELEASE, record=CURRENT, expect=True, **kwargs):
        return self.perform('run', **UPDATE, running=running, record=record, choice=choice,
                            expect=seen(running, record) if expect is True else expect, **kwargs)

    def test_mcu_only_never_touches_fpga(self):
        events, writes, error, stage = self.run_plan(ticks('mcu'))
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertNotIn('preflight', events)
        self.assertNotIn('reset', events)
        self.assertFalse([e for e in events if isinstance(e, tuple) and e[0] == 'fpga'])
        self.assertEqual(writes, [MCU])
        self.assertEqual(self.records, [])

    def test_mcu_only_without_expect_never_touches_fpga(self):
        events, writes, error, stage = self.run_plan(ticks('mcu'), expect=None)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertNotIn('preflight', events); self.assertNotIn('reset', events)
        self.assertEqual(writes, [MCU])

    def test_gb_only_writes_slot0_and_record(self):
        record = {**CURRENT, core.SLOT_GB: OLD_GB}
        events, writes, error, stage = self.run_plan(ticks('gb'), record=record, after=OLD_RELEASE)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GB, core.IMAGES['fpga_gb'][0])])
        self.assertNotIn(MCU, writes)
        self.assertEqual(self.records, [{core.SLOT_GG: GG, core.SLOT_NES: NES, core.SLOT_LYNX: LYNX}, CURRENT])
        self.assertIn('preflight', events)

    def test_ggnes_writes_temporary_then_gb(self):
        # Game Gear + NES is current here, so ticking it is a forced rewrite: both slots are written.
        _, writes, error, _ = self.run_plan(ticks('ggnes'), after=OLD_RELEASE)
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GB, core.IMAGES['fpga_chromagic'][0]),
                                                    (core.SLOT_GG, core.IMAGES['fpga_gg'][0]),
                                                    (core.SLOT_NES, core.IMAGES['fpga_nes'][0]),
                                                    (core.SLOT_GB, core.IMAGES['fpga_gb'][0])])
        self.assertEqual(self.records, [{core.SLOT_LYNX: LYNX}, CURRENT])

    def test_ggnes_by_default_writes_only_the_slot_that_differs(self):
        record = {**CURRENT, core.SLOT_GG: '1' * 64}
        _, writes, error, _ = self.run_plan(Choice(), running=core.TARGET, record=record)
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GB, core.IMAGES['fpga_chromagic'][0]),
                                                    (core.SLOT_GG, core.IMAGES['fpga_gg'][0]),
                                                    (core.SLOT_GB, core.IMAGES['fpga_gb'][0])])
        self.assertEqual(self.records, [{core.SLOT_NES: NES, core.SLOT_LYNX: LYNX}, CURRENT])

    def test_device_changed_since_read_refuses(self):
        events, writes, error, _ = self.run_plan(Choice(), running=core.TARGET, expect=seen(OLD_RELEASE, CURRENT))
        self.assertEqual(str(error), core.DEVICE_CHANGED)
        self.assertEqual(writes, [])
        self.assertNotIn('read_flash', events)

    def test_record_changed_since_read_refuses(self):
        record = {**CURRENT, core.SLOT_GB: OLD_GB}
        _, writes, error, stage = self.run_plan(Choice(), record=record, expect=seen(OLD_RELEASE, CURRENT))
        self.assertEqual(str(error), core.DEVICE_CHANGED)
        self.assertEqual(writes, []); self.assertEqual(stage, 'device_changed')

    def test_confirm_expects_old_mcu_when_unticked(self):
        _, writes, error, stage = self.run_plan(ticks('gb'), record={**CURRENT, core.SLOT_GB: OLD_GB},
                                                after=OLD_RELEASE)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        # the new MCU answering would mean something else was written
        _, _, error, stage = self.run_plan(ticks('gb'), record={**CURRENT, core.SLOT_GB: OLD_GB},
                                           after=core.TARGET)
        self.assertIsNotNone(error); self.assertEqual(stage, 'all_images_verified')

    def test_nothing_ticked_writes_nothing(self):
        events, writes, error, _ = self.run_plan(Choice(ticks=frozenset()))
        self.assertIsNotNone(error); self.assertEqual(writes, []); self.assertEqual(events, [])

    def test_unbundled_experimental_is_refused_before_any_write(self):
        name = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (name, 'c' * 64)}):
            for expect in (True, None):
                events, writes, error, _ = self.run_plan(Choice(gb='experimental'), expect=expect)
                self.assertIsInstance(error, ValueError)
                self.assertIn('no experimental GB/GBC core', str(error))
                self.assertEqual(writes, []); self.assertEqual(events, [])

    def test_fresh_backup_choice_reads_in_full(self):
        def full(choice):
            self.run_plan(choice, mac=ts.MAC, earlier=ts.earlier_backup())
            return (0, 0x400000) in self.reads
        self.assertFalse(full(ticks('mcu')))
        self.assertTrue(full(ticks('mcu', fresh_backup=True)))

    def test_inspect_reads_about_8k(self):
        _, writes, error, _ = self.perform('inspect', **UPDATE, running=OLD_RELEASE, record=CURRENT, mac=ts.MAC,
                                           earlier=ts.earlier_backup(name='Halcyon-backup-20261201-120000'))
        self.assertIsNone(error)
        self.assertEqual(self.reads, [(0x8000, 0xC00), (core.CORE_RECORD_OFFSET, 0x1000)])
        self.assertEqual(writes, [])
        self.assertEqual(self.device, Device('three-systems', OLD_RELEASE, CURRENT, ts.MAC, '1 Dec'))

    def test_inspect_stock_layout_ignores_the_record(self):
        self.perform('inspect', running=ts.ART31, record=CURRENT)
        self.assertEqual((self.device.layout, self.device.record, self.device.earlier), ('stock', {}, None))

    def test_backup_only_writes_nothing(self):
        events, writes, error, stage = self.perform('backup_only', **UPDATE, running=OLD_RELEASE)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertEqual(writes, [])
        self.assertIn('mcu-backup.bin', self.files)
        self.assertIn(('verify', 0), events)
        data = bytes(ts.backup(UPDATE['layout'], UPDATE['app'], '0.13.4-art31'))
        self.assertEqual(self.meta['sha256'], hashlib.sha256(data).hexdigest())
        self.assertNotIn('reset', events)

    def test_install_still_matches_old_flows(self):
        loader = unittest.TestLoader()
        suite = unittest.TestSuite([loader.loadTestsFromTestCase(ts.Flows), loader.loadTestsFromTestCase(ts.ReuseBackup),
                                    loader.loadTestsFromTestCase(test_gb_next.Flows)])
        result = unittest.TestResult()
        suite.run(result)
        self.assertTrue(result.wasSuccessful(), result.failures + result.errors)


class ProgrammerFree(unittest.TestCase):
    """An MCU-only run never needs the FPGA programmer, even when something goes wrong."""
    run_plan = RunPlan.run_plan
    perform = ts.Flows.perform

    def test_mcu_only_backup_fails_plainly_when_device_does_not_return(self):
        clock = [0.0]

        def sleep(seconds):
            clock[0] += seconds
        with tempfile.TemporaryDirectory() as tmp, \
                patch.object(core, 'read_flash', side_effect=ValueError('Failed to connect to ESP32')), \
                patch.object(core, 'device_ports', return_value=[]), \
                patch.object(core.time, 'monotonic', side_effect=lambda: clock[0]), \
                patch.object(fpga, 'reset', side_effect=AssertionError('FPGA reset')) as reset:
            s = core.Session('test', Path(tmp) / 'b', lambda s: None, 'update', sleep, programmer=False)
            with self.assertRaises(ValueError) as caught:
                s.read(0, 0x400000, Path(tmp) / 'x.bin')
        reset.assert_not_called()
        self.assertEqual(str(caught.exception), core.NOT_BACK)

    def backup_only_without_programmer(self, **kwargs):
        clock = [0.0]
        ports = iter([['test']])

        def sleep(seconds):
            clock[0] += seconds
        with tempfile.TemporaryDirectory() as tmp, \
                patch.object(core, 'read_flash', side_effect=ValueError('Failed to connect to ESP32')), \
                patch.object(core, 'run_tool', return_value=''), \
                patch.object(core, 'device_ports', side_effect=lambda: next(ports, [])), \
                patch.object(core.time, 'monotonic', side_effect=lambda: clock[0]), \
                patch.object(fpga, 'tool', return_value=Path(tmp) / 'no-programmer'), \
                patch.object(fpga, 'reset', side_effect=AssertionError('FPGA reset')) as reset:
            with self.assertRaises(ValueError) as caught:
                core.backup_only('test', Path(tmp) / 'b', lambda s: None, sleep=sleep, **kwargs)
        reset.assert_not_called()
        self.assertEqual(str(caught.exception), core.NOT_BACK)

    def test_backup_only_without_programmer_fails_plainly(self):
        self.backup_only_without_programmer(programmer=False)
        self.backup_only_without_programmer()   # no programmer bundled

    def test_mcu_only_run_makes_a_programmer_free_session(self):
        made = []
        real = core.Session

        def spy(*args, **kwargs):
            made.append(kwargs.get('programmer', True))
            return real(*args, **kwargs)
        with patch.object(core, 'Session', side_effect=spy):
            self.run_plan(ticks('mcu'))
            self.run_plan(ticks('gb'), record={**CURRENT, core.SLOT_GB: OLD_GB}, after=OLD_RELEASE)
        self.assertEqual(made, [False, True])

    def test_kept_experimental_core_allows_mcu_only(self):
        # Experimental is installed but this download doesn't bundle it: the plan keeps it, so writing the MCU is fine.
        name = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
        record = {**CURRENT, core.SLOT_GB: 'c' * 64}
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (name, 'c' * 64)}):
            for expect in (True, None):
                events, writes, error, stage = self.run_plan(ticks('mcu', gb='experimental'), record=record, expect=expect)
                self.assertIsNone(error); self.assertEqual(stage, 'complete')
                self.assertEqual(writes, [MCU]); self.assertNotIn('preflight', events)

    def test_confirm_without_programmer_keeps_asking(self):
        answers = iter([OLD_RELEASE, core.TARGET])
        with patch.object(core, 'device_ports', return_value=['test']), \
                patch.object(core, 'version', side_effect=lambda port: next(answers)), \
                patch.object(fpga, 'reset', side_effect=AssertionError('FPGA reset')):
            after = core.confirm_without_programmer(dict(core.INSTALLED), lambda s: None, lambda s: None)
        self.assertEqual(after, core.TARGET)

    def test_confirm_messages_are_shared(self):
        for confirm in (core.confirm_without_programmer, core.confirm):
            with patch.object(core, 'device_ports', return_value=['test']), \
                    patch.object(core, 'version', return_value=OLD_RELEASE), patch.object(fpga, 'reset'):
                with self.assertRaises(ValueError) as caught:
                    confirm(dict(core.INSTALLED), lambda s: None, lambda s: None)
            self.assertEqual(str(caught.exception), core.not_confirmed(OLD_RELEASE))


class WaitForVersion(unittest.TestCase):
    def test_halcyon_mcu_uses_the_core_wait(self):
        import halcyon_mcu
        self.assertIs(halcyon_mcu.wait_for_version, core.wait_for_version)


if __name__ == '__main__':
    unittest.main()
