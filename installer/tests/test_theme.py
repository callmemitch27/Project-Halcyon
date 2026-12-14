"""The installer's colours: WCAG AA contrast in light and dark, and following the system's setting.
Run this file directly to print the contrast table: python tests/test_theme.py"""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))   # run directly, as well as under pytest
import app


def luminance(colour):
    channels = [int(colour[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    r, g, b = [c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4 for c in channels]
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    hi, lo = sorted((luminance(a), luminance(b)), reverse=True)
    return (hi + 0.05) / (lo + 0.05)


def pairs(T):
    """(what, foreground, background, minimum): every text, button and input colour pair the window draws.
    Text needs 4.5:1; outlines, marks and bars that show state need 3:1."""
    text, ui = 4.5, 3.0
    out = []
    for bg in ('bg', 'surface'):
        for fg in ('ink', 'mid', 'dim', 'accent', 'flag', 'down', 'up'):
            out.append(('%s text on %s' % (fg, bg), T[fg], T[bg], text))
    out += [
        ('Primary button label', T.on_accent, T.accent, text),
        ('Primary button label, hovered', T.on_accent, T.hover(T.accent), text),
        ('Primary button label, pressed', T.on_accent, T.pressed(T.accent), text),
        ('Secondary button label', T.ink, T.surface, text),
        ('Secondary button label, hovered', T.ink, T.hover(T.surface), text),
        ('Secondary button label, pressed', T.ink, T.pressed(T.surface), text),
        ('Danger button label', T.on_accent, T.down, text),
        ('Danger button label, hovered', T.on_accent, T.hover(T.down), text),
        ('Danger button label, pressed', T.on_accent, T.pressed(T.down), text),
        ('Disabled button label', T.dim, T.fill, text),
        ('Selected list row', T.on_accent, T.accent, text),
        ('List row picked for deletion', T.on_accent, T.down, text),
        ('Input and list outline on its card', T.dim, T.surface, ui),
        ('Unticked box and radio ring', T.dim, T.surface, ui),
        ('Selected option outline, focused input', T.accent, T.surface, ui),
        ('Ticked box and radio mark', T.accent, T.surface, ui),
        ('Tick inside the box', T.on_accent, T.accent, ui),
        ('Focus ring on the page', T.ink, T.bg, ui),
        ('Focus ring on a card', T.ink, T.surface, ui),
        ('Progress track outline (the orange bar alone is 2.5:1 on its track in light)', T.dim, T.track, ui),
        ('Progress text on surface', T.progress, T.surface, ui),
        ('Status text in mono', T.dim, T.bg, text),
        ('Scroll bar thumb outline', T.dim, T.track, ui),
        ('Done step tick', T.on_accent, T.up, ui),
        ('Result badge mark (done)', T.on_accent, T.up, ui),
        ('Result badge mark (almost done)', T.on_accent, T.flag, ui),
        ('Result badge mark (stopped)', T.on_accent, T.down, ui),
    ]
    return out


class Contrast(unittest.TestCase):
    def tearDown(self):
        app.T.use('light')

    def test_every_pair_meets_wcag_aa_in_both_modes(self):
        for mode in app.THEMES:
            app.T.use(mode)
            for what, fg, bg, minimum in pairs(app.T):
                with self.subTest(mode=mode, pair=what):
                    self.assertGreaterEqual(contrast(fg, bg), minimum, '%s %s on %s' % (what, fg, bg))

    def test_tokens_are_the_kingfisher_values(self):
        light, dark = app.THEMES['light'], app.THEMES['dark']
        self.assertEqual((light['bg'], light['accent'], light['progress']), ('#EAF3F4', '#0B6F7C', '#D9741C'))
        self.assertEqual((dark['bg'], dark['accent'], dark['progress']), ('#06151A', '#35B6C4', '#FFA34D'))
        for role in ('bg surface fill ink mid dim rule accent on_accent progress track thumb flag down up sheet'.split()):
            self.assertIn(role, light)
        self.assertEqual(set(app.THEMES['light']), set(app.THEMES['dark']))


class FollowsTheSystem(unittest.TestCase):
    def test_override(self):
        for mode in ('light', 'dark'):
            with patch.dict(os.environ, {'HALCYON_THEME': mode}):
                self.assertEqual(app.system_theme(), mode)

    def test_windows_registry(self):
        import types
        for value, mode in ((1, 'light'), (0, 'dark')):
            fake = types.SimpleNamespace(HKEY_CURRENT_USER=0, OpenKey=lambda *a: _Key(),
                                         QueryValueEx=lambda key, name, v=value: (v, 4))
            with patch.dict(os.environ, {'HALCYON_THEME': ''}), patch.object(app.sys, 'platform', 'win32'), \
                    patch.dict('sys.modules', {'winreg': fake}):
                self.assertEqual(app.system_theme(), mode)

    def test_linux_gsettings(self):
        for answer, mode in (("'prefer-dark'\n", 'dark'), ("'default'\n", 'light')):
            done = type('Done', (), {'stdout': answer})
            with patch.dict(os.environ, {'HALCYON_THEME': ''}), patch.object(app.sys, 'platform', 'linux'), \
                    patch.object(app.shutil, 'which', return_value='/usr/bin/gsettings'), \
                    patch.object(app.subprocess, 'run', return_value=done):
                self.assertEqual(app.system_theme(), mode)


class _Key:
    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False


class LiveSwitch(unittest.TestCase):
    """Switching light and dark while the window is open draws every screen again in the new colours."""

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
            with patch.dict(os.environ, {'HALCYON_THEME': 'light'}):
                cls.app = app.App()
        except Exception as exc:   # no display (e.g. a headless CI runner)
            cls.tearDownPatches()
            raise unittest.SkipTest('needs a display: %s' % exc)

    @classmethod
    def tearDownPatches(cls):
        for p in reversed(cls.patches):
            p.stop()
        cls.tmp.cleanup()

    @classmethod
    def tearDownClass(cls):
        cls.app.root.destroy()
        app.T.use('light')
        cls.tearDownPatches()

    def switch(self, mode):
        with patch.dict(os.environ, {'HALCYON_THEME': mode}):
            self.app.watch_theme()
        self.app.root.update_idletasks()   # not update(): a third Tk in one process can stall it on macOS

    def test_screens_follow_the_switch(self):
        a = self.app
        a.operation, a.folder, a.history = 'covers', None, []
        a.route, a.library_result = 'folder', 'Added box art for 3 games.'
        for screen in (a.show_update, a.show_library, a.show_cartridge, lambda: a.finished(None)):
            screen()
            mode = a.mode
            for theme in ('dark', 'light'):
                self.switch(theme)
                self.assertEqual(app.T.mode, theme)
                self.assertEqual(a.root.cget('bg'), app.THEMES[theme]['bg'])
                self.assertEqual(a.screen.cget('bg'), app.THEMES[theme]['bg'])
                self.assertEqual(a.mode, mode)

    def test_a_switch_waits_for_an_open_dialog(self):
        self.app.show_update()
        with patch.object(app.Modal, 'depth', 1):
            self.switch('dark')
            self.assertEqual(app.T.mode, 'light')
        self.switch('dark')
        self.assertEqual(app.T.mode, 'dark')
        self.switch('light')


if __name__ == '__main__':
    print('| Pair | Minimum | Light | Dark |')
    print('|---|---|---|---|')
    rows = {}
    for mode in ('light', 'dark'):
        app.T.use(mode)
        for what, fg, bg, minimum in pairs(app.T):
            rows.setdefault(what, [minimum]).append(contrast(fg, bg))
    for what, (minimum, light, dark) in rows.items():
        print('| %s | %g:1 | %.2f | %.2f |' % (what, minimum, light, dark))
    print('\n%d pairs per mode; all pass: %s' % (len(rows), all(r[1] >= r[0] and r[2] >= r[0] for r in rows.values())))
