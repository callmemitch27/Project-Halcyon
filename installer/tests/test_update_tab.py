"""The Update tab: the pick list from plan.make_plan, its ticks and locks, Update, the running rows and More."""
import math, os, tempfile, threading, time, unittest
from pathlib import Path
from unittest.mock import patch

import app, core, plan, settings

try:
    import tkinter
    tkinter.Tk().destroy()
    HAVE_TK = True
except Exception:   # no tkinter (the idf python) or no display
    HAVE_TK = False

RUNNING_12 = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1', 'chromatic': 'Halcyon 1.2.0 (ChroMagic)'}
CURRENT = {core.SLOT_GB: core.digest('fpga_gb'), core.SLOT_GG: core.digest('fpga_gg'),
           core.SLOT_NES: core.digest('fpga_nes'), core.SLOT_LYNX: core.digest('fpga_lynx')}
OLD = plan.Device('three-systems', RUNNING_12, {**CURRENT, core.SLOT_GB: 'a' * 64}, 'aa:bb:cc:dd:ee:ff', '14 Dec')
UP_TO_DATE = plan.Device('three-systems', dict(core.TARGET), dict(CURRENT), 'aa:bb:cc:dd:ee:ff', '14 Dec')
STOCK = plan.Device('stock', None, {}, 'aa:bb:cc:dd:ee:ff', None)
MORE = ['Reinstall everything', 'Restore a backup…', 'Back up only', 'Uninstall (back to ChroMagic)']


@unittest.skipUnless(HAVE_TK, 'needs tkinter and a display')
class UpdateTab(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.ports = ['COM9']
        cls.patches = [patch.object(settings, '_path', lambda: tmp / 'settings.json'),
                       patch.object(settings, 'default_root', lambda: tmp / 'backups'),
                       patch.object(core, 'device_ports', lambda: list(cls.ports)),
                       patch.object(core, 'inspect', side_effect=AssertionError('no device reads in tests')),
                       patch.dict(os.environ, {'HALCYON_THEME': 'light'})]
        for p in cls.patches:
            p.start()
        cls.app = app.App()
        cls.app.root.withdraw()

    @classmethod
    def tearDownClass(cls):
        cls.app.root.destroy()
        for p in reversed(cls.patches):
            p.stop()
        app.T.use('light')
        cls.tmp.cleanup()

    def setUp(self):
        settings.accept(app.APP_VERSION)
        self.ports[:] = ['COM9']

    def tearDown(self):
        for owner in ('update', 'inspect', 'backup', 'uninstall', 'restore'):
            core.DEVICE_LOCK.release(owner)

    def show(self, device):
        a = self.app
        a.busy, a.consent, a.read_port, a.device, a.choice = False, True, 'COM9', device, plan.Choice()
        a.show_update()
        a.root.update_idletasks()
        return a

    def test_rows_from_plan(self):
        a = self.show(OLD)
        shown = plan.make_plan(OLD)
        self.assertEqual(set(a.row_widgets), set(plan.ITEMS))
        for row in shown.rows:
            self.assertEqual((a.row_widgets[row.key].ticked, a.row_widgets[row.key].locked), (row.ticked, row.locked))
        self.assertEqual(a.update_button.text, 'Update · about %d min' % math.ceil(shown.estimate_s / 60))
        # A Game Boy core this installer doesn't know (an older build) is never called Standard.
        self.assertEqual(a.device_line.cget('text'), 'On Halcyon 1.2.0 · Game Boy core unknown · backup from 14 Dec')
        self.assertEqual(a.tabs.current, 'Update')
        a = self.show(plan.Device('three-systems', RUNNING_12, dict(CURRENT), 'aa:bb:cc:dd:ee:ff', '14 Dec'))
        self.assertEqual(a.device_line.cget('text'), 'On Halcyon 1.2.0 · Game Boy core Standard · backup from 14 Dec')
        self.assertEqual(a.update_button.text, 'Update · about %d min' % math.ceil(
            plan.make_plan(a.device).estimate_s / 60))
        a = self.show(STOCK)
        self.assertTrue(a.update_button.text.startswith('Install · about '))
        self.assertTrue(all(w.locked for w in a.row_widgets.values()))

    def test_toggle_ggnes_locks_gb_row(self):
        a = self.show(UP_TO_DATE)
        self.assertFalse(a.row_widgets['gb'].ticked)
        a.toggle('ggnes')
        self.assertTrue(a.row_widgets['ggnes'].ticked)
        self.assertTrue(a.row_widgets['gb'].locked and a.row_widgets['gb'].ticked)
        a.toggle('ggnes')
        self.assertFalse(a.row_widgets['ggnes'].ticked)
        a.set_gb('experimental')
        self.assertEqual(a.choice.gb, 'experimental')

    def test_update_calls_run_with_choice_and_expect(self):
        a = self.show(OLD)
        a.toggle('lynx')
        works = []
        with patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append((op, work, folder, kw))), \
                patch.object(core, 'run') as run, patch.object(app, 'messagebox') as box:
            a.begin_update()
            self.assertEqual(core.DEVICE_LOCK.owner(), 'update')
            op, work, folder, kw = works[0]
            work()
            box.askyesno.assert_not_called()   # the list is the confirmation
        self.assertEqual(op, 'update')
        self.assertEqual(kw.get('lock'), 'update')
        self.assertEqual(Path(folder).parent, settings.backups_root())
        args, kwargs = run.call_args
        self.assertEqual(args[:2], ('COM9', folder))
        self.assertEqual(kwargs['choice'], a.choice)
        self.assertIn('lynx', a.choice.ticks)
        self.assertEqual(kwargs['expect'], OLD)
        self.assertEqual(kwargs['roots'], settings.known_roots())

    def test_update_refuses_while_the_device_is_busy(self):
        a = self.show(OLD)
        core.DEVICE_LOCK.try_take('inspect')
        with patch.object(a, 'run') as run, patch.object(app, 'messagebox') as box:
            a.begin_update()
        run.assert_not_called()
        box.showinfo.assert_called_once()
        self.assertEqual(core.DEVICE_LOCK.owner(), 'inspect')

    def test_nothing_ticked_button_inactive(self):
        a = self.show(OLD)
        a.toggle('mcu')
        a.toggle('gb')
        self.assertEqual(a.update_button.text, 'Nothing to write')
        self.assertFalse(a.update_button.enabled)
        with patch.object(a, 'run') as run:
            a.begin_update()
        run.assert_not_called()
        self.assertIsNone(core.DEVICE_LOCK.owner())

    def test_rows_cleared_without_one_device(self):
        for ports in ([], ['COM9', 'COM10']):
            a = self.show(OLD)
            self.ports[:] = ports
            a.refresh_device()
            self.assertIsNone(a.device)
            self.assertEqual(a.row_widgets, {})
            self.assertEqual(a.device_line.cget('text'), 'Connect one Chromatic')
            self.assertFalse(a.update_button.enabled)

    def test_redraw_keeps_running_rows(self):
        a = self.show(OLD)
        go = threading.Event()
        with patch.object(core, 'run', side_effect=lambda *args, **kw: go.wait(10)):
            a.begin_update()
            self.assertEqual(a.mode, 'running')
            keys = list(a.row_widgets)
            self.assertEqual(keys[0], 'backup')
            self.assertEqual(keys[-1], 'confirm')
            self.assertFalse(a.tabs.enabled)
            self.assertEqual(a.status, ('flag', 'Working, keep it plugged in'))
            a.apply_theme('dark')
            self.assertEqual(a.mode, 'running')
            self.assertEqual(list(a.row_widgets), keys)
            self.assertFalse(a.tabs.enabled)
            go.set()
            for _ in range(100):
                a.poll_events()
                if a.mode == 'finished':
                    break
                time.sleep(0.05)
        a.apply_theme('light')
        self.assertEqual(a.mode, 'finished')
        self.assertTrue(a.tabs.enabled)
        self.assertIsNone(core.DEVICE_LOCK.owner())
        statuses = {k: w.row.status for k, w in a.row_widgets.items()}
        self.assertEqual(statuses['mcu'], 'written, verified')
        self.assertEqual(statuses['ggnes'], 'skipped')

    def test_first_run_needs_consent_once(self):
        settings.save({})
        a = self.show(OLD)
        a.consent = settings.consented(app.APP_VERSION)
        a.show_update()
        self.assertEqual(a.row_widgets, {})
        self.assertFalse(a.continue_button.enabled)
        with patch.object(app, 'messagebox') as box, patch.object(a, 'run') as run:
            a.more_menu().invoke(3)   # Uninstall needs the notice accepted too
            run.assert_not_called()
            box.showinfo.assert_called_once()
        a.toggle_consent()
        self.assertTrue(a.continue_button.enabled)
        a.continue_button.invoke()
        self.assertTrue(settings.consented(app.APP_VERSION))
        self.assertEqual(set(a.row_widgets), set(plan.ITEMS))
        a.consent = settings.consented(app.APP_VERSION)   # as a new window would read it
        a.show_update()
        self.assertEqual(set(a.row_widgets), set(plan.ITEMS))

    def test_more_menu_has_four_actions(self):
        a = self.show(UP_TO_DATE)
        menu = a.more_menu()
        self.assertEqual([menu.entrycget(i, 'label') for i in range(menu.index('end') + 1)], MORE)
        self.assertEqual(str(menu.entrycget(3, 'foreground')), app.T.down)
        menu.invoke(0)   # Reinstall everything ticks every row
        self.assertTrue(all(a.row_widgets[k].ticked for k in ('mcu', 'gb', 'ggnes', 'lynx')))
        works = []
        with patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append((op, kw))):
            a.more_menu().invoke(2)   # Back up only: no question, the device lock
        self.assertEqual(works, [('backup', {'lock': 'backup'})])


if __name__ == '__main__':
    unittest.main()
