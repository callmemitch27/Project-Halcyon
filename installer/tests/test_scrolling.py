import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import app

class ScreensScroll(unittest.TestCase):
    """A window shorter than its screen scrolls instead of cutting off the bottom (the library screen is
    taller than many laptop screens)."""

    @classmethod
    def setUpClass(cls):
        # No Chromatic is ever read here, and the real settings file is never touched.
        cls.tmp = tempfile.TemporaryDirectory()
        cls.patches = [patch.object(app.core, 'device_ports', lambda: []),
                       patch.object(app.settings, '_path', lambda: Path(cls.tmp.name) / 'settings.json'),
                       patch.object(app.settings, 'default_root', lambda: Path(cls.tmp.name) / 'backups')]
        for p in cls.patches:
            p.start()
        try:
            cls.app = app.App()
        except Exception as exc:   # no display (e.g. a headless CI runner)
            cls.stop_patches()
            raise unittest.SkipTest('needs a display: %s' % exc)
        cls.root = cls.app.root

    @classmethod
    def stop_patches(cls):
        for p in reversed(cls.patches):
            p.stop()
        cls.tmp.cleanup()

    @classmethod
    def tearDownClass(cls):
        cls.root.destroy()
        cls.stop_patches()

    def settle(self):
        for _ in range(4):
            self.root.update()
            self.app.layout_screen()

    def show(self, screen, height):
        getattr(self.app, screen)()
        self.app.fit_window()
        self.root.minsize(400, 150)
        self.root.geometry('900x%d' % height)
        self.settle()

    def show_half(self, screen):
        """Shows screen in a window whose scrolling area is about half the screen's height. A fixed
        height is not enough: with no Chromatic the Update screen is short, and with macOS fonts it
        fitted a 420 px window, so it rightly had no scroll bar."""
        self.show(screen, 420)
        chrome = 420 - self.app.scroller.winfo_height()
        self.show(screen, chrome + self.app.screen.winfo_reqheight() // 2)

    def test_short_window_scrolls_to_the_bottom(self):
        for screen in ('show_update', 'show_library'):
            self.show_half(screen)
            self.assertTrue(self.app.scroll_shown, screen)
            self.assertGreater(self.app.screen.winfo_reqheight(), self.app.scroller.winfo_height())
            self.app.scroller.yview_moveto(1.0); self.settle()
            self.assertEqual(self.app.scroller.yview()[1], 1.0)

    def test_tall_window_has_no_scroll_bar_and_fills(self):
        self.app.show_update(); self.app.fit_window()
        self.root.geometry('900x%d' % (self.app.screen.winfo_reqheight() + 250)); self.settle()
        if self.root.winfo_height() < self.app.screen.winfo_reqheight() + 200:
            self.skipTest('screen too small for a tall window')
        self.assertFalse(self.app.scroll_shown)
        self.assertEqual(self.app.screen.winfo_height(), self.app.scroller.winfo_height())

    def test_wheel_scrolls_and_a_new_screen_starts_at_the_top(self):
        self.show('show_library', 420)
        target = self.app.screen.winfo_children()[0]

        class Wheel:
            widget, delta, num = target, (-3 if app.sys.platform == 'darwin' else -120), None
        self.app.wheel(Wheel()); self.root.update()
        self.assertGreater(self.app.scroller.yview()[0], 0)
        self.app.show_update(); self.settle()
        self.assertEqual(self.app.scroller.yview()[0], 0)


if __name__ == '__main__':
    unittest.main()
