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

from test_online import CUR, NEXT  # noqa: E402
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
                       patch.object(core, 'LOCK_FILE', tmp / 'halcyon-installer.lock'),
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

    def downloaded(self):
        """A newer release (NEXT) downloaded into a temporary cache: (Check, folder)."""
        import json, online
        from test_online import Server, release
        doc, files = release()
        m = online.parse(json.dumps(doc).encode())
        return online.Check('ready', m), online.download(m, Server(doc, files), Path(self.tmp.name) / 'fw')

    def test_downloaded_firmware_waits_for_the_job_then_replans(self):
        self.addCleanup(core.use_bundled)
        a = self.show(OLD)
        a.busy = True
        a.firmware_checked(self.downloaded())
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')   # never under a running job
        a.busy = False
        with patch('online.prune'):
            a.poll_events()
        a.root.update_idletasks()
        self.assertEqual(core.RELEASE, 'halcyon-' + NEXT)
        self.assertEqual(plan.make_plan(OLD).row('mcu').status, f'1.2.0 \u2192 {NEXT}')
        self.assertEqual(a.firmware_note_text(), (f'Using Halcyon {NEXT} firmware, downloaded from GitHub.', False))
        self.assertEqual(a.row_widgets['mcu'].ticked, True)
        self.assertEqual(a.drawn, (core.RELEASE, plan.make_plan(OLD, a.choice)))   # redrawn with the switch

    def test_release_needing_a_new_installer_says_so(self):
        import online
        from test_online import release
        import json
        doc, _ = release(min_installer='9.0.0')
        a = self.show(OLD)
        a.firmware_checked((online.Check('needs_installer', online.parse(json.dumps(doc).encode())), None))
        self.assertEqual(a.firmware_note_text(), (f'Halcyon {NEXT} is out and needs the new installer.', True))
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')
        a.firmware_newer = None

    def test_turning_the_check_off_goes_back_to_the_bundled_firmware(self):
        self.addCleanup(core.use_bundled)
        self.addCleanup(settings.set_check_firmware, True)
        a = self.show(OLD)
        with patch('online.prune'):
            a.firmware_checked(self.downloaded())
        self.assertEqual(core.FIRMWARE_SOURCE, 'downloaded')
        a.toggle_firmware_check()
        self.assertFalse(settings.check_firmware())
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')
        self.assertIsNone(a.firmware_note_text())

    def test_turning_the_check_on_redraws_before_update_can_write(self):
        import online
        self.addCleanup(core.use_bundled)
        self.addCleanup(settings.set_check_firmware, True)
        settings.set_check_firmware(False)
        a = self.show(UP_TO_DATE)
        self.assertFalse(a.row_widgets['mcu'].ticked)
        result, folder = self.downloaded()
        with patch.object(online, 'cache_root', return_value=folder.parent), patch.object(a, 'check_firmware'):
            a.toggle_firmware_check()
        self.assertEqual(core.RELEASE, 'halcyon-' + NEXT)
        self.assertTrue(a.row_widgets['mcu'].ticked)   # the screen shows what Update would now write
        self.assertEqual(a.drawn, (core.RELEASE, a.current_plan()))

    def test_update_refuses_a_plan_it_did_not_show(self):
        self.addCleanup(core.use_bundled)
        a = self.show(UP_TO_DATE)
        result, folder = self.downloaded()
        import online
        online.use(result.manifest, folder)   # switched behind the screen's back
        with patch.object(a, 'run', side_effect=AssertionError('wrote what it did not show')):
            a.begin_update()
        self.assertEqual(a.drawn, (core.RELEASE, a.current_plan()))   # shown again instead

    def test_pulled_release_switches_back_to_bundled(self):
        import json, online
        from test_online import release
        self.addCleanup(core.use_bundled)
        a = self.show(OLD)
        with patch('online.prune'):
            a.firmware_checked(self.downloaded())
            self.assertEqual(core.FIRMWARE_SOURCE, 'downloaded')
            doc, _ = release(version=core.bundled_release(), tag='v' + CUR)
            a.firmware_checked((online.Check('current', online.parse(json.dumps(doc).encode())), None))
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')
        self.assertIsNone(a.firmware_note_text())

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
        # The lock's tick was never the user's: Game Boy goes back to unticked and nothing is written.
        self.assertFalse(a.row_widgets['gb'].ticked or a.row_widgets['gb'].locked)
        self.assertEqual(a.current_plan().writes, [])
        a.set_gb('experimental')
        self.assertEqual(a.choice.gb, 'experimental')

    def test_toggle_ggnes_keeps_a_default_ticked_gb(self):
        a = self.show(OLD)   # its Game Boy core is out of date, so Game Boy is ticked by default
        defaults = plan.make_plan(OLD).writes
        self.assertTrue(a.row_widgets['gb'].ticked and not a.row_widgets['gb'].locked)
        a.toggle('ggnes')
        self.assertTrue(a.row_widgets['gb'].locked and a.row_widgets['gb'].ticked)
        a.toggle('ggnes')
        # Game Boy was ticked before the lock: it stays ticked when the lock goes.
        self.assertTrue(a.row_widgets['gb'].ticked and not a.row_widgets['gb'].locked)
        self.assertEqual(a.current_plan().writes, defaults)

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

    def test_gb_cores_are_named_standard_and_halcyon(self):
        a = self.app
        with patch.object(a, 'has_next', True):
            self.show(OLD)
            self.assertEqual([label for _, label in a.gb_switch.options], ['Standard', 'Halcyon'])
        with patch.object(plan, 'installed_gb', return_value='experimental'):
            self.show(UP_TO_DATE)
            self.assertIn('Game Boy core Halcyon', a.device_line.cget('text'))

    def test_gb_core_shown_whenever_the_gb_row_is_ticked(self):
        a = self.app
        with patch.object(a, 'has_next', True):
            self.show(OLD)
            self.assertEqual(a.gb_switch.value, 'standard')
        with patch.object(a, 'has_next', False):
            self.show(OLD)
            self.assertIsNone(a.gb_switch)
            self.assertIn('Standard', a.gb_note.cget('text'))
            self.show(UP_TO_DATE)   # not ticked, nothing bundled to switch to: no switch, no note
            self.assertIsNone(a.gb_switch)
            self.assertIsNone(a.gb_note)

    def test_running_rows_follow_the_write_order(self):
        a = self.show(OLD)
        a.toggle('ggnes')   # needs the temporary core in slot 0 first, which is the Game Boy row's
        a.update_plan = a.current_plan()
        a.plan = list(a.update_plan.steps)
        self.assertEqual(a.plan[2:4], ['mcu', 'fpga_chromagic'])
        self.assertEqual([r.key for r in a.running_rows()], ['backup', 'mcu', 'gb', 'ggnes', 'lynx', 'confirm'])
        a = self.show(STOCK)
        a.update_plan = a.current_plan()
        a.plan = list(a.update_plan.steps)
        self.assertEqual([r.key for r in a.running_rows()], ['backup', 'mcu', 'ggnes', 'lynx', 'gb', 'confirm'])

    def test_restore_preselects_this_units_backup(self):
        a = self.show(OLD)
        found = Path(settings.backups_root()) / 'Halcyon-backup-20261201-120000' / 'mcu-backup.bin'
        works = []
        with patch.object(core, 'restore_backup', return_value=found) as pick, \
                patch.object(core, 'check_restore_backup', return_value=(b'', '0.13.4-art31')), \
                patch.object(app, 'ask_open_filename') as picker, patch.object(app, 'messagebox') as box, \
                patch.object(core, 'restore') as restore, \
                patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append((op, work, kw))):
            box.askyesnocancel.return_value = True
            a.begin_restore()
            picker.assert_not_called()
            pick.assert_called_once_with(OLD.mac, settings.known_roots())
            self.assertIn(str(found), box.askyesnocancel.call_args[0][1])
            # The backup's date shows, so a backup of another unit (a swapped board keeps the MAC) is noticed.
            self.assertIn('from 1 Dec 2026', box.askyesnocancel.call_args[0][1])
            op, work, kw = works[0]
            work()
        self.assertIn(app.RESTORE_KEEP_ON, box.askyesnocancel.call_args[0][1])
        self.assertEqual((op, kw), ('restore', {'lock': 'restore'}))
        self.assertEqual(restore.call_args[0][0], found)

    def test_restore_falls_back_to_the_file_picker(self):
        a = self.show(None)
        works = []
        with patch.object(core, 'restore_backup', return_value=None), \
                patch.object(core, 'check_restore_backup', return_value=(b'', '0.13.4-art31')), \
                patch.object(app, 'ask_open_filename', return_value='C:/b/mcu-backup.bin') as picker, \
                patch.object(app, 'messagebox') as box, \
                patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append(op)):
            box.askyesno.return_value = True
            a.begin_restore()
        picker.assert_called_once()
        self.assertEqual(works, ['restore'])

    def test_a_run_that_fails_to_start_frees_the_device(self):
        a = self.show(OLD)
        with patch.object(app.threading, 'Thread', side_effect=RuntimeError('no threads')):
            with self.assertRaises(RuntimeError):
                a.begin_update()
        self.assertFalse(a.busy)
        self.assertTrue(a.tabs.enabled)
        self.assertIsNone(core.DEVICE_LOCK.owner())

    def test_check_again_takes_the_device(self):
        a = self.show(OLD)
        a.result, a.folder = {'note': None}, None
        a.recheck_note = tkinter.Label(a.screen)
        core.DEVICE_LOCK.try_take('inspect')
        with patch.object(core, 'recheck') as recheck:
            a.check_again()
        recheck.assert_not_called()
        self.assertFalse(a.busy)
        core.DEVICE_LOCK.release('inspect')
        done = threading.Event()
        with patch.object(core, 'recheck', side_effect=lambda folder: (done.set(), (False, None))[1]):
            a.check_again()
            done.wait(5)
        for _ in range(50):
            if core.DEVICE_LOCK.owner() is None:
                break
            time.sleep(0.02)
        self.assertIsNone(core.DEVICE_LOCK.owner())
        a.poll_events()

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
        # The Chromatic changed: the Update tab reads it again instead of showing the rows from before the run.
        self.assertIsNone(a.device)
        self.assertIsNone(a.read_port)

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

    def test_versions_unread_is_a_read_error(self):
        # A three-systems Chromatic that gave no versions: Read again, never a plan that switches its core.
        a = self.show(None)
        a.read_port, a.reading = 'COM9', True
        unread = plan.Device('three-systems', None, {**CURRENT, core.SLOT_GB: 'c' * 64}, 'aa:bb:cc:dd:ee:ff', '14 Dec')
        a.inspected(('COM9', unread, None))
        self.assertIsNone(a.device)
        self.assertEqual(a.row_widgets, {})
        self.assertEqual(a.device_line.cget('text'), plan.VERSIONS_UNREAD)
        self.assertFalse(a.update_button.enabled)
        links = [w for w in a.update_body.winfo_children()[-1].winfo_children() if getattr(w, 'text', None) == 'Read again'
                 or (hasattr(w, 'cget') and 'text' in w.keys() and w.cget('text') == 'Read again')]
        self.assertTrue(links)

    def other_process(self):
        other = core.ProcessLock()
        self.assertTrue(other.try_take())
        self.addCleanup(other.release)
        return other

    def test_auto_read_skips_while_another_process_holds_the_chromatic(self):
        a = self.show(None)
        a.read_port = None
        a.ports = ['COM9']
        other = self.other_process()
        a.inspect_device()   # core.inspect is never called (it would raise in tests)
        self.assertFalse(a.reading)
        self.assertIsNone(a.read_port)
        self.assertIsNone(core.DEVICE_LOCK.owner())
        self.assertIn('halcyon.py', a.device_line.cget('text'))
        other.release()
        with patch.object(app.threading, 'Thread') as thread:
            a.inspect_device()   # free again: the read starts
        thread.assert_called_once()
        self.assertTrue(a.reading)
        self.assertNotIn('halcyon.py', a.device_line.cget('text'))
        core.DEVICE_LOCK.release('inspect')
        a.reading, a.read_port = False, None

    def test_actions_refuse_while_another_process_holds_the_chromatic(self):
        a = self.show(OLD)
        self.other_process()
        with patch.object(a, 'run') as run, patch.object(app, 'messagebox') as box:
            a.begin_update()
            a.begin_backup()
        run.assert_not_called()
        self.assertEqual(box.showinfo.call_count, 2)
        self.assertIn('halcyon.py', box.showinfo.call_args[0][1])
        self.assertIsNone(core.DEVICE_LOCK.owner())

    def finish(self, operation, error, stage=None):
        a = self.show(OLD)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        if stage:
            (Path(tmp.name) / 'installation.json').write_text('{"stage": "%s"}' % stage)
        a.operation, a.folder, a.update_plan = operation, Path(tmp.name), a.current_plan()
        a.plan, a.done_steps, a.current = list(a.update_plan.steps), set(), None
        a.finished(error)
        return a

    def test_recovery_wording_names_the_buttons_that_exist(self):
        a = self.finish('update', 'boom')
        self.assertIn('press Update again', a.result['extra'])
        self.assertIn('More > Restore a backup… on the Update tab', a.result['extra'])
        a = self.finish('uninstall', 'boom')
        self.assertIn('More > Restore a backup… on the Update tab', a.result['extra'])
        a = self.finish('update', None, 'complete_unconfirmed')
        self.assertIn('More > Restore a backup… on the Update tab', a.result['extra'])
        a.rechecked((False, {'mcu': 'v1', 'fpga': '50.1'}))
        self.assertIn('press Update again', a.result['note'][1])
        a = self.finish('uninstall', None, 'complete_unconfirmed')
        a.rechecked((False, {'mcu': 'v1', 'fpga': '50.1'}))
        self.assertIn('More > Uninstall', a.result['note'][1])
        self.assertIn('More > Restore a backup…', a.result['note'][1])
        for done in (self.finish('update', 'boom'), a):
            text = done.result['extra'] + (done.result['note'] or ('', ''))[1]
            self.assertNotIn('Restore backup', text)
            self.assertNotIn('Try Uninstall', text)
        self.app.show_update()

    def test_more_menu_has_four_actions(self):
        a = self.show(UP_TO_DATE)
        menu = a.more_menu()
        self.assertEqual([menu.entrycget(i, 'label') for i in range(4)], MORE)
        self.assertEqual((menu.type(4), menu.type(5)), ('separator', 'checkbutton'))
        self.assertEqual(menu.entrycget(5, 'label'), 'Check GitHub for new firmware')
        self.assertEqual(menu.index('end'), 5)
        self.assertEqual(str(menu.entrycget(3, 'foreground')), app.T.down)
        menu.invoke(0)   # Reinstall everything ticks every row
        self.assertTrue(all(a.row_widgets[k].ticked for k in ('mcu', 'gb', 'ggnes', 'lynx')))
        works = []
        with patch.object(a, 'run', side_effect=lambda op, work, folder, **kw: works.append((op, kw))):
            a.more_menu().invoke(2)   # Back up only: no question, the device lock
        self.assertEqual(works, [('backup', {'lock': 'backup'})])


if __name__ == '__main__':
    unittest.main()
