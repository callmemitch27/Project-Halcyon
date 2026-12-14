"""Library and Cartridge in the tabbed layout: every action of the old screens is still reachable, and their
device jobs share core.DEVICE_LOCK with the Update tab (waiting, never forcing)."""
import os, tempfile, unittest
from pathlib import Path
from unittest.mock import Mock, patch

import app, cartridge, core, plan, settings

try:
    import tkinter
    tkinter.Tk().destroy()
    HAVE_TK = True
except Exception:   # no tkinter (the idf python) or no display
    HAVE_TK = False

WAITING = 'Waiting for the Update tab to finish reading'


def gb_rom(size=0x40000, title=b'MR.TETRIS'):
    rom = bytearray(b'\x5a' * size)
    rom[0x134:0x143] = title.ljust(0x143 - 0x134, b'\0')
    rom[0x143] = 0x80
    rom[0x147] = 0x1b
    rom[0x148] = (size // 0x8000).bit_length() - 1
    rom[0x149] = 3
    rom[0x14d] = (-sum(rom[0x134:0x14d]) - (0x14d - 0x134)) & 0xff
    return bytes(rom)


def widgets(root):
    for child in root.winfo_children():
        yield child
        yield from widgets(child)


def actions(root):
    """Every button and link under root: (text, the thing to call)."""
    found = []
    for w in widgets(root):
        if isinstance(w, app.PixelButton):
            found.append((w.text, w.invoke))
        elif isinstance(w, tkinter.Label) and callable(getattr(w, 'command', None)):
            found.append((w.cget('text'), w.command))
    return found


def texts(root):
    return [w.cget('text') for w in widgets(root) if isinstance(w, tkinter.Label)]


@unittest.skipUnless(HAVE_TK, 'needs tkinter and a display')
class TabsLayout(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.patches = [patch.object(settings, '_path', lambda: tmp / 'settings.json'),
                       patch.object(settings, 'default_root', lambda: tmp / 'backups'),
                       patch.object(core, 'device_ports', lambda: ['COM9']),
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
        a = self.app
        a.busy, a.cart, a.device_wait, a.route = False, None, None, 'folder'
        for name in [k for k in vars(a) if k in self.patched]:
            delattr(a, name)

    def tearDown(self):
        for owner in ('inspect', 'library', 'cartridge', 'update'):
            core.DEVICE_LOCK.release(owner)

    patched = ('begin_library', 'clips_help', 'begin_cart_read', 'begin_cart_restore', 'show_cart_backup_history',
               'cart_add_games', 'cart_replace_rom', 'cart_remove', 'cart_find_art', 'cart_pick_art',
               'cart_clear_art', 'begin_cart_write', 'cart_set_mode', 'cart_pick_own', 'cart_forget', 'open_folder',
               'run', 'library_target', 'cart_connection')

    def mock(self, *names):
        for name in names:
            setattr(self.app, name, Mock(name=name))

    def test_library_has_every_action(self):
        a = self.app
        self.mock('begin_library', 'clips_help')
        a.show_library()
        a.root.update_idletasks()
        shown = texts(a.screen)
        self.assertIn('SD card', shown)
        self.assertIn('Nothing on the card is deleted unless you use Remove games.', shown)
        for title in ('Add games', 'Box art', 'Cheats', 'Gameplay clips', 'Remove games'):
            self.assertIn(title, shown)
        for _, call in actions(a.screen):
            call()
        self.assertEqual({c.args for c in a.begin_library.call_args_list},
                         {('games', 'files'), ('games', 'folder'), ('covers', None), ('cheats', None),
                          ('previews', 'files'), ('previews', 'folder'), ('remove', None)})
        a.clips_help.assert_called_once()
        # The route is a segmented control with the three ways to reach the card.
        self.assertEqual(a.route_switch.options, [('folder', 'Card reader'), ('wifi', 'Wi-Fi'), ('usb', 'USB (slow)')])
        a.route_switch.command('wifi')
        self.assertEqual(a.route, 'wifi')
        self.assertIn('Wi-Fi', a.route_note.cget('text'))
        a.route_switch.command('folder')
        # The replace tick.
        self.assertEqual(a.replace_box.text.cget('text'), 'Replace box art, clips and cheats that are already there')
        before = a.replace
        a.toggle_replace()
        self.assertEqual(a.replace, not before)
        a.toggle_replace()

    def test_library_counts_a_chosen_card(self):
        a = self.app
        card = Path(self.tmp.name) / 'card'
        (card / 'CHROMAGIC/BACKUPS/GB').mkdir(parents=True, exist_ok=True)
        (card / 'CHROMAGIC/BACKUPS/GB/Tetris.gb').write_bytes(b'x')
        (card / 'CHROMAGIC/BACKUPS/GB/Kirby.gb').write_bytes(b'x')
        (card / 'CHROMAGIC/ART/GB').mkdir(parents=True, exist_ok=True)
        (card / 'CHROMAGIC/ART/GB/Tetris.gb.cma').write_bytes(b'x')
        line = '2 games · 1 with box art · 0 with cheats · 0 clips'
        a.card_root, a.counts_cache, a.route = card, None, 'folder'
        try:
            with patch.object(a, 'card_counts', wraps=a.card_counts) as counted:
                a.show_library()
                self.assertIn(line, texts(a.screen))
                self.assertIn('Get 1', [text for text, _ in actions(a.screen)])
                self.assertEqual(a.status[1], 'SD card: %s' % card)
                a.show_library()   # the card isn't walked again for every redraw
                self.assertEqual(counted.call_count, 1)
                # Wi-Fi and USB reach whatever card is in the Chromatic: no card reader counts.
                a.route_switch.command('wifi')
                self.assertNotIn(line, texts(a.screen))
                self.assertEqual(a.status[1], 'SD card library')
                a.route_switch.command('folder')
                self.assertIn(line, texts(a.screen))
                # A finished Library job counts the card again.
                (card / 'CHROMAGIC/ART/GB/Kirby.gb.cma').write_bytes(b'x')
                a.operation, a.folder, a.history, a.library_result = 'covers', None, [], 'Added box art.'
                a.finished(None)
                a.show_library()
                self.assertEqual(counted.call_count, 2)
                self.assertIn('2 games · 2 with box art · 0 with cheats · 0 clips', texts(a.screen))
        finally:
            a.card_root = a.counts_cache = None

    def test_cartridge_has_every_action(self):
        a = self.app
        self.mock('begin_cart_read', 'begin_cart_restore', 'show_cart_backup_history')
        a.show_cartridge()
        a.root.update_idletasks()
        for _, call in actions(a.screen):
            call()
        for name in ('begin_cart_read', 'begin_cart_restore', 'show_cart_backup_history'):
            getattr(a, name).assert_called()
        self.assertEqual(a.cart_route_switch.options, [('wifi', 'Wi-Fi'), ('usb', 'USB')])
        a.cart_route_switch.command('usb')
        self.assertEqual((a.cart_route, a.cart_route_picked), ('usb', True))
        a.cart_route_picked = False

        # The editor, with one added game so there is something to write.
        image = gb_rom() + b'\xff' * ((2 << 20) - 0x40000)
        info = cartridge.parse(image)
        backup = Path(self.tmp.name) / 'cart.bin'
        a.cart = {'image': image, 'info': info, 'backup': backup, 'port': ('usb', 'COM9'), 'save': b'',
                  'games': [cartridge.Game('Shinobi.gg', b'\x01' * 0x20000)], 'mode': 'keep', 'own_art': None}
        editor = ('cart_add_games', 'cart_replace_rom', 'cart_remove', 'cart_find_art', 'cart_pick_art',
                  'cart_clear_art', 'begin_cart_write', 'begin_cart_read', 'begin_cart_restore',
                  'show_cart_backup_history', 'cart_set_mode', 'cart_pick_own', 'cart_forget', 'open_folder')
        self.mock(*editor)
        a.show_cartridge()
        a.root.update_idletasks()
        a.draw_cart()
        shown = texts(a.screen)
        self.assertIn('2 MB cart', shown)
        labels = [text for text, _ in actions(a.screen)]
        for text in ('Add games', 'Replace ROM', 'Remove', 'Find', 'Pick', 'None', 'Backup history',
                     'Restore a cart backup', 'Read again'):
            self.assertIn(text, labels)
        self.assertTrue(a.cart_write_button.text.startswith('Write to cart · ') and
                        a.cart_write_button.text.endswith(' KB'), a.cart_write_button.text)
        self.assertEqual([k for k, _ in a.cart_mode_switch.options], ['keep', 'replace', 'magic'])
        self.assertEqual([t for _, t in a.cart_mode_switch.options], ['Keep it', 'Own game', 'Chromatic cart'])
        self.assertIn('Keep MR.TETRIS first', a.cart_mode_note.cget('text'))
        for _, call in actions(a.screen):
            call()
        a.cart['mode'] = 'replace'; a.draw_cart()   # the own game row shows its Choose game button
        a.root.update_idletasks()
        for _, call in actions(a.screen):
            call()
        a.cart_mode_switch.command('magic')
        for name in editor:
            getattr(a, name).assert_called()
        a.cart = None

    def test_library_waits_for_device_lock(self):
        a = self.app
        a.show_library()
        a.route = 'usb'
        self.mock('run', 'library_target')
        a.library_target.return_value = ((lambda: None), None)
        self.assertTrue(core.DEVICE_LOCK.try_take('inspect'))
        a.begin_library('covers', None)
        a.run.assert_not_called()
        self.assertEqual(a.wait_line.cget('text'), WAITING)
        a.retry_device_job(a.device_wait)   # still held: keeps waiting
        a.run.assert_not_called()
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(a.device_wait)
        a.run.assert_called_once()
        self.assertEqual(a.run.call_args.args[0], 'covers')
        self.assertEqual(a.run.call_args.kwargs.get('lock'), 'library')
        self.assertEqual(core.DEVICE_LOCK.owner(), 'library')
        self.assertEqual(a.wait_line.cget('text'), '')
        core.DEVICE_LOCK.release('library')
        # A card reader never touches the Chromatic: no lock.
        a.run.reset_mock()
        a.route = 'folder'
        core.DEVICE_LOCK.try_take('inspect')
        a.begin_library('covers', None)
        a.run.assert_called_once()
        self.assertIsNone(a.run.call_args.kwargs.get('lock'))

    def test_switching_route_drops_a_waiting_library_job(self):
        a = self.app
        a.show_library()
        a.route = 'usb'
        self.mock('run', 'library_target')
        a.library_target.return_value = ((lambda: None), None)
        core.DEVICE_LOCK.try_take('inspect')
        a.begin_library('covers', None)
        wait = a.device_wait
        a.route_switch.command('wifi')
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(wait)
        a.run.assert_not_called()
        a.route_switch.command('folder')

    def editor(self):
        a = self.app
        image = gb_rom() + b'\xff' * ((2 << 20) - 0x40000)
        a.cart = {'image': image, 'info': cartridge.parse(image), 'backup': Path(self.tmp.name) / 'cart.bin',
                  'port': ('usb', 'COM9'), 'save': b'', 'mode': 'keep', 'own_art': None,
                  'games': [cartridge.Game('Shinobi.gg', b'\x01' * 0x20000)]}
        a.show_cartridge()
        a.root.update_idletasks()
        return a

    def test_a_waiting_cart_write_is_dropped_by_close_cart_and_edits(self):
        a = self.editor()
        self.mock('run', 'cart_connection')
        a.cart_connection.return_value = ('usb', 'COM9')
        core.DEVICE_LOCK.try_take('inspect')
        with patch.object(app, 'messagebox') as box:
            box.askyesno.return_value = True
            a.begin_cart_write()
        wait = a.device_wait
        self.assertIsNotNone(wait)
        self.assertEqual(a.wait_line.cget('text'), WAITING)
        a.cart_forget()   # Close cart: the write was for that cart
        self.assertIsNone(a.device_wait)
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(wait)
        a.run.assert_not_called()
        self.assertIsNone(core.DEVICE_LOCK.owner())

        a = self.editor()
        core.DEVICE_LOCK.try_take('inspect')
        with patch.object(app, 'messagebox') as box:
            box.askyesno.return_value = True
            a.begin_cart_write()
        wait = a.device_wait
        a.cart_set_mode('magic')   # an edit while waiting: the waiting write is for the cart as it was
        self.assertIsNone(a.device_wait)
        self.assertEqual(a.wait_line.cget('text'), '')
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(wait)
        a.run.assert_not_called()
        self.assertEqual(a.cart['mode'], 'magic')
        a.cart = None

    def test_waiting_retries_every_half_second_and_stops_when_the_tab_changes(self):
        a = self.app
        a.show_library()
        a.route = 'wifi'
        self.mock('run', 'library_target')
        a.library_target.return_value = ((lambda: None), None)
        core.DEVICE_LOCK.try_take('inspect')
        with patch.object(a.root, 'after') as after:
            a.begin_library('cheats', None)
        after.assert_called_once_with(500, a.retry_device_job, a.device_wait)
        wait = a.device_wait
        a.show_update()
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(wait)
        a.run.assert_not_called()
        self.assertIsNone(core.DEVICE_LOCK.owner())

    def test_cartridge_jobs_wait_for_device_lock(self):
        a = self.app
        a.show_cartridge()
        self.mock('run', 'cart_connection')
        a.cart_connection.return_value = ('usb', 'COM9')
        core.DEVICE_LOCK.try_take('inspect')
        a.begin_cart_read()
        a.run.assert_not_called()
        self.assertEqual(a.wait_line.cget('text'), WAITING)
        core.DEVICE_LOCK.release('inspect')
        a.retry_device_job(a.device_wait)
        self.assertEqual(a.run.call_args.args[0], 'cart_read')
        self.assertEqual(a.run.call_args.kwargs.get('lock'), 'cartridge')
        core.DEVICE_LOCK.release('cartridge')
        a.run.reset_mock()
        with patch.object(app, 'ask_open_filename', return_value=None):
            a.begin_cart_restore()   # cancelled at the picker: nothing waits, nothing runs
        a.run.assert_not_called()

    def test_every_lock_owner_has_plain_words(self):
        for owner in ('inspect', 'update', 'backup', 'uninstall', 'restore', 'recheck', 'library', 'cartridge'):
            self.assertIn(owner, app.DEVICE_BUSY)
            self.assertNotIn('—', app.DEVICE_BUSY[owner])


if __name__ == '__main__':
    unittest.main()
