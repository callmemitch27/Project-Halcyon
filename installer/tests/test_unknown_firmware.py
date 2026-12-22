"""Firmware this installer doesn't know (ModRetro's beta, a newer ModRetro release): named when the Chromatic is
first read, never planned for, and Restore over it only after its own confirmation."""
import contextlib, io, json, runpy, sys, tempfile, unittest
from pathlib import Path
from unittest.mock import patch

import app, core, plan
import test_halcyon_cli as tc
import test_safety as ts
import test_update_tab as tu
from test_halcyon_cli import CURRENT, OLD_RELEASE, Chromatic, cli, one_device

setUpModule = tc.setUpModule
STOCK_46 = {'mcu': 'v0.13.8', 'fpga': '18.14', 'chromatic': 'v4.6'}
NEW_MCU = {'mcu': 'v0.14.2', 'fpga': '18.14', 'chromatic': 'v5.13'}
NEW_FPGA = {'mcu': 'v0.13.8', 'fpga': '19.2', 'chromatic': 'v4.6'}
OVER_HALCYON = {'mcu': 'v0.14.2', 'fpga': '50.1', 'chromatic': 'v5.13'}
OTHER_TABLE = [(1, 2, 0x9000, 0x6000), (1, 1, 0xF000, 0x1000), (0, 0, 0x10000, 0x180000), (1, 0x82, 0x190000, 0x200000)]
ADVICE = ('ModRetro\'s beta or a newer ModRetro release', 'Nothing was written', 'normal (not beta) channel',
          'save states may be lost')


def stock(running=STOCK_46, app_version='0.13.8', table=None):
    """A simulated Chromatic on the stock layout. running None: it never gives its versions."""
    unit = Chromatic('stock', app_version, running, record=None, mac=ts.MAC)
    if table is not None:
        flash = bytearray(unit.flash)
        flash[0x8000:0x8C00] = table + b'\xff' * (0xC00 - len(table))
        unit.flash = bytes(flash)
    if running is None:
        def silent(port, timeout=20):
            raise ValueError('No firmware version response.')
        unit.version = silent
    return unit


def look(unit):
    with tempfile.TemporaryDirectory() as tmp, unit.connected():
        return core.inspect('test', Path(tmp) / 'new', lambda s: None)


class Known(unittest.TestCase):
    def test_a_newer_modretro_release_name_is_not_known(self):
        # The MCU and FPGA numbers could stay the same: the release the unit names is evidence too.
        self.assertFalse(core.known_running(dict(STOCK_46, chromatic='v5.13')))
        self.assertFalse(core.known_running(dict(STOCK_46, chromatic='5.13-beta')))
        for name in ('v4.2', 'v4.5', 'v4.6', '1.0.1-art31 (4.2)', 'Halcyon 5.0.0 (ChroMagic)', 'x'):
            self.assertTrue(core.known_running(dict(STOCK_46, chromatic=name)), name)


class Read(unittest.TestCase):
    def refused(self, unit):
        with self.assertRaises(core.UnknownFirmware) as caught:
            look(unit)
        self.assertEqual(unit.writes(), [])
        return str(caught.exception)

    def test_unknown_versions_are_named_before_the_flash_is_read(self):
        for running in (NEW_MCU, NEW_FPGA):
            unit = stock(running)
            text = self.refused(unit)
            for part in (running['mcu'], running['fpga'], *ADVICE):
                self.assertIn(part, text)
            self.assertEqual(unit.reads, [])

    def test_unknown_table_is_named(self):
        text = self.refused(stock(table=ts.table_bytes(OTHER_TABLE)))
        self.assertIn('partition layout', text)
        for part in ADVICE:
            self.assertIn(part, text)

    def test_damaged_table_is_a_failed_read_not_a_firmware(self):
        table = bytearray(ts.table_bytes(OTHER_TABLE)); table[8] ^= 1
        with self.assertRaises(ValueError) as caught:
            look(stock(table=bytes(table)))
        self.assertNotIsInstance(caught.exception, core.UnknownFirmware)
        self.assertIn('checksum', str(caught.exception))

    def test_silent_unit_is_judged_by_its_app_header(self):
        text = self.refused(stock(None, '0.14.2'))
        self.assertIn('0.14.2', text)
        unit = Chromatic(app='9.9.9', record=CURRENT)
        unit.version = stock(None).version
        self.assertIn('9.9.9', self.refused(unit))

    def test_silent_old_stock_stays_installable_with_a_warning(self):
        device = look(stock(None, '0.13.4'))
        self.assertEqual((device.layout, device.running), ('stock', None))
        self.assertTrue(plan.make_plan(device).writes)
        self.assertTrue(plan.stock_unread(device))
        self.assertIn('beta', plan.STOCK_UNREAD)

    def test_recognised_units_are_read_as_before(self):
        unit = stock()
        device = look(unit)
        self.assertEqual((device.layout, device.running), ('stock', STOCK_46))
        self.assertEqual(unit.reads, [(0x8000, 0xC00), (core.CORE_RECORD_OFFSET, 0x1000)])
        self.assertFalse(plan.stock_unread(device))
        device = look(Chromatic())
        self.assertEqual((device.layout, device.running), ('three-systems', OLD_RELEASE))
        self.assertFalse(plan.stock_unread(device))

    def test_an_fpga_that_gave_no_version_is_a_failed_read(self):
        with self.assertRaises(ValueError) as caught:
            look(Chromatic(running=dict(OLD_RELEASE, fpga='0.0')))
        self.assertNotIsInstance(caught.exception, core.UnknownFirmware)
        self.assertEqual(str(caught.exception), core.FPGA_UNREAD)

    def test_unknown_mcu_over_a_halcyon_fpga_is_not_sent_to_the_updater(self):
        text = self.refused(stock(OVER_HALCYON))
        self.assertIn('Restore', text)
        self.assertIn('save states may be lost', text)
        self.assertNotIn('normal (not beta) channel', text)

    def test_a_reply_is_shown_short_and_printable(self):
        text = self.refused(stock({'mcu': 'v9\x1b[2J' + 'x' * 500, 'fpga': '18.14', 'chromatic': 'x'}))
        self.assertNotIn('\x1b', text)
        self.assertLess(len(text), 600)


class Runs(unittest.TestCase):
    """The engine's own gates say the same, for callers that never read the unit first."""
    def stops(self, op, **kwargs):
        _, writes, error, _ = ts.Flows.perform(self, op, **kwargs)
        self.assertIsInstance(error, core.UnknownFirmware)
        self.assertEqual(writes, [])

    def test_unknown_versions_and_app(self):
        for op in ('install', 'uninstall'):
            self.stops(op, running=NEW_MCU)
            self.stops(op, running=None, app='0.14.2')
        self.stops('backup_only', app='0.14.2')


class CommandLine(unittest.TestCase):
    def test_status_and_update_name_it(self):
        for argv in (('status',), ('update', '--yes'), ('update', '--all', '--yes')):
            unit = stock(NEW_MCU)
            with unit.connected():
                code, out = cli(*argv)
            self.assertEqual(code, 1, argv)
            for part in ('v0.14.2', *ADVICE):
                self.assertIn(part, out, argv)
            self.assertNotIn('MCU firmware  ', out)   # no rows
            self.assertEqual(unit.writes(), [])

    def test_status_json_says_unrecognised(self):
        with stock(NEW_MCU).connected():
            code, out = cli('status', '--json')
        self.assertEqual(code, 1)
        data = json.loads(out)
        self.assertEqual(data['versions'], NEW_MCU)
        self.assertIn('v0.14.2', data['unrecognised'])

    def test_silent_stock_gets_the_warning(self):
        with stock(None).connected():
            code, out = cli('status')
        self.assertEqual(code, 0, out)
        self.assertIn(plan.STOCK_UNREAD, out)
        with stock(None).connected(), patch.object(core, 'run') as run:
            code, out = cli('update', '--yes')
        self.assertEqual(code, 0, out)
        self.assertIn(plan.STOCK_UNREAD, out)
        run.assert_called_once()
        with stock().connected():
            self.assertNotIn(plan.STOCK_UNREAD, cli('status')[1])


class CommandLineRestore(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        ts.earlier_backup(layout='stock', app='0.13.4-art31')(Path(tmp.name))
        self.backup = str(next(Path(tmp.name).glob('*/mcu-backup.bin')))

    def restore(self, unit, *flags, answer=None):
        """Returns (exit code, output, whether core.restore ran). unit None: no serial port."""
        with (unit.connected() if unit else patch.object(core, 'device_ports', return_value=[])), \
                patch.object(core, 'restore') as restore:
            code, out = cli('restore', self.backup, *flags, answer=answer)
        return code, out, restore.called

    def test_recognised_units_keep_the_flow(self):
        for unit in (stock, Chromatic):
            code, out, ran = self.restore(unit(), '--yes')
            self.assertEqual((code, ran), (0, True), out)
            self.assertNotIn('save states', out)
            self.assertEqual(self.restore(unit(), answer='y')[0::2], (0, True))
            self.assertEqual(self.restore(unit(), answer='n')[0::2], (1, False))

    def test_yes_does_not_cover_an_unknown_or_unreadable_unit(self):
        for unit in (stock(NEW_MCU), stock(NEW_FPGA), stock(table=ts.table_bytes(OTHER_TABLE)), stock(None), None):
            code, out, ran = self.restore(unit, '--yes')
            self.assertEqual((code, ran), (1, False), out)
            for part in ('--allow-unknown', '0x8000', 'slot 0', 'save states', 'not in the backup', 'Nothing was written'):
                self.assertIn(part, out)

    def test_yes_with_the_flag_restores(self):
        for unit in (stock(NEW_MCU), stock(None), None):
            code, out, ran = self.restore(unit, '--yes', '--allow-unknown')
            self.assertEqual((code, ran), (0, True), out)
            self.assertIn('save states', out)   # still said

    def test_the_flag_alone_still_asks(self):
        self.assertEqual(self.restore(None, '--allow-unknown', answer='n')[0::2], (1, False))
        self.assertEqual(self.restore(None, '--allow-unknown', answer='y')[0::2], (0, True))

    def test_without_flags_the_word_is_typed(self):
        for unit in (stock(NEW_MCU), None):
            self.assertEqual(self.restore(unit, answer='y')[0::2], (1, False))
            self.assertEqual(self.restore(unit, answer='restore')[0::2], (0, True))

    def test_app_restore_takes_the_same_flag(self):
        for flags, ran in ((), False), (('--allow-unknown',), True):
            argv = ['app.py', '--restore', self.backup, str(Path(self.backup).parent / 'new'), *flags]
            with patch.object(sys, 'argv', argv), patch.object(core, 'device_ports', return_value=[]), \
                    patch.object(core, 'restore') as restore, contextlib.redirect_stdout(io.StringIO()) as out:
                try:
                    runpy.run_path(app.__file__, run_name='__main__')
                except SystemExit as exc:
                    self.assertEqual(exc.code, 1)
            self.assertEqual(restore.called, ran)
            self.assertEqual('--allow-unknown' in out.getvalue(), not ran)

    def test_no_port_and_no_backup_named_says_how(self):
        with patch.object(core, 'device_ports', return_value=[]):
            code, out = cli('restore')
        self.assertEqual(code, 1)
        self.assertIn('halcyon.py restore PATH', out)


@unittest.skipUnless(tu.HAVE_TK, 'needs tkinter and a display')
class Window(unittest.TestCase):
    setUpClass, tearDownClass = classmethod(tu.UpdateTab.setUpClass.__func__), classmethod(tu.UpdateTab.tearDownClass.__func__)
    setUp, tearDown, show = tu.UpdateTab.setUp, tu.UpdateTab.tearDown, tu.UpdateTab.show

    def words(self, widget=None):
        widget = widget or self.app.screen
        own = [str(widget.cget('text'))] if 'text' in widget.keys() else []
        return ' '.join(own + [self.words(w) for w in widget.winfo_children()])

    def read(self, device=None, error=None):
        a = self.show(None)
        a.read_port, a.reading = 'COM9', True
        a.inspected(('COM9', device, error))
        return a

    def test_unknown_firmware_is_named_as_soon_as_it_is_read(self):
        a = self.read(error=core.UnknownFirmware.versions(NEW_MCU))
        text = self.words()
        for part in ('v0.14.2', *ADVICE):
            self.assertIn(part, text)
        self.assertEqual(a.row_widgets, {})
        self.assertFalse(a.update_button.enabled)
        self.assertIn('Read again', text)
        a.apply_theme('dark'); a.apply_theme('light')   # drawn again from the same state
        self.assertIn('v0.14.2', self.words())

    def test_the_read_thread_hands_it_over(self):
        a = self.show(None)
        a.read_port = None
        unknown = core.UnknownFirmware.versions(NEW_MCU)

        class Now:
            def __init__(self, target, daemon): self.target = target
            def start(self): self.target()
        with patch.object(core, 'inspect', side_effect=unknown), patch.object(app.threading, 'Thread', Now):
            a.inspect_device()
        a.poll_events()
        self.assertIs(a.read_error, unknown)

    def test_silent_stock_warns_and_can_install(self):
        a = self.read(tu.STOCK)
        self.assertIn(plan.STOCK_UNREAD, self.words())
        self.assertTrue(a.update_button.enabled)
        a = self.read(plan.Device('stock', STOCK_46, {}, None, None))
        self.assertNotIn(plan.STOCK_UNREAD, self.words())

    def restore(self, a, warn=True):
        works = []
        with patch.object(core, 'restore_backup', return_value=None), \
                patch.object(core, 'check_restore_backup', return_value=(b'', '0.13.4-art31')), \
                patch.object(app, 'ask_open_filename', return_value='C:/b/mcu-backup.bin'), \
                patch.object(app, 'messagebox') as box, \
                patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append(op)):
            box.askyesno.side_effect = lambda title, text, **kw: warn if 'slot 0' in text else True
            a.begin_restore()
        core.DEVICE_LOCK.release('restore')
        return works, [c for c in box.askyesno.call_args_list if 'slot 0' in c.args[1]], box

    def test_restore_warns_over_unknown_or_unreadable_firmware(self):
        def unplugged():
            a = self.show(None)
            a.read_port, a.ports = None, []
            return a
        for a in (lambda: self.read(error=core.UnknownFirmware.versions(NEW_MCU)), lambda: self.read(error='No answer'),
                  lambda: self.read(tu.STOCK), unplugged):
            works, warned, _ = self.restore(a())
            self.assertEqual(works, ['restore'])
            self.assertEqual(len(warned), 1)
            for part in ('0x8000', 'save states', 'not in the backup'):
                self.assertIn(part, warned[0].args[1])
            self.assertEqual(warned[0].kwargs.get('default'), 'no')
            self.assertEqual(self.restore(a(), warn=False)[0], [])

    def test_restore_of_a_recognised_unit_is_as_before(self):
        for device in (tu.OLD, plan.Device('stock', STOCK_46, {}, None, None)):
            works, warned, _ = self.restore(self.show(device))
            self.assertEqual((works, warned), (['restore'], []))

    def test_restore_waits_for_a_read_to_finish(self):
        a = self.show(None)
        a.reading = True
        works, warned, box = self.restore(a)
        a.reading = False
        self.assertEqual((works, warned), ([], []))
        box.showinfo.assert_called_once()

    def test_a_refused_run_does_not_point_to_restore_first(self):
        a = self.show(tu.STOCK)
        unknown = core.UnknownFirmware.app('0.14.2')
        a.unknown_firmware = True
        a.operation, a.folder, a.update_plan = 'update', None, a.current_plan()
        a.plan, a.done_steps, a.current = list(a.update_plan.steps), set(), None
        a.finished(str(unknown))
        a.unknown_firmware = False
        self.assertIn('0.14.2', a.result['lines'])
        self.assertNotIn('If it keeps stopping, use', a.result['extra'])
        self.assertIn('Nothing on your Chromatic was changed', a.result['extra'])


if __name__ == '__main__':
    unittest.main()
