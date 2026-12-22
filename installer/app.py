import contextlib, datetime, io, json, math, os, queue, re, shutil, subprocess, sys, threading, time, webbrowser
from pathlib import Path
try:
    import tkinter as tk
    from tkinter import messagebox, filedialog, simpledialog, font as tkfont
except ImportError:   # command-line mode does not need a window
    tk = None
from dataclasses import replace
import core, fpga, library, cartridge, cart_backups, online, plan, settings
import cart_game_saves, cart_replacement, cheat_packs
from settings import documents_folder


class Modal:
    """messagebox and filedialog, counting the native dialogs open (Modal.depth): a light or dark switch
    waits until they close, so nothing is rebuilt under a question that is still being asked."""
    depth = 0

    def __init__(self, module):
        self.module = module

    def __getattr__(self, name):
        value = getattr(self.module, name)
        if not callable(value):
            return value

        def call(*args, **kwargs):
            Modal.depth += 1
            try:
                return value(*args, **kwargs)
            finally:
                Modal.depth -= 1
        return call


if tk:
    messagebox, filedialog = Modal(messagebox), Modal(filedialog)

APP_NAME = 'Project Halcyon Installer'
# The one place the version lives. It matches the MCU image version halcyon-1.5.0 (mcu/sdkconfig.wifi.defaults).
# core.RELEASE is the MCU image it installs (installer/firmware/halcyon-1.5.0-mcu.bin).
APP_VERSION = '1.5.0'
PRODUCT = 'Project Halcyon ' + APP_VERSION
DOCS = 'https://github.com/callmemitch27/Project-Halcyon/blob/main/docs/recovery.md'
ASSETS = Path(getattr(sys, '_MEIPASS', Path(__file__).parent)) / 'assets'

# Kingfisher: the owner's design tokens (light and dark), used exactly. Teal is the only accent; flag,
# down and up are for status only; progress (orange) is for running work. fill, mid, flag, down, up and
# thumb are derived to pass the contrast pairs in tests/test_theme.py.
THEMES = {
    'light': dict(bg='#EAF3F4', surface='#F7FBFB', fill='#DDEBED', ink='#06151A', mid='#2A4249', dim='#4A6168',
                  rule='#BFD3D7', accent='#0B6F7C', on_accent='#FFFFFF', progress='#D9741C', track='#D3E3E6',
                  thumb='#F7FBFB', flag='#A65610', down='#B3261E', up='#1E7A55', sheet='#EAF3F4'),
    'dark': dict(bg='#06151A', surface='#0C2229', fill='#163038', ink='#FFFFFF', mid='#C9DCE0', dim='#8FB1B8',
                 rule='#1E3C45', accent='#35B6C4', on_accent='#06151A', progress='#FFA34D', track='#163038',
                 thumb='#2E4E57', flag='#FFA34D', down='#EF6B5E', up='#7FD1A8', sheet='#06151A'),
}
# One radius scale: cards and panels 22, pills (buttons, status, progress) fully round, small marks 6.
R_CARD, R_SMALL = 22, 6
THEME_POLL_MS = 2000   # how often the window checks the system's light or dark setting


def mix(a, b, t):
    """The colour t of the way from a to b (both '#rrggbb')."""
    a, b = [[int(c[i:i + 2], 16) for i in (1, 3, 5)] for c in (a, b)]
    return '#%02X%02X%02X' % tuple(round(x + (y - x) * t) for x, y in zip(a, b))


class Theme:
    """The colours in use, read whenever something is drawn: T.ink, T.accent and so on."""
    def __init__(self, mode='light'):
        self.use(mode)

    def use(self, mode):
        self.mode = mode
        self.__dict__.update(THEMES[mode])
        # Derived, never used for text: a softer teal for alternate cart segments and the pulsing step mark.
        self.accent_soft = mix(self.accent, self.surface, 0.5)

    def __getitem__(self, role):
        return getattr(self, role)

    @staticmethod
    def pressed(colour):
        """Buttons get darker (light mode) or lighter (dark mode) as they are hovered and pressed."""
        return mix(colour, T.ink, 0.22)

    @staticmethod
    def hover(colour):
        return mix(colour, T.ink, 0.1)


T = Theme()


def system_theme(root=None):
    """'light' or 'dark', as the system is set now (HALCYON_THEME=light|dark overrides it, for screenshots).
    Cheap enough to ask every couple of seconds: macOS and Windows answer in-process."""
    forced = os.environ.get('HALCYON_THEME', '').lower()
    if forced in THEMES:
        return forced
    try:
        if sys.platform == 'darwin':
            if root is not None:
                try:
                    return 'dark' if int(root.tk.call('::tk::unsupported::MacWindowStyle', 'isdark', root._w)) else 'light'
                except (tk.TclError, ValueError):
                    pass
            out = subprocess.run(['defaults', 'read', '-g', 'AppleInterfaceStyle'], capture_output=True, text=True,
                                 timeout=2).stdout
            return 'dark' if 'dark' in out.lower() else 'light'
        if sys.platform == 'win32':
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                                r'Software\Microsoft\Windows\CurrentVersion\Themes\Personalize') as key:
                return 'light' if winreg.QueryValueEx(key, 'AppsUseLightTheme')[0] else 'dark'
        if not shutil.which('gsettings'):
            return 'light'
        out = subprocess.run(['gsettings', 'get', 'org.gnome.desktop.interface', 'color-scheme'],
                             capture_output=True, text=True, timeout=2).stdout
        return 'dark' if 'prefer-dark' in out else 'light'
    except Exception:   # no setting to read (or no gsettings): light
        return 'light'

# Steps the core reports (core.emit), with a short label, what's happening in plain words,
# and a rough duration in minutes used for the progress bar and the time-left estimate.
STEPS = {
    'check': ('Check', 'Making sure your Chromatic is connected and the firmware files are intact.', 0.5),
    'backup': ('Back up', 'Saving a full copy of your MCU, so you can always go back. This is the longest step.', 6),
    'precopy': ('Safety copy', 'Saving a copy of what is on the MCU right now, just in case.', 6),
    'mcu': ('MCU app', 'Writing the Project Halcyon app to the MCU.', 1.5),
    'fpga_chromagic': ('FPGA prep', 'Putting the ChroMagic core in place so the FPGA can be written safely.', 2.5),
    'fpga_gg': ('Game Gear core', 'Writing the Game Gear core to the FPGA.', 2.5),
    'fpga_nes': ('NES core', 'Writing the NES core to the FPGA.', 2.5),
    'fpga_lynx': ('Atari Lynx core', 'Writing the Atari Lynx core to the FPGA.', 2.5),
    'fpga_gb': ('Game Boy core', 'Writing the Game Boy and Game Boy Color core to the FPGA.', 2.5),
    'table': ('Switch over', 'Switching the MCU over to the new firmware.', 0.3),
    'mcu_restore': ('Restore MCU', 'Putting your saved MCU flash back. This takes a few minutes.', 6),
    'confirm': ('Restart', 'Restarting your Chromatic and checking that it starts up.', 1),
    'lib_scan': ('Reading card', 'Looking at what\'s already on your SD card.', 0.5),
    'lib_copy': ('Copying games', 'Copying your games into the right folders.', 3),
    'art_match': ('Finding box art', 'Matching your games to box art.', 1),
    'art_write': ('Adding box art', 'Downloading box art and adding it to your card.', 3),
    'cheat_fetch': ('Finding cheats', 'Downloading the cheat lists for your games.', 0.5),
    'cheat_write': ('Adding cheats', 'Making a cheat pack for each game from your own copy and adding it to your card.', 2),
    'vid_write': ('Adding clips', 'Shrinking your clips to fit the screen and adding them to your card.', 5),
    'lib_remove': ('Removing games', 'Deleting the games you picked, with their box art and clips.', 1),
}
PLANS = {
    'install': ['check', 'backup', 'mcu', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb', 'table', 'confirm'],
    'uninstall': ['check', 'backup', 'fpga_chromagic', 'table', 'confirm'],
    'backup': ['check', 'backup'],
    'restore': ['check', 'precopy', 'fpga_chromagic', 'mcu_restore', 'confirm'],
    'games': ['lib_scan', 'lib_copy'],
    'covers': ['lib_scan', 'art_match', 'art_write'],
    'cheats': ['lib_scan', 'cheat_fetch', 'cheat_write'],
    'previews': ['lib_scan', 'vid_write'],
    'remove': ['lib_scan', 'lib_remove'],
}
TITLES = {'install': 'Installing', 'update': 'Updating', 'uninstall': 'Uninstalling', 'restore': 'Restoring',
          'backup': 'Backing up',
          'games': 'Adding games', 'covers': 'Getting box art', 'cheats': 'Getting cheats', 'previews': 'Adding clips',
          'remove': 'Removing games'}
LIBRARY = ('games', 'covers', 'cheats', 'previews', 'remove')
# The Update tab's running rows: which pick list row each written step belongs to.
STEP_ROW = {'check': 'backup', 'backup': 'backup', 'mcu': 'mcu', 'table': 'mcu', 'fpga_chromagic': 'gb',
            'fpga_gb': 'gb', 'fpga_gg': 'ggnes', 'fpga_nes': 'ggnes', 'fpga_lynx': 'lynx', 'confirm': 'confirm'}
CONFIRM_ROW = plan.Row('confirm', 'Restart and check', '', False, False)
# Who holds core.DEVICE_LOCK, in words, when another job asks for the Chromatic.
DEVICE_BUSY = {'inspect': 'The installer is still reading your Chromatic',
               'update': 'The Update tab is writing to your Chromatic',
               'backup': 'The installer is backing up your Chromatic',
               'uninstall': 'The installer is uninstalling Project Halcyon from your Chromatic',
               'restore': 'The installer is putting a backup back on your Chromatic',
               'recheck': 'The installer is checking that your Chromatic started up',
               'library': 'The Library tab is using your Chromatic',
               'cartridge': 'The Cartridge tab is using your Chromatic'}
# Another installer window or halcyon.py holds the Chromatic (core.PROCESS_LOCK): the Update tab's own read waits,
# and the actions refuse.
ELSEWHERE_NOTE = 'Another Project Halcyon installer or halcyon.py is using your Chromatic. It is read when that finishes.'
ELSEWHERE_BUSY = ('Another Project Halcyon installer or halcyon.py is using your Chromatic. Wait until it finishes, '
                  'then try again.')
RESTORE_MENU = 'More > Restore a backup… on the Update tab'
# Said before Restore starts, whichever way the backup was chosen.
RESTORE_KEEP_ON = 'Keep the Chromatic on and plugged in until it says Done.'
# How the library reaches the SD card: key, label, speed note.
ROUTES = [('folder', 'Card reader', 'Fastest. Take the SD card out of the Chromatic and put it in this computer.'),
          ('wifi', 'Wi-Fi', 'No cable needed. On the Chromatic, open Settings > Wi-Fi & USB > Wi-Fi.'),
          ('usb', 'USB (slow)', 'Very slow. Fine for a few covers, but not for games or clips.')]
# The Cartridge tab stays hidden until cartridge support is announced.
CARTRIDGE = os.environ.get('MAGIC_TRICK_CARTRIDGE') != '0'   # the Cartridge tab (0 hides it)
CART_OPS = ('cart_read', 'cart_write', 'cart_restore', 'cart_save_snapshot')
STEPS.update({
    'cart_connect': ('Connecting', 'Opening the cartridge in your Chromatic.', 0.2),
    'cart_read_rom': ('Reading ROM', 'Reading the full cartridge ROM from the Chromatic.', 1.8),
    'cart_read_save': ('Reading save', 'Reading the cartridge’s save memory.', 0.2),
    'cart_backup': ('Saving backup', 'Saving the cartridge backup on this computer.', 0.2),
    'cart_editor': ('Opening editor', 'Preparing the cartridge editor.', 0.1),
    'cart_check': ('Checking cart', 'Checking which ROM blocks match before writing.', 0.3),
    'cart_write': ('Writing ROM', 'Erasing or programming the ROM blocks that need to change.', 2),
    'cart_verify': ('Verifying ROM', 'Checking the changed ROM blocks against the expected checksums.', 0.2),
    'cart_write_save': ('Writing save', 'Writing the save data to the cartridge’s save memory.', 0.2),
    'cart_release': ('Closing connection', 'Ending the current transfer session with the Chromatic.', 0.2),
    'cart_read_sd': ('Reading SD save', 'Reading the game’s save files from the microSD card.', 0.2),
    'cart_check_sd': ('Checking SD save', 'Comparing the current SD card files with the save backup.', 0.2),
    'cart_clear_sd': ('Clearing SD save', 'Removing the backed-up save files so the new ROM starts fresh.', 0.2),
})
CART_WRITE_STEPS = ['cart_connect', 'cart_check', 'cart_write', 'cart_verify', 'cart_write_save', 'cart_release']
PLANS.update({'cart_read': ['cart_connect', 'cart_read_rom', 'cart_read_save', 'cart_release', 'cart_backup', 'cart_editor'],
              'cart_save_snapshot': ['cart_connect', 'cart_read_sd', 'cart_release', 'cart_backup', 'cart_editor'],
              'cart_write': CART_WRITE_STEPS, 'cart_restore': CART_WRITE_STEPS})
TITLES.update({'cart_read': 'Reading cart', 'cart_write': 'Writing cart', 'cart_restore': 'Restoring cart',
               'cart_save_snapshot': 'Backing up save'})
CART_ROUTES = [('wifi', 'Wi-Fi', 'Faster, no cable. Needs a Wi-Fi network (or the Chromatic\'s own hotspot).'),
               ('usb', 'USB', 'Plug in a USB cable. Slower; handy without Wi-Fi.')]


def mac_safe_pattern(pattern):
    """A file-type pattern the macOS picker can't crash on. The bundled Tk 8.6.16 turns each pattern into a file
    extension and aborts the whole app when macOS has no type for it, e.g. 'mcu-backup.bin' (issue #13). Keep '*'
    and '*.ext' with a one-part extension; anything else becomes '*.' + its last extension, or '*'."""
    ext = pattern.lstrip('*.')
    if not ext:
        return '*'
    if pattern.startswith('*.') and '.' not in ext and '*' not in ext:
        return pattern
    last = pattern.rsplit('.', 1)[-1] if '.' in pattern else ''
    return '*.' + last if last and '*' not in last else '*'


def _picker_text(options):
    """Older macOS file and folder pickers don't show their title, newer ones do: give macOS the text as the
    panel's message only, so it shows exactly once (otherwise the SD card picker that follows the games picker
    looks like the same one reopening, or the text appears twice)."""
    if sys.platform == 'darwin' and options.get('title'):
        options['message'] = options.pop('title')
    if sys.platform == 'darwin' and options.get('filetypes'):
        options['filetypes'] = [(name, ' '.join(mac_safe_pattern(p) for p in patterns.split()))
                                for name, patterns in options['filetypes']]
    return options


def ask_directory(**options):
    return filedialog.askdirectory(**_picker_text(options))


def work_area_height():
    """Windows: the desktop's height above the taskbar, in the same pixels Tk uses; None elsewhere."""
    if sys.platform != 'win32':
        return None
    try:
        import ctypes
        from ctypes import wintypes
        rect = wintypes.RECT()
        if ctypes.windll.user32.SystemParametersInfoW(0x0030, 0, ctypes.byref(rect), 0):   # SPI_GETWORKAREA
            return rect.bottom - rect.top
    except Exception:
        pass
    return None


# Kept where Magic Trick's installer puts them, so BACKUP HISTORY still lists backups made before Halcyon.
CART_BACKUPS = documents_folder() / 'Magic Trick' / 'Cartridge backups'


def ask_open_filenames(**options):
    return filedialog.askopenfilenames(**_picker_text(options))


def ask_open_filename(**options):
    return filedialog.askopenfilename(**_picker_text(options))


def on_click(widget, action):
    """Run action(event) on a left click the way a native button does: when the mouse button is released over
    the widget it was pressed on. Acting on the press let the rest of the click land on whatever the next
    screen drew in the same spot (BACK TO CARTRIDGE once picked the MAGIC TRICK CART mode under it)."""
    state = {'down': False}

    def press(event):
        state['down'] = True

    def release(event):
        down, state['down'] = state['down'], False
        if down and 0 <= event.x < widget.winfo_width() and 0 <= event.y < widget.winfo_height():
            return action(event)

    widget.bind('<ButtonPress-1>', press, add='+')
    widget.bind('<ButtonRelease-1>', release, add='+')


def rounded_points(x0, y0, x1, y1, r):
    """Points for a smoothed canvas polygon that draws a rectangle with round corners of radius r."""
    r = max(0, min(r, (x1 - x0) / 2, (y1 - y0) / 2))
    return [x0 + r, y0, x0 + r, y0, x1 - r, y0, x1 - r, y0, x1, y0, x1, y0 + r, x1, y0 + r, x1, y1 - r,
            x1, y1 - r, x1, y1, x1 - r, y1, x1 - r, y1, x0 + r, y1, x0 + r, y1, x0, y1, x0, y1 - r,
            x0, y1 - r, x0, y0 + r, x0, y0 + r, x0, y0]


def rounded(canvas, x0, y0, x1, y1, r, fill, outline='', width=1, **kw):
    return canvas.create_polygon(rounded_points(x0, y0, x1, y1, r), smooth=True, fill=fill, outline=outline,
                                 width=width, **kw)


class Card(tk.Frame if tk else object):
    """A rounded panel (radius R_CARD). Its content goes in self.body, which sets the card's size like any
    frame; the rounded shape is drawn on a canvas placed underneath it."""
    def __init__(self, master, fill=None, outline=None, line=1, pad=(20, 16)):
        super().__init__(master, bg=master.cget('bg'))
        self.fill, self.outline, self.line = fill or T.surface, outline or T.rule, line
        self.shape = tk.Canvas(self, bg=master.cget('bg'), highlightthickness=0, borderwidth=0, width=1, height=1)
        self.shape.place(x=0, y=0, relwidth=1, relheight=1)
        self.shape.bind('<Configure>', lambda e: self.draw())
        # The padding keeps the body's square corners inside the round ones (radius 22).
        self.body = tk.Frame(self, bg=self.fill)
        self.body.pack(fill='both', expand=True, padx=pad[0], pady=pad[1])

    def draw(self):
        self.shape.delete('all')
        w, h, i = self.shape.winfo_width(), self.shape.winfo_height(), self.line / 2
        rounded(self.shape, i, i, w - i, h - i, R_CARD, self.fill, self.outline, self.line)

    def set_outline(self, outline, line=1):
        self.outline, self.line = outline, line
        self.draw()


class Pill(tk.Canvas if tk else object):
    """The status in the header: a few words in a rounded outline, coloured by what is going on."""
    def __init__(self, master, font):
        super().__init__(master, bg=master.cget('bg'), highlightthickness=0, borderwidth=0, width=1, height=1)
        self.font = tkfont.Font(root=master, font=font)

    def set(self, role, text):
        self.delete('all')
        w, h = self.font.measure(text) + 34, self.font.metrics('linespace') + 14
        self.configure(width=w, height=h)
        rounded(self, 0.5, 0.5, w - 0.5, h - 0.5, h / 2, T.surface, T.rule)
        self.create_text(w / 2, h / 2, text=text, font=self.font, fill=T[role])


class PixelButton(tk.Canvas if tk else object):
    """A flat button that looks the same on every platform (native buttons ignore colours on macOS).
    Flat, radius 8, with no lip; hover and press shift its colour. It acts when the mouse button is released over
    it (on_click), or on Return/space when focused. The name is historical: Magic Trick's pixel-font button."""
    KINDS = {   # theme roles: fill, text, outline
        'primary': ('accent', 'on_accent', None),
        'secondary': ('surface', 'ink', 'rule'),
        'danger': ('down', 'on_accent', None),
        'quiet': (None, 'accent', None),   # text only, for small inline actions
    }
    RADIUS = 8

    def __init__(self, master, text, command, font, kind='primary', **kw):
        self.kind, self.text, self.font = kind, text, tkfont.Font(root=master, font=font)
        pad_x, pad_y = (4, 2) if kind == 'quiet' else (20, 8)
        self.w = self.font.measure(text) + 2 * pad_x
        self.h = self.font.metrics('linespace') + 2 * pad_y
        super().__init__(master, width=self.w, height=self.h, bg=master.cget('bg'), highlightthickness=0,
                         borderwidth=0, cursor='hand2', takefocus=1, **kw)
        self.command, self.enabled, self.hovered, self.focused, self.pressed = command, True, False, False, False
        # The pressed look first: on_click's release may replace the whole screen.
        self.bind('<ButtonPress-1>', lambda e: self.set_pressed(True), add='+')
        self.bind('<ButtonRelease-1>', lambda e: self.set_pressed(False), add='+')
        on_click(self, lambda e: self.invoke())
        self.bind('<Return>', lambda e: self.invoke())
        self.bind('<space>', lambda e: self.invoke())
        self.bind('<Enter>', lambda e: self.set_hover(True))
        self.bind('<Leave>', lambda e: self.set_hover(False))
        self.bind('<FocusIn>', lambda e: self.set_focus(True))
        self.bind('<FocusOut>', lambda e: self.set_focus(False))
        self.draw()

    def draw(self):
        self.delete('all')
        w, h = self.w, self.h
        fill_role, text_role, outline_role = self.KINDS[self.kind]
        pressed = self.pressed and self.enabled
        if self.kind == 'quiet':
            colour = (T.ink if self.hovered or pressed else T.accent) if self.enabled else T.dim
            self.create_text(w / 2, h / 2 + (1 if pressed else 0), text=self.text, font=self.font, fill=colour)
            return
        base = T[fill_role] if self.enabled else T.fill
        face = T.pressed(base) if pressed else (T.hover(base) if self.hovered else base)
        outline, line = (T[outline_role] if outline_role and self.enabled else ''), 1
        if self.focused and self.enabled:
            outline, line = T.ink, 2
        i = line / 2 if outline else 0
        rounded(self, i, i, w - i, h - i, self.RADIUS, face, outline, line)
        self.create_text(w / 2, h / 2, text=self.text, font=self.font,
                         fill=T[text_role] if self.enabled else T.dim)

    def set_pressed(self, on):
        self.pressed = on
        if self.winfo_exists():
            self.draw()

    def set_hover(self, on):
        self.hovered = on and self.enabled
        if not on:
            self.pressed = False   # dragged off: releasing now does nothing, so stop looking pressed
        self.draw()

    def set_focus(self, on):
        self.focused = on
        self.draw()

    def invoke(self):
        if self.enabled:
            self.command()

    def set_text(self, text):
        if text != self.text:
            self.text = text
            self.w = self.font.measure(text) + 2 * (4 if self.kind == 'quiet' else 20)
            self.configure(width=self.w)
            self.draw()

    def set_enabled(self, enabled):
        self.enabled = enabled
        if not enabled:
            self.hovered = self.pressed = False
        self.configure(cursor='hand2' if enabled else 'arrow')
        self.draw()


def _default_font(master, font=None):
    """A Font for master from a font description, or Tk's default font."""
    return tkfont.Font(root=master, font=font or 'TkDefaultFont')


class Segmented(tk.Canvas if tk else object):
    """A row of options of which one is picked, drawn flat: the picked one is ink on a bg-inverted pill
    (the mockup's look), the rest are mid text on the surface. options is [(key, label)]; command(key)."""
    def __init__(self, master, options, value, command, font=None):
        self.options, self.value, self.command = list(options), value, command
        self.font = _default_font(master, font)
        self.pad_x, self.pad_y = 16, 7
        self.widths = [self.font.measure(label) + 2 * self.pad_x for _, label in self.options]
        self.w, self.h = sum(self.widths) + 4, self.font.metrics('linespace') + 2 * self.pad_y + 4
        super().__init__(master, width=self.w, height=self.h, bg=master.cget('bg'), highlightthickness=0,
                         borderwidth=0, cursor='hand2')
        on_click(self, self.pick)
        self.draw()

    def pick(self, event):
        x = 2
        for (key, _), width in zip(self.options, self.widths):
            if x <= event.x < x + width:
                self.set(key)
                self.command(key)
                return
            x += width

    def set(self, value):
        self.value = value
        self.draw()

    def draw(self):
        self.delete('all')
        self.configure(bg=self.master.cget('bg'))
        rounded(self, 0.5, 0.5, self.w - 0.5, self.h - 0.5, 8, T.surface, T.rule)
        x = 2
        for (key, label), width in zip(self.options, self.widths):
            on = key == self.value
            if on:
                rounded(self, x, 2, x + width, self.h - 2, 6, T.ink, tags='selected')
            self.create_text(x + width / 2, self.h / 2, text=label, font=self.font, fill=T.bg if on else T.mid)
            x += width


class Tabs(tk.Canvas if tk else object):
    """Flat tabs: the current one is ink with an accent underline, the others dim. While enabled is False
    (a run is going) every tab is greyed and clicks do nothing. command(name) runs on a click."""
    def __init__(self, master, names, current, command, enabled=True, font=None):
        self.names, self.current, self.command, self.enabled = list(names), current, command, enabled
        self.font = _default_font(master, font)
        self.gap = 28
        self.widths = [self.font.measure(n) for n in self.names]
        self.w = sum(self.widths) + self.gap * (len(self.names) - 1) + 8
        self.h = self.font.metrics('linespace') + 16
        super().__init__(master, width=self.w, height=self.h, bg=master.cget('bg'), highlightthickness=0,
                         borderwidth=0, cursor='hand2' if enabled else 'arrow')
        on_click(self, self.pick)
        self.draw()

    def spans(self):
        x = 4
        for name, width in zip(self.names, self.widths):
            yield name, x, x + width
            x += width + self.gap

    def pick(self, event):
        if not self.enabled:
            return
        for name, x0, x1 in self.spans():
            if x0 - self.gap / 2 <= event.x < x1 + self.gap / 2:
                self.current = name
                self.draw()
                self.command(name)
                return

    def set(self, current):
        self.current = current
        self.draw()

    def set_enabled(self, enabled):
        self.enabled = enabled
        self.configure(cursor='hand2' if enabled else 'arrow')
        self.draw()

    def draw(self):
        self.delete('all')
        self.configure(bg=self.master.cget('bg'))
        self.create_line(0, self.h - 1, self.w, self.h - 1, fill=T.rule)
        for name, x0, x1 in self.spans():
            on = name == self.current
            colour = T.dim if not self.enabled else (T.ink if on else T.mid)
            self.create_text((x0 + x1) / 2, (self.h - 3) / 2, text=name, font=self.font, fill=colour)
            if on:
                self.create_rectangle(x0, self.h - 3, x1, self.h, fill=T.dim if not self.enabled else T.accent,
                                      outline='', tags='underline')


class TickRow(tk.Canvas if tk else object):
    """One row of the Update pick list, from a plan.Row: the box (a tick, a lock when the row can't be
    changed, or empty), the label, the status in the mono font at the right and the warning under the label.
    A locked row shows its reason after the label. Clicking an unlocked row calls command(row.key).
    set_progress shows a bar in the progress colour, with its status text in the text-safe flag colour."""
    BOX = 18

    def __init__(self, app, master, row, command):
        self.row, self.command = row, command
        self.ticked, self.locked = row.ticked, row.locked
        self.f_label, self.f_small, self.f_mono = [_default_font(master, f) for f in (app.f_body, app.f_small, app.f_mono)]
        self.progress, self.progress_text = None, ''
        self.gap = 12
        self.h = max(self.BOX, self.f_label.metrics('linespace')) + 2 * self.gap
        if row.warning:
            self.h += self.f_small.metrics('linespace') + 2
        super().__init__(master, bg=master.cget('bg'), highlightthickness=0, borderwidth=0, width=1, height=self.h,
                         cursor='arrow' if self.locked else 'hand2')
        self.bind('<Configure>', lambda e: self.draw())
        on_click(self, lambda e: self.toggle())

    def toggle(self):
        if not self.locked and self.progress is None:
            self.command(self.row.key)

    def set_ticked(self, on):
        self.ticked = on
        self.draw()

    def set_row(self, row):
        """Show another plan.Row in this row (the running rows change status as the work goes on)."""
        if row != self.row:
            self.row, self.ticked, self.locked = row, row.ticked, row.locked
            self.draw()

    def set_progress(self, fraction, text=''):
        """fraction 0..1 shows the bar; None goes back to the plain row."""
        self.progress, self.progress_text = fraction, text
        self.configure(cursor='arrow' if self.locked or fraction is not None else 'hand2')
        self.draw()

    def draw(self):
        self.delete('all')
        self.configure(bg=self.master.cget('bg'))
        w = max(self.winfo_width(), 1)
        top = self.gap
        mid_y = top + max(self.BOX, self.f_label.metrics('linespace')) / 2
        self.draw_box(0, mid_y - self.BOX / 2)
        x = self.BOX + 14
        label = self.create_text(x, mid_y, text=self.row.label, font=self.f_label, fill=T.ink, anchor='w', tags='label')
        if self.locked and self.row.reason:
            self.create_text(self.bbox(label)[2] + 8, mid_y, text='· ' + self.row.reason, font=self.f_small,
                             fill=T.dim, anchor='w', tags='reason')
        running = self.progress is not None
        status = self.progress_text if running else self.row.status
        if status:
            self.create_text(w, mid_y, text=status, font=self.f_mono, fill=T.flag if running else T.dim,
                             anchor='e', tags='status')
        if running:
            bar_w = max(w - x, 1)
            y = mid_y + self.f_label.metrics('linespace') / 2 + 4
            rounded(self, x, y, x + bar_w, y + 4, 2, T.track, T.dim, tags='track')
            if self.progress > 0:
                rounded(self, x, y, x + max(4, bar_w * min(self.progress, 1)), y + 4, 2, T.progress, tags='bar')
        elif self.row.warning:
            self.create_text(x, mid_y + self.f_label.metrics('linespace') / 2 + 4, text=self.row.warning,
                             font=self.f_small, fill=T.flag, anchor='nw', tags='warning')

    def draw_box(self, x, y):
        s = self.BOX
        if self.locked:   # a padlock: the row is part of the write and can't be unticked
            self.create_rectangle(x + 3, y + 8, x + s - 3, y + s - 2, fill=T.dim, outline='', tags='lock')
            self.create_arc(x + 5, y + 2, x + s - 5, y + 14, start=0, extent=180, style='arc', outline=T.dim,
                            width=2, tags='lock')
        elif self.ticked:
            rounded(self, x, y, x + s, y + s, 4, T.accent, tags='tick')
            self.create_line(x + s * 0.26, y + s * 0.52, x + s * 0.43, y + s * 0.7, x + s * 0.76, y + s * 0.3,
                             fill=T.on_accent, width=2.2, capstyle='round', joinstyle='round', tags='tick')
        else:
            rounded(self, x + 1, y + 1, x + s - 1, y + s - 1, 4, '', T.dim, 2, tags='empty')


class Indicator(tk.Canvas if tk else object):
    """The round (radio) or square (check) mark in front of an option."""
    def __init__(self, master, kind='radio', size=18):
        super().__init__(master, width=size, height=size, bg=master.cget('bg'), highlightthickness=0, borderwidth=0)
        self.kind, self.size, self.on = kind, size, False
        self.draw()

    def set(self, on):
        self.on = on
        self.configure(bg=self.master.cget('bg'))
        self.draw()

    def draw(self):
        self.delete('all')
        s = self.size
        if self.kind == 'radio':
            self.create_oval(1, 1, s - 1, s - 1, outline=T.accent if self.on else T.dim, width=2)
            if self.on:
                self.create_oval(5, 5, s - 5, s - 5, fill=T.accent, outline='')
        elif self.on:
            rounded(self, 0, 0, s, s, R_SMALL, T.accent)
            self.create_line(s * 0.26, s * 0.52, s * 0.43, s * 0.7, s * 0.76, s * 0.3, fill=T.on_accent,
                             width=2.2, capstyle='round', joinstyle='round')
        else:
            rounded(self, 1, 1, s - 1, s - 1, R_SMALL, self.master.cget('bg'), T.dim, 2)


class ScrollBar(tk.Canvas if tk else object):
    """A slim scroll bar in the theme's track and thumb colours (native ones ignore colours on macOS).
    Works like tk.Scrollbar for the widget it scrolls: pass that widget's yview (or xview) as command, and
    use this bar's set as the widget's yscrollcommand (or xscrollcommand)."""
    def __init__(self, master, command, orient='vertical', size=10):
        self.vertical = orient == 'vertical'
        super().__init__(master, bg=master.cget('bg'), highlightthickness=0, borderwidth=0,
                         **({'width': size, 'height': 1} if self.vertical else {'width': 1, 'height': size}))
        self.command, self.lo, self.hi, self.grab = command, 0.0, 1.0, None
        self.bind('<Configure>', lambda e: self.draw())
        self.bind('<ButtonPress-1>', self.press)
        self.bind('<B1-Motion>', self.drag)
        self.bind('<ButtonRelease-1>', lambda e: setattr(self, 'grab', None))

    def set(self, lo, hi):
        self.lo, self.hi = float(lo), float(hi)
        self.draw()

    def get(self):
        return self.lo, self.hi

    def length(self):
        return max(1, self.winfo_height() if self.vertical else self.winfo_width())

    def draw(self):
        self.delete('all')
        w, h = self.winfo_width(), self.winfo_height()
        r = min(w, h) / 2
        rounded(self, 0, 0, w, h, r, T.track)
        n = self.length()
        a = self.lo * n
        b = min(n, max(self.hi * n, a + 2 * r + 8))
        if self.vertical:
            rounded(self, 1, a + 1, w - 1, b - 1, r - 1, T.thumb, T.dim)
        else:
            rounded(self, a + 1, 1, b - 1, h - 1, r - 1, T.thumb, T.dim)

    def press(self, event):
        at = (event.y if self.vertical else event.x) / self.length()
        if self.lo <= at <= self.hi:
            self.grab = at - self.lo
        else:
            self.command('scroll', -1 if at < self.lo else 1, 'pages')

    def drag(self, event):
        if self.grab is not None:
            at = (event.y if self.vertical else event.x) / self.length()
            self.command('moveto', max(0.0, at - self.grab))


class CheckRow(tk.Frame if tk else object):
    """A checkbox and its sentence; clicking either toggles it."""
    def __init__(self, app, master, text, command, wrap=760, font=None):
        super().__init__(master, bg=master.cget('bg'), cursor='hand2')
        self.mark = Indicator(self, 'check'); self.mark.pack(side='left', anchor='n', pady=(1, 0))
        self.text = app.label(self, text, font or app.f_body_strong, T.ink, wrap=wrap)
        self.text.pack(side='left', padx=(10, 0))
        for w in (self, self.mark, self.text):
            on_click(w, lambda e: command())

    def set(self, on, text=None):
        self.mark.set(on)
        if text is not None:
            self.text.configure(text=text)


class App:
    def __init__(self, demo=None):
        """demo: a plan.Device to show instead of reading a real Chromatic (--demo); Update then pretends."""
        self.root = tk.Tk()
        self.root.title(APP_NAME)
        self.root.geometry('920x720'); self.root.minsize(840, 660)
        T.use(system_theme(self.root))
        self.root.configure(bg=T.bg)
        try:
            self.icon = tk.PhotoImage(file=str(ASSETS / 'halcyon-icon.png'))
            self.root.iconphoto(True, self.icon)
        except tk.TclError:
            self.icon = None
        # The system's own interface font everywhere (Segoe UI on Windows, the system font on macOS and Linux).
        families = set(tkfont.families(self.root))
        if sys.platform == 'win32' and 'Segoe UI' in families:
            body = 'Segoe UI'
        else:
            body = tkfont.nametofont('TkDefaultFont').actual('family')
        mono = 'Menlo' if sys.platform == 'darwin' else ('Consolas' if sys.platform == 'win32' else 'DejaVu Sans Mono')
        self.f_display = (body, 24, 'bold')
        self.f_hero = (body, 34, 'bold')
        self.f_title = (body, 15, 'bold')
        self.f_title_small = (body, 13, 'bold')
        self.f_eyebrow = (body, 10, 'bold')
        self.f_button = (body, 13, 'bold')
        self.f_body = (body, 13)
        self.f_body_strong = (body, 13, 'bold')
        self.f_body_big = (body, 15)
        self.f_small = (body, 12)
        self.f_small_strong = (body, 12, 'bold')
        self.f_tiny = (body, 11)
        self.f_mono = (mono, 11)
        self.events = queue.Queue(); self.busy = False; self.history = []
        self.operation = None; self.folder = None; self.tick = 0
        self.cart = None   # the cart read in the Cartridge tab
        self.mode = None
        self.status = ('flag', 'Looking for your Chromatic')
        # The Update tab: what the Chromatic has (plan.Device, from inspect_device) and the user's ticks.
        self.demo, self.demo_root = demo, None
        if demo is not None:
            import tempfile
            self.demo_root = Path(tempfile.mkdtemp())
        self.consent = demo is not None or settings.consented(APP_VERSION)
        self.device, self.choice, self.read_port, self.read_error, self.reading = None, plan.Choice(), None, None, False
        self.elsewhere = None   # ELSEWHERE_NOTE while another process holds the Chromatic
        self.unknown_firmware = False   # the last run was refused with core.UnknownFirmware
        self.ports, self.row_widgets, self.update_plan, self.tab = [], {}, None, 'Update'
        self.device_wait = None   # a Library or Cartridge job waiting for the device
        self.card_root = self.counts_cache = None   # the card reader's card, and what is on it
        self.has_next = core.bundled('fpga_gb_next')
        self.firmware_using = self.firmware_newer = self.firmware_waiting = None   # online.py
        self.checking_firmware, self.drawn = False, None
        core.EVENT_HOOK = lambda kind, data: self.events.put(('event', (kind, data)))

        self.build_chrome()
        self.show_update()
        self.root.protocol('WM_DELETE_WINDOW', self.close)
        self.root.after(100, self.poll)
        self.root.after(200, self.animate)
        self.root.after(250, self.animate_smooth)
        self.root.after(THEME_POLL_MS, self.watch_theme)

    def build_chrome(self):
        """Everything around the screen: header, footer and the scrolling area the screens are drawn in."""
        self.build_header()
        self.build_footer()   # packed before the screen so a short window squeezes the screen, not the footer
        self.build_scroller()

    # ---------- light and dark ----------
    def watch_theme(self):
        """Follow the system's light or dark setting while the window is open. A switch waits while a dialog
        is open, then the window is drawn again from the tokens."""
        try:
            if not self.root.winfo_exists():
                return   # the window is gone (T is shared, so a closed window must not change it)
        except tk.TclError:
            return
        try:
            mode = system_theme(self.root)
            if mode != T.mode and self.can_repaint():
                self.apply_theme(mode)
        finally:
            self.root.after(THEME_POLL_MS, self.watch_theme)

    def can_repaint(self):
        if Modal.depth or self.root.grab_current() is not None:
            return False
        return not any(isinstance(w, tk.Toplevel) for w in self.root.winfo_children())

    def apply_theme(self, mode):
        T.use(mode)
        self.root.configure(bg=T.bg)
        for child in self.root.winfo_children():
            child.destroy()
        self.scroller_asks = self.screen_layout = None
        self.build_chrome()
        self.redraw()

    def redraw(self):
        """Draw the current screen again (after a light or dark switch); what it shows is kept."""
        screens = {'library': self.show_library, 'cartridge': self.show_cartridge,
                   'running': lambda: self.show_running(again=True), 'finished': self.show_result}
        screens.get(self.mode, self.show_update)()

    # ---------- shared pieces ----------
    def label(self, master, text='', font=None, fg=None, bg=None, wrap=0, **kw):
        return tk.Label(master, text=text, font=font or self.f_body, fg=fg or T.ink, bg=bg or master['bg'],
                        wraplength=wrap, justify='left', anchor='w', **kw)

    def button(self, master, text, command, kind='secondary'):
        return PixelButton(master, text, command, self.f_button, kind)

    def link(self, master, text, command, fg=None, font=None, hover=None):
        fg, hover = fg or T.mid, hover or T.accent
        link = self.label(master, text, font or self.f_small, fg, cursor='hand2')
        link.command = command
        on_click(link, lambda e: command())
        link.bind('<Enter>', lambda e: link.configure(fg=hover))
        link.bind('<Leave>', lambda e: link.configure(fg=fg))
        return link

    def card(self, master, outline=None, line=1, pad=(20, 16), **pack):
        """A rounded card; returns the frame to put things in."""
        card = Card(master, outline=outline, line=line, pad=pad)
        card.pack(**({'fill': 'x', 'pady': 5} | pack))
        return card.body

    def ruled_row(self, master, title, note, buttons):
        """One row of a tab after a rule: the title and a dim note on the left, buttons [(text, command, kind)]
        on the right. Returns the frame of the words; its note_line takes a link after the note."""
        self.rule(master)
        row = tk.Frame(master, bg=master['bg']); row.pack(fill='x', pady=12)
        side = tk.Frame(row, bg=row['bg']); side.pack(side='right', padx=(16, 0))
        for text, command, kind in buttons:
            self.button(side, text, command, kind).pack(side='left', padx=(8, 0))
        words = tk.Frame(row, bg=row['bg']); words.pack(side='left', fill='x', expand=True)
        self.label(words, title, self.f_body, T.ink).pack(anchor='w')
        words.note_line = tk.Frame(words, bg=row['bg']); words.note_line.pack(anchor='w', pady=(2, 0))
        if note:
            self.label(words.note_line, note, self.f_small, T.dim, wrap=560).pack(side='left')
        return words

    def notice(self, master, text, role=None, title=None, wrap=780):
        """A note in a card: a warning (role 'flag': outlined and titled in the warning colour) or information."""
        inner = self.card(master, T[role] if role else None, 2 if role else 1, pad=(20, 14))
        if title:
            self.label(inner, title, self.f_title_small, T[role] if role else T.ink).pack(anchor='w')
        self.label(inner, text, self.f_body, T.ink if title else T.mid, wrap=wrap).pack(anchor='w', pady=(4 if title else 0, 0))
        return inner

    def screen_title(self, title, back=None, subtitle=None, extra=()):
        """The heading row of a screen: title (and subtitle) on the left, Back and other buttons on the right."""
        top = tk.Frame(self.screen, bg=T.bg); top.pack(fill='x', pady=(6, 4))
        words = tk.Frame(top, bg=T.bg); words.pack(side='left', fill='x', expand=True)
        heading = self.label(words, title, self.f_display, T.ink); heading.pack(anchor='w')
        if subtitle:
            self.label(words, subtitle, self.f_body_big, T.mid, wrap=640).pack(anchor='w', pady=(4, 0))
        if back:
            self.button(top, '← Back', back).pack(side='right', anchor='n', pady=(4, 0))
        for text, command in extra:
            self.button(top, text, command).pack(side='right', anchor='n', pady=(4, 0), padx=(0, 8))
        return heading

    def set_status(self, role, text):
        """The pill in the header: a few words about what is going on, coloured by state (a theme role:
        'up' ready or done, 'flag' needs you, 'down' stopped, 'accent' working, 'mid' just the screen's name)."""
        self.status = (role, text)
        self.status_pill.set(role, text)

    def build_header(self):
        bar = tk.Frame(self.root, bg=T.bg)
        bar.pack(fill='x', padx=28, pady=(20, 0))
        try:
            self.logo = tk.PhotoImage(file=str(ASSETS / 'halcyon-mark.png'))
            tk.Label(bar, image=self.logo, bg=T.bg).pack(side='left', padx=(0, 14))
        except tk.TclError:
            self.logo = None
        names = ['Update', 'Library'] + (['Cartridge'] if CARTRIDGE else [])
        self.tabs = Tabs(bar, names, self.tab, self.switch_tab, enabled=not self.busy, font=self.f_body)
        self.tabs.pack(side='left')
        self.status_pill = Pill(bar, self.f_small_strong)
        self.status_pill.pack(side='right')
        self.set_status(*self.status)
        tk.Frame(self.root, bg=T.rule, height=1).pack(fill='x', padx=28, pady=(16, 0))

    def build_footer(self):
        bar = tk.Frame(self.root, bg=T.bg); bar.pack(fill='x', side='bottom', padx=28, pady=(8, 14))
        self.link(bar, 'Installation & recovery', lambda: webbrowser.open(DOCS)).pack(side='left')
        self.link(bar, 'Copy log', self.copy_log).pack(side='right')
        tk.Frame(self.root, bg=T.rule, height=1).pack(fill='x', side='bottom', padx=28)

    def build_scroller(self):
        """self.screen sits in a canvas that scrolls when the window is shorter than the screen's content.
        The canvas asks for the content's size, so fit_window still grows the window to fit; when the
        window is taller, the screen is stretched to fill it, as before (logs and lists expand)."""
        holder = tk.Frame(self.root, bg=T.bg)
        holder.pack(fill='both', expand=True, padx=28, pady=(10, 0))
        self.scroller = tk.Canvas(holder, bg=T.bg, highlightthickness=0, borderwidth=0, yscrollincrement=16)
        self.scroll_bar = ScrollBar(holder, self.scroller.yview)
        self.scroller.configure(yscrollcommand=self.scroll_bar.set)
        self.scroller.pack(side='left', fill='both', expand=True)
        self.screen = tk.Frame(self.scroller, bg=T.bg)
        self.screen_item = self.scroller.create_window(0, 0, window=self.screen, anchor='nw')
        self.scroll_shown = False
        self.screen.bind('<Configure>', lambda e: self.layout_screen())
        self.scroller.bind('<Configure>', lambda e: self.layout_screen())
        if not getattr(self, 'wheel_bound', False):   # once: the scroller is built again after a theme switch
            self.wheel_bound = True
            self.root.bind_all('<MouseWheel>', self.wheel, add='+')
            self.root.bind_all('<Button-4>', self.wheel, add='+')   # Linux (X11) wheel
            self.root.bind_all('<Button-5>', self.wheel, add='+')

    def layout_screen(self):
        need_w, need_h = self.screen.winfo_reqwidth(), self.screen.winfo_reqheight()
        if getattr(self, 'scroller_asks', None) != (need_w, need_h):
            self.scroller_asks = (need_w, need_h)
            self.scroller.configure(width=need_w, height=need_h)
        view_w, view_h = self.scroller.winfo_width(), self.scroller.winfo_height()
        if view_w <= 1:   # not drawn yet
            return
        state = (need_w, need_h, view_w, view_h)
        if state == getattr(self, 'screen_layout', None):
            return
        self.screen_layout = state
        self.scroller.itemconfigure(self.screen_item, width=view_w, height=max(need_h, view_h))
        self.scroller.configure(scrollregion=(0, 0, view_w, max(need_h, view_h)))
        overflow = need_h > view_h + 1
        if overflow != self.scroll_shown:
            self.scroll_shown = overflow
            if overflow:
                self.scroll_bar.pack(side='right', fill='y', padx=(6, 0), before=self.scroller)
            else:
                self.scroll_bar.pack_forget()
                self.scroller.yview_moveto(0)

    def wheel(self, event):
        """Scroll the screen with the mouse wheel or trackpad, unless the pointer is over something that
        scrolls by itself (a log or list) or in another window."""
        if not self.scroll_shown:
            return
        widget = event.widget
        if not isinstance(widget, tk.Misc) or widget.winfo_toplevel() is not self.root:
            return
        if widget.winfo_class() in ('Text', 'Listbox', 'Entry', 'Treeview'):
            return
        if getattr(event, 'num', None) in (4, 5):
            step = -3 if event.num == 4 else 3
        elif sys.platform == 'darwin':   # small deltas, several per notch or trackpad swipe
            step = -event.delta
        else:   # Windows: 120 per notch
            step = -3 * (event.delta // 120 or (1 if event.delta > 0 else -1))
        self.scroller.yview_scroll(step, 'units')

    def clear(self):
        for child in self.screen.winfo_children():
            child.destroy()
        self.scroller.yview_moveto(0)

    # ---------- the Update tab ----------
    def set_tab(self, name):
        """Underline the tab of the screen being shown; tabs are greyed while a job runs."""
        self.tab = name
        if self.tabs.winfo_exists():
            self.tabs.set(name)
            self.tabs.set_enabled(not self.busy)

    def switch_tab(self, name):
        if not self.busy:
            {'Update': self.show_update, 'Library': self.show_library, 'Cartridge': self.show_cartridge}[name]()

    def show_update(self):
        """The Update tab: the device line, the pick list from plan.make_plan, and Update. Until the beta
        notice is accepted (once per major version), the notice shows in place of the list."""
        if self.busy:
            return
        self.clear(); self.mode = 'update'; self.set_tab('Update')
        self.row_widgets = {}
        if self.consent:
            self.label(self.screen, 'Chromatic', self.f_display, T.ink).pack(anchor='w', pady=(6, 0))
            self.device_line = self.label(self.screen, '', self.f_small, T.dim)
            self.device_line.pack(anchor='w', pady=(2, 12))
            self.update_body = tk.Frame(self.screen, bg=T.bg); self.update_body.pack(fill='x')
            self.draw_update()
        else:
            self.show_notice()
        self.refresh_device()
        self.fit_window()

    def show_notice(self):
        warning = self.notice(self.screen, 'Installing rewrites your Chromatic\'s MCU and FPGA firmware. Project '
                              'Halcyon isn\'t made or supported by ModRetro, and installing it may void your warranty. '
                              'Read "Installation & recovery" first, and keep your backups somewhere safe (not a '
                              'cloud folder).', 'flag', 'Beta firmware, installed at your own risk', wrap=800)
        if sys.platform == 'win32':
            self.label(warning, 'Windows: before your first install, install ModRetro\'s Chromatic Firmware Updater, '
                       'run its USB driver setup once, then close it completely.', self.f_body, T.mid,
                       wrap=780).pack(anchor='w', pady=(6, 0))
        self.consent_ticked = False
        self.check = CheckRow(self, warning, 'I\'ve backed up my SD card and I accept the risk',
                              self.toggle_consent, font=self.f_body_strong)
        self.check.pack(anchor='w', pady=(12, 0))
        row = tk.Frame(self.screen, bg=T.bg); row.pack(fill='x', pady=(14, 0))
        self.continue_button = self.button(row, 'Continue', self.accept_consent, 'primary')
        self.continue_button.pack(side='right')
        self.continue_button.set_enabled(False)

    def toggle_consent(self):
        self.consent_ticked = not self.consent_ticked
        self.check.set(self.consent_ticked)
        self.continue_button.set_enabled(self.consent_ticked)

    def accept_consent(self):
        if not self.consent_ticked:
            return
        try:
            settings.accept(APP_VERSION)
        except OSError:
            pass   # can't be remembered: asked again next time, but this session goes on
        self.consent = True
        self.show_update()

    def needs_consent(self):
        """Uninstall and Restore also need the beta notice accepted. True (after saying so) if it isn't."""
        if not self.consent:
            messagebox.showinfo('Before you start', 'Read the beta notice on the Update tab and accept it first.')
        return not self.consent

    def current_plan(self):
        return plan.make_plan(self.device, self.choice)

    def gb_value(self):
        """The Game Boy core the switch shows: the user's pick, else the installed one, else Standard."""
        return self.choice.gb or ('experimental' if plan.installed_gb(self.device) == 'experimental' else 'standard')

    @staticmethod
    def describe(device):
        """The line under the title: 'On Halcyon 1.2.0 · Game Boy core Standard · backup from 14 Dec'."""
        mcu = (device.running or {}).get('mcu', '')
        if device.layout == 'stock':
            parts = ['On ModRetro firmware']
        else:
            parts = ['On Halcyon ' + mcu.removeprefix('vhalcyon-') if mcu.startswith('vhalcyon-') else
                     'On MCU ' + mcu.removeprefix('v') if mcu else 'MCU version unknown']
            gb = plan.GB_NAMES.get(plan.installed_gb(device), 'unknown')
            parts.append('Game Boy core ' + gb)
        parts.append('backup from ' + device.earlier if device.earlier else 'no backup yet')
        return ' · '.join(parts)

    def rule(self, master):
        tk.Frame(master, bg=T.rule, height=1).pack(fill='x')

    def draw_update(self):
        """The rows (or why there are none), the backups line, More and the Update button."""
        if self.mode != 'update' or not self.consent:
            return
        body = self.update_body
        for child in body.winfo_children():
            child.destroy()
        self.row_widgets, self.gb_switch, self.gb_note = {}, None, None
        device = self.device
        p = self.current_plan() if device is not None else None
        self.drawn = (core.RELEASE, p)   # begin_update writes only this
        unknown = self.read_error if isinstance(self.read_error, core.UnknownFirmware) else None
        if unknown:
            self.device_line.configure(text='Firmware not recognised', fg=T.flag)
            self.notice(body, unknown.body, 'flag', core.UNKNOWN_TITLE)
        elif device is None:
            text = self.read_error or self.elsewhere or ('Reading your Chromatic (its menu restarts briefly)'
                                                         if self.reading else 'Connect one Chromatic')
            self.device_line.configure(text=text, fg=T.flag if self.read_error else T.dim)
        else:
            self.device_line.configure(text=self.describe(device), fg=T.dim)
            if plan.stock_unread(device):
                self.notice(body, plan.STOCK_UNREAD, 'flag')
            for row in [r for r in p.rows if r.key != 'backup'] + [p.row('backup')]:
                self.rule(body)
                is_backup = row.key == 'backup'   # always taken: its box doesn't untick, the fresh tick below does
                widget = TickRow(self, body, row, (lambda key: None) if is_backup else self.toggle)
                widget.pack(fill='x')
                if is_backup:
                    widget.configure(cursor='arrow')
                self.row_widgets[row.key] = widget
                indent = (TickRow.BOX + 14, 0)
                if row.key == 'gb' and (self.has_next or self.gb_value() == 'experimental'):
                    self.gb_switch = Segmented(body, list(plan.GB_NAMES.items()),
                                               self.gb_value(), self.set_gb, font=self.f_small)
                    self.gb_switch.pack(anchor='w', padx=indent, pady=(0, 10))
                elif row.key == 'gb' and row.ticked:   # nothing to switch to: still say which core is written
                    self.gb_note = self.label(body, 'Writes the %s core' % plan.GB_NAMES[self.gb_value()],
                                              self.f_small, T.dim)
                    self.gb_note.pack(anchor='w', padx=indent, pady=(0, 10))
                if is_backup and device.earlier is not None:
                    fresh = CheckRow(self, body, 'Make a fresh one', lambda: self.toggle('backup'), font=self.f_small)
                    fresh.set(self.choice.fresh_backup)
                    fresh.pack(anchor='w', padx=indent, pady=(0, 10))
            self.rule(body)
        try:
            root = settings.backups_root()
        except OSError:
            root = None
        service = core.cloud_service(root) if root else None
        if service:
            line = tk.Frame(body, bg=T.bg); line.pack(fill='x', pady=(10, 0))
            self.label(line, 'Backups go to %s, which syncs to %s.' % (root, service), self.f_small, T.dim,
                       wrap=640).pack(side='left')
            self.link(line, 'Change folder', self.change_backups_folder, T.accent, self.f_small,
                      T.ink).pack(side='left', padx=(8, 0))
        note = self.firmware_note_text()
        if note:
            text, link = note
            line = tk.Frame(body, bg=T.bg); line.pack(fill='x', pady=(10, 0))
            self.label(line, text, self.f_small, T.dim, wrap=640).pack(side='left')
            if link:
                self.link(line, 'Get the new installer', lambda: webbrowser.open(online.RELEASES_URL), T.accent,
                          self.f_small, T.ink).pack(side='left', padx=(8, 0))
        bottom = tk.Frame(body, bg=T.bg); bottom.pack(fill='x', pady=(14, 0))
        self.more_link = self.link(bottom, 'More', lambda: self.more_menu(show=True), T.mid, self.f_small, T.accent)
        self.more_link.pack(side='left')
        if self.read_error:
            self.link(bottom, 'Read again', self.read_again, T.accent, self.f_small, T.ink).pack(side='left', padx=(16, 0))
        text = 'Update'
        if p is not None:
            minutes = plan.minutes(p)
            text = ('%s · about %d min' % ('Install' if device.layout == 'stock' else 'Update', minutes) if p.writes
                    else 'Nothing to write')
        self.update_button = self.button(bottom, text, self.begin_update, 'primary')
        self.update_button.pack(side='right')
        self.update_button.set_enabled(p is not None and bool(p.writes) and len(self.ports) == 1)

    def toggle(self, key):
        """Tick or untick a row (locked rows never get here). 'backup' flips "make a fresh one"."""
        if self.device is None or self.busy:
            return
        if key == 'backup':
            if self.device.earlier is not None:
                self.choice = replace(self.choice, fresh_backup=not self.choice.fresh_backup)
        else:
            # The user's own ticks: a lock's tick (Game Boy after Game Gear + NES) goes when the lock does, unless
            # the row was ticked before the lock (in the user's ticks, or ticked by default as not current).
            if self.choice.ticks is not None:
                base = set(self.choice.ticks)
            else:
                defaults = plan.make_plan(self.device, plan.Choice())
                base = {r.key for r in defaults.rows if r.key != 'backup' and r.status != 'current'}
            ticked = {r.key for r in self.current_plan().rows
                      if r.ticked and r.key != 'backup' and (not r.locked or r.key in base)}
            self.choice = replace(self.choice, ticks=frozenset(ticked ^ {key}))
        self.draw_update()

    def set_gb(self, value):
        if self.device is not None and not self.busy:
            self.choice = replace(self.choice, gb=value)
            self.draw_update()

    def change_backups_folder(self):
        chosen = ask_directory(title='Choose where to keep backups of your Chromatic')
        if chosen:
            try:
                settings.set_backups_root(chosen)
            except OSError as exc:
                messagebox.showerror('Project Halcyon', str(exc))
            self.draw_update()

    def more_menu(self, show=False):
        """The rare actions: Reinstall everything, Restore a backup, Back up only and Uninstall (in red), then
        the "Check GitHub for new firmware" setting."""
        if getattr(self, 'more', None) is not None and self.more.winfo_exists():
            self.more.destroy()
        menu = self.more = tk.Menu(self.root, tearoff=0, bg=T.surface, fg=T.ink, activebackground=T.fill,
                                   activeforeground=T.ink, font=self.f_small, relief='flat', borderwidth=1)
        menu.add_command(label='Reinstall everything', command=self.reinstall_everything)
        menu.add_command(label='Restore a backup…', command=self.begin_restore)
        menu.add_command(label='Back up only', command=self.begin_backup)
        menu.add_command(label='Uninstall (back to ChroMagic)', command=self.begin_uninstall, foreground=T.down,
                         activeforeground=T.down)
        menu.add_separator()
        self.firmware_var = tk.BooleanVar(menu, settings.check_firmware())
        menu.add_checkbutton(label='Check GitHub for new firmware', command=self.toggle_firmware_check,
                             variable=self.firmware_var, selectcolor=T.accent)
        if show:
            link = self.more_link
            menu.tk_popup(link.winfo_rootx(), link.winfo_rooty() + link.winfo_height())
        return menu

    # ---------- newer firmware from GitHub (online.py) ----------
    def start_firmware(self):
        """At startup (and when the check is turned on): use a complete, checked set downloaded earlier, then
        look on GitHub in the background. Never raises: anything wrong leaves the bundled firmware."""
        if self.demo is not None or not settings.check_firmware():
            return
        found = online.use_cached()
        self.firmware_switched(found[0] if found else None)
        self.check_firmware()

    def check_firmware(self):
        if self.checking_firmware:
            return
        self.checking_firmware = True
        in_use = core.RELEASE if core.FIRMWARE_SOURCE == 'downloaded' else None

        def worker():
            result, folder = online.check(), None
            if result.status == 'ready' and result.manifest.release != in_use:
                try:
                    folder = online.download(result.manifest)
                except Exception as exc:
                    result = online.Check('offline', result.manifest, str(exc) or exc.__class__.__name__)
            self.events.put(('firmware', (result, folder)))
        threading.Thread(target=worker, daemon=True).start()

    def firmware_checked(self, payload):
        """A check finished: switch to the downloaded set, or back to the bundled one when the latest release
        is no newer than it (a pulled release), when no job runs (else when it ends); or say that a release
        needs the new installer. A failure is quiet: the firmware in use stays."""
        self.checking_firmware = False
        result, folder = payload
        if not settings.check_firmware():
            return
        if result.status == 'needs_installer':
            self.firmware_newer = result.manifest.label
            self.draw_update()
        elif folder is not None:
            self.firmware_waiting = (result.manifest, folder)
        elif result.status == 'current':
            if core.FIRMWARE_SOURCE == 'downloaded':
                self.firmware_waiting = (None, None)
            else:
                self.prune_firmware(None)   # a pulled release must not come back from the cache
        self.apply_waiting_firmware()

    def apply_waiting_firmware(self):
        """Only between jobs, with no question open, and redrawn at once: what Update writes is what it shows."""
        if self.firmware_waiting is None or self.busy or not self.can_repaint():
            return
        m, folder = self.firmware_waiting
        self.firmware_waiting = None
        keep = None
        try:
            if m is None:
                core.use_bundled()
            else:
                online.use(m, folder)
                keep = m.release
        except Exception:   # this set can't be used: stay on what was in use, keep the cache as it is
            found = online.use_cached()
            self.firmware_switched(found[0] if found else None)
            return
        self.firmware_switched(m)
        self.prune_firmware(keep)

    def prune_firmware(self, keep):
        if core.PROCESS_LOCK.try_take():   # never while halcyon.py may be writing from the cache
            try:
                online.prune(keep)
            finally:
                core.PROCESS_LOCK.release()

    def firmware_switched(self, m):
        self.has_next = core.bundled('fpga_gb_next')
        self.firmware_using = m.label if m is not None else None
        self.draw_update()

    def firmware_note_text(self):
        """(text, link to the new installer?) under the list, or None."""
        parts = []
        if self.firmware_using:
            parts.append('Using %s firmware, downloaded from GitHub.' % self.firmware_using)
        if self.firmware_newer:
            parts.append('%s is out and needs the new installer.' % self.firmware_newer)
        return (' '.join(parts), bool(self.firmware_newer)) if parts else None

    def toggle_firmware_check(self):
        if self.busy:
            messagebox.showinfo('Still working', 'Change this when the installer says Done or Stopped.')
            return
        on = not settings.check_firmware()
        try:
            settings.set_check_firmware(on)
        except OSError as exc:
            messagebox.showerror('Project Halcyon', str(exc))
            return
        self.firmware_waiting = self.firmware_newer = None
        if on:
            self.start_firmware()
        else:
            core.use_bundled()
            self.firmware_switched(None)

    def reinstall_everything(self):
        if self.device is not None and not self.busy:
            self.choice = replace(self.choice, ticks=frozenset(('mcu', 'gb', 'ggnes', 'lynx')))
            self.draw_update()

    def refresh_device(self):
        """Every 1.5 s while the Update tab shows. Listing ports doesn't touch the device. Zero or several
        Chromatics clear the rows; the read (inspect_device) only runs when one appears or changes port."""
        if self.mode != 'update' or self.busy:
            return
        ports = self.list_ports()
        self.ports = ports
        if len(ports) == 1:
            self.set_status('up', 'Chromatic on ' + Path(ports[0]).name)
        elif ports:
            self.set_status('flag', 'Unplug all but one Chromatic')
        else:
            self.set_status('flag', 'Plug in and switch on your Chromatic')
        if self.consent and len(ports) != 1:
            if self.device is not None or self.read_port is not None or self.read_error or self.reading:
                self.device = self.read_port = self.read_error = self.elsewhere = None
                self.reading, self.choice = False, plan.Choice()
                self.draw_update()
        elif self.consent and ports[0] != self.read_port:
            self.inspect_device()
        if not getattr(self, 'refresh_pending', False):
            self.refresh_pending = True
            self.root.after(1500, self.refresh_again)

    def refresh_again(self):
        self.refresh_pending = False
        self.refresh_device()

    def list_ports(self):
        if self.demo is not None:
            return ['DEMO']
        try:
            return core.device_ports()
        except Exception:
            return []

    def read_again(self):
        self.read_port = self.read_error = None
        self.refresh_device()

    def inspect_device(self):
        """Read what the one connected Chromatic has (core.inspect, about 8 KiB) on a worker thread, while the
        Update tab shows and no other job holds the device. Skipped, never forced: the next poll tries again."""
        if self.mode != 'update' or self.busy or not self.consent or len(self.ports) != 1:
            return
        port = self.ports[0]
        if self.demo is not None:
            self.read_port, self.device, self.choice = port, self.demo, plan.Choice()
            return self.draw_update()
        if not core.DEVICE_LOCK.try_take('inspect'):
            return
        if core.PROCESS_LOCK.busy():   # another installer or halcyon.py: skip quietly, the next poll tries again
            core.DEVICE_LOCK.release('inspect')
            if self.elsewhere != ELSEWHERE_NOTE:
                self.elsewhere = ELSEWHERE_NOTE
                self.draw_update()
            return
        self.elsewhere = None
        self.read_port, self.device, self.read_error, self.reading = port, None, None, True
        self.choice = plan.Choice()
        self.draw_update()

        def worker():
            device = error = None
            try:
                folder = settings.backups_root() / ('Halcyon-backup-' + self.stamp())   # only named, not made
                device = core.inspect(port, folder, log=lambda *_: None, roots=settings.known_roots())
            except core.UnknownFirmware as exc:
                error = exc   # kept whole: draw_update and begin_restore tell it from a failed read
            except Exception as exc:
                error = str(exc) or exc.__class__.__name__
            finally:
                core.DEVICE_LOCK.release('inspect')
            self.events.put(('inspected', (port, device, error)))
        threading.Thread(target=worker, daemon=True).start()

    def inspected(self, result):
        port, device, error = result
        if port != self.read_port:
            return   # unplugged or replaced while it was read
        self.reading, self.device, self.choice = False, device, plan.Choice()
        self.read_error = (error if isinstance(error, core.UnknownFirmware) else
                           'Couldn\'t read your Chromatic. ' + error if error else None)
        if error == core.DEVICE_IN_USE:   # taken by another process since the check: read when it lets go
            self.read_port, self.read_error, self.elsewhere = None, None, ELSEWHERE_NOTE
        elif device is not None and plan.versions_unread(device):
            # No versions from a three-systems unit: a failed read, never a plan (its core would read as unknown).
            self.device, self.read_error = None, plan.VERSIONS_UNREAD
        self.draw_update()

    @staticmethod
    def stamp():
        return datetime.datetime.now().strftime('%Y%m%d-%H%M%S')

    def new_backup_folder(self, kind='backup'):
        """A new run's folder in the backups folder (named like the ones earlier_backup finds; not created)."""
        return (self.demo_root or settings.backups_root()) / ('Halcyon-%s-%s' % (kind, self.stamp()))

    def take_device(self, owner):
        """core.DEVICE_LOCK for a job; if another job holds it, say so plainly and return False."""
        if core.DEVICE_LOCK.try_take(owner):
            if not core.PROCESS_LOCK.busy():
                return True
            core.DEVICE_LOCK.release(owner)
            messagebox.showinfo('Project Halcyon', ELSEWHERE_BUSY)
            return False
        held = DEVICE_BUSY.get(core.DEVICE_LOCK.owner(), 'Another job is using your Chromatic')
        messagebox.showinfo('Project Halcyon', held + '. Wait until it finishes, then try again.')
        return False

    def one_port(self):
        """The one Chromatic's port, or None (after saying so)."""
        if len(self.ports) != 1:
            messagebox.showinfo('Project Halcyon', 'Connect one Chromatic and switch it on first.')
            return None
        return self.ports[0]

    # ---------- starting an operation ----------
    def begin_update(self):
        """Write the ticked rows. No question first: the list is the confirmation. core.run re-reads the
        Chromatic and refuses if it changed since the list was drawn (expect)."""
        if self.busy or not self.consent or self.device is None:
            return
        p = self.current_plan()
        if self.drawn != (core.RELEASE, p):   # changed since it was shown (newer firmware): show it again first
            return self.draw_update()
        if not p.writes:
            return
        port = self.one_port()
        if port is None or not self.take_device('update'):
            return
        device, choice = self.device, self.choice
        try:
            folder, roots = self.new_backup_folder(), settings.known_roots()
        except OSError as exc:
            core.DEVICE_LOCK.release('update')
            messagebox.showerror('Project Halcyon', str(exc)); return
        if self.demo is not None:
            work = lambda: demo_work(DEMO_SPEED, DEMO_FAIL, p.steps)
        else:
            work = lambda: core.run(port, folder, self.log, choice=choice, expect=device, roots=roots)
        self.update_plan = p
        self.run('update', work, folder, steps=p.steps, lock='update')

    def begin_backup(self):
        """More > Back up only: a full, verified MCU backup into the backups folder; nothing is written."""
        if self.busy:
            return
        port = self.one_port()
        if port is None or not self.take_device('backup'):
            return
        try:
            folder = self.new_backup_folder()
        except OSError as exc:
            core.DEVICE_LOCK.release('backup')
            messagebox.showerror('Project Halcyon', str(exc)); return
        work = (lambda: demo_work(DEMO_SPEED, DEMO_FAIL, PLANS['backup'])) if self.demo is not None else \
            (lambda: core.backup_only(port, folder, self.log))
        self.run('backup', work, folder, lock='backup')

    def begin_uninstall(self):
        if self.busy or self.needs_consent():
            return
        port = self.one_port()
        if port is None:
            return
        if not messagebox.askyesno('Project Halcyon', 'Uninstall Project Halcyon?\n\nThe installer backs up your MCU, '
                                   'then puts back the ChroMagic FPGA and the firmware you had before your first '
                                   'install. To return fully to stock afterwards, use ModRetro\'s official updater.'):
            return
        if not self.take_device('uninstall'):
            return
        try:
            folder = self.new_backup_folder()
        except OSError as exc:
            core.DEVICE_LOCK.release('uninstall')
            messagebox.showerror('Project Halcyon', str(exc)); return
        work = (lambda: demo_work(DEMO_SPEED, DEMO_FAIL, PLANS['uninstall'])) if self.demo is not None else \
            (lambda: core.uninstall(port, folder, self.log))
        self.run('uninstall', work, folder, lock='uninstall')

    def begin_restore(self):
        """Recovery: put back the backup made before the first install. Works without
        a USB serial port, because the FPGA (which provides it) is repaired first. This unit's newest backup
        (by the MAC read with the list) is offered first, from every backups folder; else a file picker.
        Unless the unit runs firmware this installer knows, core.restore_risk is confirmed first (never refused)."""
        if self.busy or self.needs_consent():
            return
        if self.reading:   # what it runs is known in a moment, and Restore couldn't take the device now anyway
            messagebox.showinfo('Project Halcyon', DEVICE_BUSY['inspect'] + '. Wait until it finishes, then try again.')
            return
        risk = core.restore_risk(self.device, self.read_error)
        if risk and not messagebox.askyesno('Project Halcyon', risk + '\n\nRestore anyway?', icon='warning',
                                            default='no'):
            return
        mac = self.device.mac if self.device is not None else None
        chosen = None
        if mac:
            try:
                chosen = core.restore_backup(mac, settings.known_roots())
                if chosen is not None:
                    _, app = core.check_restore_backup(chosen)
                    made = core.earlier_label(Path(chosen).parent, year=True)
            except (OSError, ValueError):
                chosen = None   # damaged or not one Restore can use: let the user pick
        if chosen is not None:
            answer = messagebox.askyesnocancel('Project Halcyon', (
                'Restore this Chromatic\'s backup from ' + made + ' (standard layout)?\n\n' + str(chosen) +
                '\n\nThe installer writes the ChroMagic FPGA, then puts back your saved MCU flash (application ' + app +
                ' and your settings). ' + RESTORE_KEEP_ON + '\n\nChoose No to pick another backup file.'))
            if answer is None:
                return
            if not answer:
                chosen = None
        if chosen is None:
            chosen = self.pick_restore_backup()
            if chosen is None:
                return
        if not self.take_device('restore'):
            return
        folder = Path(chosen).parent.parent / ('Halcyon-restore-' + self.stamp())
        work = (lambda: demo_work(DEMO_SPEED, DEMO_FAIL, PLANS['restore'])) if self.demo is not None else \
            (lambda: core.restore(chosen, folder, self.log))
        self.run('restore', work, folder, lock='restore')

    def pick_restore_backup(self):
        """The file picker for Restore, then its one confirm. Returns the chosen backup, or None."""
        try:
            where = {'initialdir': str(settings.backups_root())}
        except OSError:
            where = {}
        chosen = ask_open_filename(
            title='Choose mcu-backup.bin from your first install',
            filetypes=[('MCU backup', '*.bin'), ('All files', '*')], **where)
        if not chosen:
            return None
        try:
            _, app = core.check_restore_backup(chosen)
        except (OSError, ValueError) as exc:
            messagebox.showerror('Project Halcyon', str(exc)); return None
        if not messagebox.askyesno('Project Halcyon', (
                'Restore this backup?\n\nThe installer writes the ChroMagic FPGA, then puts back your saved MCU '
                'flash (application ' + app + ' and your settings). ' + RESTORE_KEEP_ON)):
            return None
        return chosen

    # ---------- SD card library ----------
    def show_library(self):
        """The Library tab: the SD card (with what is on it, once a card in a card reader was chosen), how to
        reach it, and one ruled row per action. The actions are begin_library's, as before."""
        if self.busy:
            return
        self.clear(); self.mode = 'library'; self.set_tab('Library')
        self.route = getattr(self, 'route', 'folder')
        self.replace = getattr(self, 'replace', False)
        counts = self.library_counts()
        self.set_status('mid', 'SD card: %s' % self.card_root if counts else 'SD card library')
        top = tk.Frame(self.screen, bg=T.bg); top.pack(fill='x', pady=(6, 0))
        self.route_switch = Segmented(top, [(key, name) for key, name, _ in ROUTES], self.route, self.pick_route,
                                      font=self.f_small)
        self.route_switch.pack(side='right', anchor='n', pady=(6, 0))
        words = tk.Frame(top, bg=T.bg); words.pack(side='left', fill='x', expand=True)
        self.label(words, 'SD card', self.f_display, T.ink).pack(anchor='w')
        if counts:
            games, art, cheats, clips = counts
            self.label(words, '%s · %d with box art · %d with cheats · %s' % (
                library.plural(games, 'game'), art, cheats, library.plural(clips, 'clip')),
                self.f_small, T.dim).pack(anchor='w', pady=(2, 0))
        self.label(words, 'Nothing on the card is deleted unless you use Remove games.', self.f_small,
                   T.dim).pack(anchor='w', pady=(2, 0))
        self.route_note = self.label(self.screen, '', self.f_small, T.dim, wrap=820)
        self.route_note.pack(anchor='w', pady=(8, 0))
        self.wait_line = self.label(self.screen, '', self.f_small, T.flag, wrap=820)
        self.wait_line.pack(anchor='w', pady=(2, 8))
        self.draw_routes()
        no_art = counts[0] - counts[1] if counts else 0
        art_note = ('%s %s none. ' % (library.plural(no_art, 'game'), 'has' if no_art == 1 else 'have') if counts
                    else 'For every game on the card that has none yet. ')
        play = lambda key, pick=None: (lambda: self.begin_library(key, pick))
        self.ruled_row(self.screen, 'Add games', 'Any mix of .gb .gbc .gg .sms .sg .nes .lnx files, or zips of them. '
                       'Each goes in its system\'s folder.',
                       [('Files', play('games', 'files'), 'secondary'), ('Folder', play('games', 'folder'), 'secondary')])
        self.ruled_row(self.screen, 'Box art', art_note + library.ART_CREDIT,
                       [('Get %d' % no_art if no_art else 'Get box art', play('covers'), 'secondary')])
        self.ruled_row(self.screen, 'Cheats', 'Game Genie, GameShark and Action Replay, for Game Boy, Game Gear and '
                       'NES games. Select on a game opens them. New games get theirs when you add them.',
                       [('Get cheats', play('cheats'), 'secondary')])
        clips = self.ruled_row(self.screen, 'Gameplay clips', '10 s or longer, named like the game.',
                               [('Files', play('previews', 'files'), 'secondary'),
                                ('Folder', play('previews', 'folder'), 'secondary')])
        self.link(clips.note_line, 'How to get clips', self.clips_help, T.accent, self.f_small,
                  T.ink).pack(side='left', padx=(6, 0))
        self.ruled_row(self.screen, 'Remove games', 'Deletes them with their box art and clips. Saves and save '
                       'states stay on the card.', [('Choose…', play('remove'), 'secondary')])
        self.rule(self.screen)
        self.replace_box = CheckRow(self, self.screen, 'Replace box art, clips and cheats that are already there',
                                    self.toggle_replace, font=self.f_body)
        self.replace_box.pack(anchor='w', pady=(14, 4))
        self.draw_replace()
        self.fit_window()

    def library_counts(self):
        """card_counts for the card chosen in the card reader, read once per card and again after a Library
        job (finished clears counts_cache). None on Wi-Fi and USB, which reach whatever card is in the Chromatic."""
        root = getattr(self, 'card_root', None)
        if root is None or self.route != 'folder':
            return None
        cached = getattr(self, 'counts_cache', None)
        if cached is None or cached[0] != root:
            cached = self.counts_cache = (root, self.card_counts(root))
        return cached[1]

    @staticmethod
    def card_counts(root):
        """(games, with box art, with cheats, clips) on the card in a card reader at root, or None if it can't
        be read (taken out, say). Reads the folders only, never the files."""
        try:
            target = library.FolderTarget(root)
            games = library.card_games(target)
            have = {folder: library.existing(target, folder) for folder in (library.ART, cheat_packs.CHEATS,
                                                                            library.VIDEO)}
        except (OSError, ValueError):
            return None

        def count(folder, suffix):
            return sum(library.mirror(path, folder, suffix).lower() in have[folder] for path, _, _ in games)
        return (len(games), count(library.ART, '.cma'), count(cheat_packs.CHEATS, '.cmc'),
                count(library.VIDEO, '.cmv'))

    def clips_help(self):
        if messagebox.askyesno('Getting gameplay clips', (
                'Most people use EmuMovies, a site with gameplay clips for thousands of games. The installer '
                'can\'t include them, so you download them yourself:\n\n'
                '1. Make an account at emumovies.com.\n'
                '2. Find the "Video Snaps (SQ)" pack for each system you play: Game Boy, Game Boy Color, '
                'Game Gear, Master System, NES or Atari Lynx.\n'
                '3. Download every part of the pack (files ending in .part1.rar, .part2.rar and so on) into one '
                'folder.\n'
                '4. Open the first part to unzip it. Windows 11 can do this by itself. On a Mac, use a free app '
                'such as The Unarchiver.\n'
                '5. Come back here, press Folder next to Gameplay clips, and pick the unzipped folder.\n\n'
                'The clips are already named like the games, so they match by themselves. Clips for games that '
                'aren\'t on your card are skipped. Your own recordings work too: 10 seconds or longer, named '
                'like the game.\n\nOpen emumovies.com now?')):
            webbrowser.open('https://emumovies.com')

    def pick_route(self, key):
        """A job waiting for the device was for the old route (its Next: text too), so it goes; the tab is
        drawn again, as the card reader's counts show only on that route."""
        self.drop_device_job()
        self.route = key
        self.show_library()

    def draw_routes(self):
        self.route_switch.set(self.route)
        self.route_note.configure(text={key: note for key, _, note in ROUTES}[self.route],
                                  fg=T.flag if self.route == 'usb' else T.dim)

    def toggle_replace(self):
        self.replace = not self.replace
        self.draw_replace()

    def draw_replace(self):
        self.replace_box.set(self.replace)

    def begin_library(self, operation, pick):
        if self.busy:
            return
        sources = []
        if operation not in ('covers', 'cheats', 'remove'):
            if operation == 'games':
                kinds = [('Games', '*.gb *.gbc *.gg *.sms *.sg *.nes *.lnx *.lyx *.zip'), ('All files', '*')]
            else:
                kinds = [('Video clips', ' '.join('*' + e for e in sorted(library.VIDEO_EXTENSIONS))), ('All files', '*')]
            what = 'games' if operation == 'games' else 'gameplay clips'   # used in the picker titles
            if pick == 'folder':
                chosen = ask_directory(title='Choose the folder with your ' + what)
                sources = [chosen] if chosen else []
            else:
                sources = list(ask_open_filenames(title='Choose your ' + what, filetypes=kinds))
            if not sources:
                return
            if operation == 'previews' and not library.find_ffmpeg():
                messagebox.showinfo('Video converter missing', 'This installer is missing its video converter '
                                    '(FFmpeg). Download the installer again, or install FFmpeg on this computer.')
                return
        opener, folder = self.library_target(sources)
        if not opener:
            return
        replace = self.replace

        def work():
            target = opener()
            try:
                if operation == 'remove':
                    library.emit('step', key='lib_scan')
                    games = library.card_games(target)
                    if not games:
                        raise ValueError('There are no games on this card.')
                    chosen = self.ask_games(games)
                    self.library_result = (library.remove_games(target, chosen) if chosen else
                                           'Nothing was removed.')
                elif operation == 'games':
                    self.library_result = library.add_games(target, sources)
                elif operation == 'covers':
                    self.library_result = library.get_covers(target, replace)
                elif operation == 'cheats':
                    self.library_result = cheat_packs.get_cheats(target, replace)
                else:
                    self.library_result = library.add_previews(target, sources, replace)
                if replace and not target.can_replace:
                    self.library_result += ' (Wi-Fi can\'t replace files, so existing ones were kept.)'
            finally:
                target.close()
        self.library_result = ''
        if self.route == 'folder':   # a card reader: the Chromatic isn't used
            self.run(operation, work, folder)
        else:
            self.device_job('library', lambda: self.run(operation, work, folder, lock='library'))

    def device_job(self, owner, start):
        """Start a Library or Cartridge job that uses the Chromatic once core.DEVICE_LOCK is free. While another
        job holds it (usually the Update tab reading the Chromatic) say so, and try again every 500 ms; leaving
        the tab drops the job. start() passes the lock on to run (lock=owner), which frees it when the job ends."""
        self.device_wait = {'owner': owner, 'start': start, 'mode': self.mode, 'cart': getattr(self, 'cart', None)}
        self.retry_device_job(self.device_wait)

    def drop_device_job(self):
        """Forget a job waiting for the device (the user changed what it was for)."""
        if self.device_wait is not None:
            self.device_wait = None
            self.show_wait('')

    def retry_device_job(self, wait):
        if wait is not self.device_wait:
            return   # started already, or replaced by a newer job
        if self.busy or self.mode != wait['mode'] or getattr(self, 'cart', None) is not wait['cart']:
            self.device_wait = None   # the user moved on (another tab, or another cart)
            return
        if core.DEVICE_LOCK.try_take(wait['owner']):
            self.device_wait = None
            self.show_wait('')
            try:
                wait['start']()
            except BaseException:
                core.DEVICE_LOCK.release(wait['owner'])
                raise
            return
        held = core.DEVICE_LOCK.owner()
        self.show_wait('Waiting for the Update tab to finish reading' if held == 'inspect' else
                       DEVICE_BUSY.get(held, 'Another job is using your Chromatic') + '. Waiting until it finishes')
        self.root.after(500, self.retry_device_job, wait)

    def show_wait(self, text):
        line = getattr(self, 'wait_line', None)
        if line is not None and line.winfo_exists():
            line.configure(text=text)

    def ask_games(self, games):
        """From the worker thread: show the game picker and wait for the user's choice ([] = cancel)."""
        answer = {'paths': [], 'done': threading.Event()}
        self.events.put(('pick', (games, answer)))
        answer['done'].wait()
        return answer['paths']

    def field(self, master, variable):
        """A one-line text box in a rounded outline: dim at rest (3:1 or more against the card), teal while typing."""
        card = Card(master, outline=T.dim, pad=(18, 8))
        entry = tk.Entry(card.body, textvariable=variable, font=self.f_body_big, bg=T.surface, fg=T.ink,
                         insertbackground=T.ink, relief='flat', highlightthickness=0, borderwidth=0,
                         selectbackground=T.accent, selectforeground=T.on_accent)
        entry.pack(fill='x', ipady=4)
        entry.bind('<FocusIn>', lambda e: card.set_outline(T.accent, 2), add='+')
        entry.bind('<FocusOut>', lambda e: card.set_outline(T.dim, 1), add='+')
        return card, entry

    def list_card(self, master, horizontal=False, **options):
        """A list in a rounded outline with slim scroll bars. Returns (card, listbox)."""
        card = Card(master, outline=T.dim, pad=(14, 12))
        box = tk.Listbox(card.body, activestyle='none', relief='flat', highlightthickness=0, borderwidth=0,
                         bg=T.surface, fg=T.ink, selectbackground=T.accent, selectforeground=T.on_accent,
                         exportselection=False, **options)
        bar = ScrollBar(card.body, box.yview); box.configure(yscrollcommand=bar.set)
        if horizontal:
            across = ScrollBar(card.body, box.xview, 'horizontal'); box.configure(xscrollcommand=across.set)
            across.pack(side='bottom', fill='x', pady=(6, 0))
        bar.pack(side='right', fill='y', padx=(8, 0))
        box.pack(side='left', fill='both', expand=True)
        return card, box

    def pick_games(self, games, answer):
        """Pick games to delete: a filter box and a multi-select list, then a confirmation."""
        rows = sorted(((library.SYSTEM_NAMES.get(system, system), Path(path).name, path)
                       for path, _, system in games), key=lambda r: (r[0], r[1].lower()))
        win = tk.Toplevel(self.root); win.title('Remove games'); win.configure(bg=T.bg); win.transient(self.root)
        self.label(win, 'Remove games', self.f_display, T.ink).pack(anchor='w', padx=22, pady=(18, 2))
        self.label(win, 'Pick the games to delete. Click to select or unselect; you can pick several. Type to filter.',
                   self.f_body, T.mid, wrap=620).pack(anchor='w', padx=22, pady=(0, 10))
        search = tk.StringVar()
        field, entry = self.field(win, search)
        field.pack(fill='x', padx=22)
        frame = tk.Frame(win, bg=T.bg); frame.pack(fill='both', expand=True, padx=22, pady=10)
        card, box = self.list_card(frame, selectmode='multiple', font=self.f_body, width=70, height=18)
        box.configure(selectbackground=T.down, selectforeground=T.on_accent)   # these are about to be deleted
        card.pack(fill='both', expand=True)
        empty = self.label(card.body, '', self.f_body, T.mid, bg=T.surface)   # shown over the list when nothing matches
        count = self.label(win, '', self.f_body_strong, T.mid); count.pack(anchor='w', padx=22)
        picked, shown = set(), []

        def counted():
            count.configure(text='%d selected' % len(picked), fg=T.down if picked else T.mid)

        def refresh(*_):
            words = search.get().lower().split()
            shown[:] = [r for r in rows if all(w in (r[0] + ' ' + r[1]).lower() for w in words)]
            box.delete(0, 'end')
            for i, (system, name, path) in enumerate(shown):
                box.insert('end', '  %-15s %s' % (system, name))
                if path in picked:
                    box.selection_set(i)
            if shown:
                empty.place_forget()
            else:
                empty.configure(text='No games match "%s". Clear the filter to see all %d.' % (search.get().strip(),
                                                                                              len(rows)))
                empty.place(x=8, y=8)
            counted()

        def toggled(_):
            visible = {r[2] for r in shown}
            chosen = {shown[i][2] for i in box.curselection()}
            picked.difference_update(visible - chosen); picked.update(chosen)
            counted()

        def finish(paths):
            answer['paths'] = paths; answer['done'].set()
            win.grab_release(); win.destroy()

        def delete():
            if not picked:
                messagebox.showinfo('Remove games', 'Click the games to delete first.', parent=win)
                return
            names = [r[1] for r in rows if r[2] in picked]
            listing = '\n'.join('• ' + n for n in names[:8]) + ('\n…and %d more' % (len(names) - 8) if len(names) > 8 else '')
            if messagebox.askyesno('Delete %s?' % library.plural(len(names), 'game'),
                                   'These will be deleted from the SD card, with their box art and clips:\n\n' +
                                   listing + '\n\nThis can\'t be undone. Saves and save states stay on the card.',
                                   icon='warning', parent=win):
                finish([r[2] for r in rows if r[2] in picked])

        search.trace_add('write', refresh); box.bind('<<ListboxSelect>>', toggled)
        row = tk.Frame(win, bg=T.bg); row.pack(anchor='e', padx=22, pady=(4, 18))
        self.button(row, 'Cancel', lambda: finish([])).pack(side='left', padx=(0, 10))
        self.button(row, 'Delete', delete, 'danger').pack(side='left')
        win.protocol('WM_DELETE_WINDOW', lambda: finish([]))
        refresh(); entry.focus_set(); win.grab_set()

    def library_target(self, sources=()):
        """Ask how to reach the card. Returns (a function that opens it, a local folder or None).
        sources: the games or clips just picked, so the card can't be mistaken for their folder."""
        if self.route == 'folder':
            where = {'initialdir': '/Volumes'} if sys.platform == 'darwin' and Path('/Volumes').is_dir() else {}
            chosen = ask_directory(title='Now choose your SD card (the card itself, not a folder on it)', **where)
            if not chosen:
                return None, None
            path = Path(chosen)
            root = path.parent if path.name.upper() == 'CHROMAGIC' else path
            for source in sources:
                picked = Path(source)
                picked = picked if picked.is_dir() else picked.parent
                if root.resolve() == picked.resolve() or picked.resolve() in root.resolve().parents:
                    messagebox.showinfo('That\'s not the SD card', 'That\'s the folder you picked your files from, '
                                        'not the SD card:\n\n' + str(root) + '\n\nStart again and, when asked for '
                                        'the SD card, choose the card itself (it\'s listed under Locations on a Mac, '
                                        'or as a drive on Windows).')
                    return None, None
            if not any(c.name.upper() == 'CHROMAGIC' for c in root.iterdir() if c.is_dir()) and \
                    not messagebox.askyesno('Is this the right card?', 'This doesn\'t look like a Chromatic SD card '
                                            '(there\'s no CHROMAGIC folder):\n\n' + str(root) + '\n\nChoose Yes only if '
                                            'this really is the card from your Chromatic.'):
                return None, None
            self.card_root = root   # the Library tab counts what is on it
            return (lambda: library.FolderTarget(root)), root
        if self.route == 'wifi':
            address = self.ask_text('Wi-Fi: step 1 of 2', 'On the Chromatic, open Settings, then Wi-Fi '
                                             'Files.\n\nType the address it shows.\nIt looks like 192.168.1.23',
                                             parent=self.root)
            if not address:
                return None, None
            code = self.ask_text('Wi-Fi: step 2 of 2', 'On the Chromatic, find the code on the Wi-Fi\nscreen (0.3.0 and earlier: press A to see it).'
                                          '\n\nType its 6 numbers:', parent=self.root)
            if not code:
                return None, None
            return (lambda: library.WifiTarget(address, code)), None
        try:
            ports = core.device_ports()
        except Exception:
            ports = []
        if len(ports) != 1:
            messagebox.showinfo('Connect your Chromatic', 'Plug your Chromatic into this computer with a USB cable '
                                'and switch it on. Then try again.')
            return None, None
        if not messagebox.askyesno('USB is very slow', 'Copying over USB takes a long time:\n\n• one box art: '
                                   'about 8 seconds\n• one game: about 5 minutes\n• one gameplay clip: about 12 '
                                   'minutes\n\nFor more than a few files, use a card reader or Wi-Fi.\n\nBefore you '
                                   'go on, on the Chromatic:\n1. Open Settings > Wi-Fi & USB.\n2. Turn Wi-Fi off.\n3. Turn USB transfers on.\n\n'
                                   'Continue over USB?'):
            return None, None
        port = ports[0]
        return (lambda: library.UsbTarget(port)), None

    def ask_text(self, title, prompt, parent=None):
        """A one-line question in the installer's own style (Tk's simpledialog fails on some Mac Tk builds)."""
        win = tk.Toplevel(self.root); win.title(title); win.configure(bg=T.bg); win.transient(self.root)
        win.resizable(False, False)
        self.label(win, title, self.f_title, T.ink).pack(anchor='w', padx=22, pady=(18, 0))
        self.label(win, prompt, self.f_body, T.mid, wrap=460).pack(anchor='w', padx=22, pady=(6, 12))
        value = tk.StringVar()
        field, entry = self.field(win, value)
        field.pack(fill='x', padx=22)
        problem = self.label(win, '', self.f_body, T.down, wrap=460)
        problem.pack(anchor='w', padx=22, pady=(6, 0))
        answer = {'text': None}

        def finish(text):
            answer['text'] = text
            win.grab_release(); win.destroy()

        def ok(*_):
            if value.get().strip():
                finish(value.get().strip())
            else:
                problem.configure(text='Nothing typed yet. Type it in, or press Cancel.')
        row = tk.Frame(win, bg=T.bg); row.pack(anchor='e', padx=22, pady=(10, 18))
        self.button(row, 'Cancel', lambda: finish(None)).pack(side='left', padx=(0, 10))
        self.button(row, 'OK', ok, 'primary').pack(side='left')
        entry.bind('<Return>', ok)
        win.bind('<Escape>', lambda e: finish(None))
        win.protocol('WM_DELETE_WINDOW', lambda: finish(None))
        win.update_idletasks()
        x = self.root.winfo_rootx() + (self.root.winfo_width() - win.winfo_width()) // 2
        y = self.root.winfo_rooty() + 160
        win.geometry('+%d+%d' % (max(x, 0), max(y, 0)))
        entry.focus_set(); win.grab_set(); self.root.wait_window(win)
        return answer['text']

    def fit_window(self):
        """Grow the window to fit its content (high-DPI Windows needs more room), within the screen."""
        self.root.update_idletasks()
        self.layout_screen()   # the scroller asks for the new screen's size
        self.root.update_idletasks()
        want_w = max(self.root.winfo_width(), self.root.winfo_reqwidth())
        want_h = max(self.root.winfo_height(), self.root.winfo_reqheight())
        max_h = self.root.winfo_screenheight() - (150 if sys.platform == 'darwin' else 80)   # menu bar + Dock
        work = work_area_height()
        if work:   # Windows: above the taskbar, less the title bar (scaled for high-DPI screens)
            max_h = min(max_h, work - int(40 * self.root.winfo_fpixels('1i') / 96))
        if want_h > self.root.winfo_height() or want_w > self.root.winfo_width():
            self.root.geometry('%dx%d' % (want_w, min(want_h, max_h)))
        # A floor, not the content's size: the window can still be made smaller (screens keep their main
        # buttons at the bottom, so a short window clips the middle).
        self.root.minsize(min(820, want_w, self.root.winfo_screenwidth()), min(640, want_h, max_h))
        if sys.platform.startswith('linux'):
            # Tiling window managers squeeze a normal window into a tile that clips the lower screens.
            # A fixed size and the dialog window type make most of them (Hyprland, sway, i3) float it.
            self.root.resizable(False, False)
            try:
                self.root.wm_attributes('-type', 'dialog')
            except tk.TclError:
                pass
            # Without an explicit position some window managers put a floating window at 0,0,
            # under a desktop's top bar. Centre it instead.
            self.root.update_idletasks()
            w, h = self.root.winfo_width(), self.root.winfo_height()
            x = max(0, (self.root.winfo_screenwidth() - w) // 2)
            y = max(0, (self.root.winfo_screenheight() - h) // 2)
            self.root.geometry('%dx%d+%d+%d' % (w, h, x, y))

    # ---------- running ----------
    def run(self, operation, work, folder, steps=None, lock=None):
        """Run work on a worker thread behind the progress screen. steps: the plan's steps (else PLANS).
        lock: the core.DEVICE_LOCK owner the caller took; released when the work ends, however it ends."""
        self.busy, self.operation, self.folder = True, operation, folder
        self.tabs.set_enabled(False)
        self.plan = list(steps or PLANS[operation]); self.current = None; self.done_steps = set()
        self.step_started = self.started = time.monotonic(); self.step_fraction = None; self.note = ''
        self.transfer_progress, self.unknown_firmware = None, False
        self.history = [APP_NAME + ' ' + APP_VERSION + ' (installer core ' + core.INSTALLER_VERSION + ', MCU image ' +
                        core.RELEASE + ') on ' + sys.platform,
                        'Started ' + datetime.datetime.now().isoformat(timespec='seconds')]

        def worker():
            error = None
            try:
                class Sink(io.TextIOBase):
                    """Joins tool output fragments into whole lines for the log."""
                    def __init__(sink):
                        sink.buffer = ''
                    def write(sink, text):
                        sink.buffer += text.replace('\r', '\n')
                        *lines, sink.buffer = sink.buffer.split('\n')
                        for line in lines:
                            if line.strip():
                                self.log(line)
                        return len(text)
                    def flush(sink):
                        pass
                    def finish(sink):
                        if sink.buffer.strip():
                            self.log(sink.buffer)
                        sink.buffer = ''
                out, err = Sink(), Sink()
                try:
                    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                        work()
                finally:
                    out.finish(); err.finish()
            except (Exception, SystemExit) as exc:
                error = str(exc) or exc.__class__.__name__
                self.unknown_firmware = isinstance(exc, core.UnknownFirmware)
                self.log('STOPPED: ' + error)
            finally:
                if operation not in LIBRARY + CART_OPS:
                    self.save_log(folder)
                if lock:
                    core.DEVICE_LOCK.release(lock)
                self.events.put(('finished', error))
        try:
            self.show_running()
            threading.Thread(target=worker, daemon=True).start()
        except BaseException:   # it never started: free the window and the device
            self.busy = False
            self.tabs.set_enabled(True)
            if lock:
                core.DEVICE_LOCK.release(lock)
            raise

    def show_running(self, again=False):
        """The progress screen. again: drawn again after a light or dark switch, so keep the details open
        if they were."""
        if self.operation == 'update':
            return self.show_update_running(again)
        self.clear(); self.mode = 'running'
        status = 'Working, keep it plugged in'
        if self.operation in LIBRARY:
            status = 'Working'
        if self.operation in CART_OPS:
            status = 'Working, leave the cart in'
        self.set_status('accent', status)
        self.run_title = self.screen_title(TITLES[self.operation])
        main = tk.Frame(self.screen, bg=T.bg); main.pack(fill='x', pady=(14, 0))
        steps_card = Card(main, pad=(20, 16))
        steps_card.pack(side='left', fill='y')
        self.label(steps_card.body, 'STEPS', self.f_eyebrow, T.dim).pack(anchor='w', pady=(0, 6))
        self.step_rows = tk.Frame(steps_card.body, bg=T.surface); self.step_rows.pack(padx=(0, 8), anchor='n')
        self.step_widgets = {}
        right = tk.Frame(main, bg=T.bg); right.pack(side='left', fill='both', expand=True, padx=(28, 0))
        self.now_title = self.label(right, '', self.f_display, T.ink); self.now_title.pack(anchor='w', pady=(6, 0))
        self.now_text = self.label(right, '', self.f_body_big, T.mid, wrap=470); self.now_text.pack(anchor='w', pady=(8, 0))
        self.bar = tk.Canvas(right, height=14, bg=T.bg, highlightthickness=0); self.bar.pack(fill='x', pady=(24, 10))
        self.stats = self.label(right, '', self.f_body_strong, T.mid); self.stats.pack(anchor='w')
        self.note_label = self.label(right, '', self.f_body, T.flag, wrap=470); self.note_label.pack(anchor='w', pady=(14, 0))
        reminder = {'folder': 'Leave the SD card in the reader until it says Done.',
                    'wifi': 'Keep Wi-Fi on and the Chromatic switched on until it says Done.'}.get(
            getattr(self, 'route', None) if self.operation in LIBRARY else None,
            'Keep the Chromatic switched on and the USB cable plugged in until it says Done.')
        if self.operation in CART_OPS:
            reminder = ('Keep Wi-Fi on and the Chromatic switched on until this finishes.'
                        if getattr(self, 'cart_route', 'usb') == 'wifi' else
                        'Keep the Chromatic switched on and the USB cable plugged in until this finishes.')
        self.notice(right, reminder, wrap=500).master.pack_configure(pady=(18, 0))
        self.build_details(again)
        self.draw_steps(); self.draw_progress()
        self.fit_window()

    def show_update_running(self, again=False):
        """Update's progress: the pick list's rows become the progress (backup first, Restart and check
        last); rows that weren't ticked say so. Tabs stay greyed until it finishes."""
        self.clear(); self.mode = 'running'; self.set_tab('Update')
        self.set_status('flag', 'Working, keep it plugged in')
        p = self.update_plan
        self.run_title = self.label(self.screen, 'Installing' if p.table else TITLES['update'], self.f_display, T.ink)
        self.run_title.pack(anchor='w', pady=(6, 0))
        self.run_subtitle = self.label(self.screen, '', self.f_small, T.dim)
        self.run_subtitle.pack(anchor='w', pady=(2, 12))
        body = tk.Frame(self.screen, bg=T.bg); body.pack(fill='x')
        self.row_widgets = {}
        for row in self.running_rows():
            self.rule(body)
            widget = TickRow(self, body, row, lambda key: None)
            widget.configure(cursor='arrow')
            widget.pack(fill='x')
            self.row_widgets[row.key] = widget
        self.rule(body)
        self.note_label = self.label(self.screen, '', self.f_body, T.flag, wrap=800)
        self.note_label.pack(anchor='w', pady=(10, 0))
        self.build_details(again)
        self.draw_steps(); self.draw_progress()
        self.fit_window()

    def running_rows(self):
        """The rows in the order they are written: backup, the ticked rows by their first step, the
        unticked ones, then Restart and check."""
        p = self.update_plan
        first = {}
        for i, step in enumerate(self.plan):   # the temporary core is Game Boy's: its row comes first
            first.setdefault(STEP_ROW.get(step), i)
        items = [r for r in p.rows if r.key != 'backup']
        ticked = sorted((r for r in items if r.key in first), key=lambda r: first[r.key])
        return [p.row('backup'), *ticked, *(r for r in items if r.key not in first), CONFIRM_ROW]

    def row_state(self, key, finished=False, error=None):
        """A running or finished row: (status, ticked, progress fraction or None)."""
        steps = [s for s in self.plan if STEP_ROW.get(s) == key]
        if not steps:
            return ('skipped' if finished else 'skip'), False, None
        done = set(self.plan) if finished and error is None else self.done_steps
        if all(s in done for s in steps):
            return ('done' if key in ('backup', 'confirm') else 'written, verified'), True, None
        if finished:
            return 'not written', False, None
        if self.current in steps:
            fraction = (sum(s in done for s in steps) + self.step_progress()) / len(steps)
            return '%d%%' % int(fraction * 100), False, fraction
        return '', False, None

    def step_progress(self):
        """How far the current step is: measured if known, else estimated from its usual duration."""
        if self.step_fraction is not None:
            return min(self.step_fraction, 1)
        w = STEPS.get(self.current, ('', '', 1))[2]
        return min(1 - math.exp(-(time.monotonic() - self.step_started) / (w * 60)), 0.97)

    def draw_update_rows(self):
        for key, widget in self.row_widgets.items():
            status, ticked, fraction = self.row_state(key)
            widget.set_row(replace(widget.row, status=status, ticked=ticked, locked=False, reason='', warning=''))
            if fraction is not None:
                widget.set_progress(fraction, status)
            elif widget.progress is not None:
                widget.set_progress(None)

    def build_details(self, again):
        """Show details: the tool output, kept open across a light or dark switch if it was."""
        self.details_toggle = self.link(self.screen, '▸  Show details', self.toggle_details, T.mid, self.f_small)
        self.details_toggle.pack(anchor='w', pady=(18, 6))
        self.output_card = Card(self.screen, pad=(16, 12))
        self.output = tk.Text(self.output_card.body, height=10, wrap='word', bg=T.surface, fg=T.mid,
                              insertbackground=T.ink, relief='flat', font=self.f_mono, highlightthickness=0,
                              borderwidth=0, selectbackground=T.accent, selectforeground=T.on_accent)
        self.output.pack(fill='both', expand=True)
        self.output.insert('end', '\n'.join(self.history) + '\n'); self.output.configure(state='disabled')
        shown = again and getattr(self, 'details_shown', False)
        self.details_shown = False
        if shown:
            self.toggle_details()

    def toggle_details(self):
        self.details_shown = not self.details_shown
        if self.details_shown:
            self.output_card.pack(fill='both', expand=True)
            self.details_toggle.configure(text='▾  Hide details')
            self.output.see('end')
        else:
            self.output_card.pack_forget()
            self.details_toggle.configure(text='▸  Show details')

    def step_name(self, key):
        name = STEPS[key][0]
        if key == 'fpga_chromagic' and self.operation not in ('install', 'update'):
            name = 'ChroMagic core'
        if key == 'table' and self.operation == 'uninstall':
            name = 'Switch back'
        return name

    def draw_steps(self):
        """The step list as a timeline: done steps are ticked, the current one pulses, the rest wait."""
        if self.operation == 'update':
            return self.draw_update_rows()
        if [k for k in self.step_widgets] != self.plan:   # the plan changed: build the rows again
            for child in self.step_rows.winfo_children():
                child.destroy()
            self.step_widgets = {}
            for key in self.plan:
                row = tk.Frame(self.step_rows, bg=T.surface); row.pack(anchor='w', fill='x')
                icon = tk.Canvas(row, width=22, height=30, bg=T.surface, highlightthickness=0)
                icon.pack(side='left')
                text = self.label(row, '', self.f_body, T.dim); text.pack(side='left', padx=(10, 0))
                self.step_widgets[key] = (icon, text)
        last = len(self.plan) - 1
        for i, key in enumerate(self.plan):
            icon, text = self.step_widgets[key]
            done, current = key in self.done_steps, key == self.current
            icon.delete('all')
            above = T.up if done or current else T.rule
            below = T.up if done else T.rule
            if i > 0:
                icon.create_line(11, 0, 11, 8, fill=above, width=2)
            if i < last:
                icon.create_line(11, 22, 11, 30, fill=below, width=2)
            if done:
                icon.create_oval(3, 7, 19, 23, fill=T.up, outline='')
                icon.create_line(7, 15, 10, 18, 15, 11, fill=T.on_accent, width=2, capstyle='round', joinstyle='round')
            elif current:
                icon.create_oval(3, 7, 19, 23, outline=(T.accent, T.accent_soft)[self.tick % 2], width=2)
                icon.create_oval(8, 12, 14, 18, fill=T.accent, outline='')
            else:
                icon.create_oval(5, 9, 17, 21, outline=T.dim, width=2)
            text.configure(text=self.step_name(key), fg=T.ink if current else (T.mid if done else T.dim),
                           font=self.f_body_strong if current else self.f_body)

    def progress(self):
        """Overall fraction and minutes left, from step durations and any measured progress in the current step."""
        weights = [STEPS[k][2] for k in self.plan]
        total = sum(weights) or 1
        done = sum(STEPS[k][2] for k in self.plan if k in self.done_steps)
        current = 0.0
        if self.current in STEPS and self.current not in self.done_steps:
            w = STEPS[self.current][2]
            if self.step_fraction is not None:
                f = self.step_fraction
            else:
                f = 1 - math.exp(-(time.monotonic() - self.step_started) / (w * 60))
            current = w * min(f, 0.97)
        fraction = min((done + current) / total, 0.99)
        return fraction, max(total - done - current, 0)

    def draw_bar(self, fraction):
        """A pill-shaped progress bar; with no fraction, a band that drifts back and forth."""
        self.bar.delete('all')
        # The canvas can reach past the window's right edge when the window is narrower than the screen asks
        # for: draw only within what's visible.
        visible = self.root.winfo_width() - (self.bar.winfo_rootx() - self.root.winfo_rootx()) - 28
        width = max(min(self.bar.winfo_width(), visible), 240); h = 12
        rounded(self.bar, 0, 1, width, h + 1, h / 2, T.track)
        if fraction is None:
            phase = time.monotonic() % 2.4 / 2.4
            band = width * 0.28
            x = (width - band) * (0.5 - 0.5 * math.cos(phase * 2 * math.pi))
            rounded(self.bar, x, 1, x + band, h + 1, h / 2, T.accent)
            return
        rounded(self.bar, 0, 1, max(h, width * fraction), h + 1, h / 2, T.accent)

    def draw_progress(self):
        if self.mode != 'running':
            return
        if self.operation == 'update':
            _, left = self.progress()
            self.run_subtitle.configure(text='About %d min left' % max(1, math.ceil(left)))
            self.note_label.configure(text=self.note)
            return
        is_cart = self.operation in CART_OPS
        fraction, left = (self.step_fraction, None) if is_cart else self.progress()
        self.draw_bar(fraction)
        elapsed = int(time.monotonic() - self.started)
        clock = '%d:%02d' % divmod(elapsed, 60)
        if is_cart:
            phase = self.plan.index(self.current) + 1 if self.current in self.plan else 1
            stats = f'Phase {phase} of {len(self.plan)}, {clock} elapsed'
            if self.transfer_progress is not None:
                done, total, units = self.transfer_progress
                stats += f'\n{done}/{total} {units}'
            self.stats.configure(text=stats)
        else:
            left_text = 'about %d min left' % max(1, math.ceil(left)) if fraction < 0.95 else 'finishing'
            if self.current == 'confirm' and time.monotonic() - self.step_started > 75:
                left_text = 'checking'
            self.stats.configure(text='%d%% done, %s elapsed, %s' % (int(fraction * 100), clock, left_text))
        key = self.current
        if key in STEPS:
            name, text, _ = STEPS[key]
            name = self.step_name(key)
            if key == 'fpga_chromagic' and self.operation not in ('install', 'update'):
                text = 'Writing the ChroMagic FPGA core.'
            if key == 'table' and self.operation == 'uninstall':
                text = 'Switching the MCU back to the firmware you had before.'
            self.now_title.configure(text=name)
            self.now_text.configure(text=text)
        self.note_label.configure(text=self.note)

    def on_line(self, line):
        """Turn tool output into progress and reassuring notes."""
        if line.startswith('Reading CHROMAGIC/'):
            self.note = 'Reading your SD card. Over Wi-Fi or USB this can take a minute.'; return
        m = re.search(r'^Progress: (\d+) of (\d+)(?: (.*))?', line)
        if m:
            done, total = int(m.group(1)), int(m.group(2))
            self.step_fraction = done / max(total, 1)
            if self.operation in CART_OPS:
                self.transfer_progress = (done, total, m.group(3) or '')
            return
        m = re.search(r'Read (\d+)% of the MCU flash', line)
        if m:
            self.step_fraction = int(m.group(1)) / 100; return
        m = re.search(r'Writing at 0x[0-9a-f]+\.\.\. \((\d+) ?%\)', line)
        if m and self.current in ('mcu', 'mcu_restore', 'table'):
            self.step_fraction = int(m.group(1)) / 100; return
        m = re.search(r'FPGA write at 0x[0-9a-f]+, attempt (\d+) of (\d+)', line)
        if m and int(m.group(1)) > 1:
            self.note = ('The FPGA write didn\'t verify on try %d, so it\'s trying again (%s of %s). This is normal: '
                         'it often takes a few tries.' % (int(m.group(1)) - 1, m.group(1), m.group(2)))
            self.step_started = time.monotonic(); return
        if re.search(r'Read at 0x[0-9a-f]+ failed', line):
            self.note = 'A few bytes got lost over USB, so that part is being read again. This is normal.'; return
        if 'MCU write at' in line and 'retrying' in line:
            self.note = 'The MCU write didn\'t verify, so it\'s being written again. That\'s safe.'; return
        if 'hasn\'t confirmed its version yet' in line:
            self.note = ('Waiting for the Chromatic to answer. This can take a few minutes the first time; '
                         'everything has already been written and checked.')
            self.step_fraction = None
            return
        if 'Waiting for the Chromatic to reconnect' in line:
            self.note = 'Waiting for the Chromatic to reconnect. The first time, Windows may set up drivers; this can take a minute or two.'

    # ---------- cartridge ----------
    def show_cartridge(self):
        """The Cartridge tab: how to reach the Chromatic and Read cart, or the editor once a cart was read."""
        if self.busy:
            return
        self.clear(); self.mode = 'cartridge'; self.set_tab('Cartridge')
        self.set_status('mid', 'Cartridge')
        state = getattr(self, 'cart', None)
        if state:
            return self.cart_editor(state)
        self.cart_route = getattr(self, 'cart_route', 'wifi')
        self.cart_route_picked = getattr(self, 'cart_route_picked', False)
        top = tk.Frame(self.screen, bg=T.bg); top.pack(fill='x', pady=(6, 0))
        self.cart_route_switch = Segmented(top, [(key, name) for key, name, _ in CART_ROUTES], self.cart_route,
                                           self.pick_cart_route, font=self.f_small)
        self.cart_route_switch.pack(side='right', anchor='n', pady=(6, 0))
        words = tk.Frame(top, bg=T.bg); words.pack(side='left', fill='x', expand=True)
        self.label(words, 'Cartridge', self.f_display, T.ink).pack(anchor='w')
        self.label(words, 'Put Game Gear, Master System, NES, Lynx and Game Boy games on a rewritable Game Boy cart: '
                   'a ModRetro cart or most flash carts. A Chromatic with Project Halcyon lists them under Games > '
                   'Cartridge and plays them, even without an SD card. First the whole cart is copied to this '
                   'computer as a backup.', self.f_small, T.dim, wrap=560).pack(anchor='w', pady=(2, 0))
        self.cart_route_note = self.label(self.screen, '', self.f_small, T.dim, wrap=820)
        self.cart_route_note.pack(anchor='w', pady=(10, 0))
        self.label(self.screen, 'Before you start, on the Chromatic', self.f_small_strong, T.ink).pack(anchor='w',
                                                                                                    pady=(12, 2))
        self.cart_steps = self.label(self.screen, '', self.f_small, T.mid, wrap=820)
        self.cart_steps.pack(anchor='w')
        self.wait_line = self.label(self.screen, '', self.f_small, T.flag, wrap=820)
        self.wait_line.pack(anchor='w', pady=(6, 8))
        self.cart_route_poll = object()
        self.cart_route_auto(self.cart_route_poll)
        self.ruled_row(self.screen, 'Read cart', 'Back up the ROM and any save memory, then open the cartridge editor.',
                       [('Read cart', self.begin_cart_read, 'primary')])
        self.ruled_row(self.screen, 'Restore a cart backup', 'Write a backup made here back onto the cart, exactly '
                       'as it was.', [('Choose…', self.begin_cart_restore, 'secondary')])
        self.rule(self.screen)
        links = tk.Frame(self.screen, bg=T.bg); links.pack(fill='x', pady=(12, 0))
        self.link(links, 'Backup history', self.show_cart_backup_history, T.accent, self.f_small, T.ink).pack(side='left')
        self.fit_window()

    def pick_cart_route(self, key):
        self.cart_route, self.cart_route_picked = key, True
        self.draw_cart_routes()

    def cart_route_auto(self, poll):
        """Until a route is picked by hand: USB when one Chromatic is plugged in, else Wi-Fi. Re-checked while the
        route screen shows, so plugging in the cable switches it."""
        if poll is not self.cart_route_poll or self.mode != 'cartridge' or getattr(self, 'cart', None):
            return   # another copy of this screen, or it's gone
        if not self.cart_route_picked and not self.busy:
            try:
                ports = core.device_ports()
            except Exception:
                ports = []
            self.cart_route = 'usb' if len(ports) == 1 else 'wifi'
        self.draw_cart_routes()
        self.root.after(1500, self.cart_route_auto, poll)

    def draw_cart_routes(self):
        self.cart_route_switch.set(self.cart_route)
        self.cart_route_note.configure(text={key: note for key, _, note in CART_ROUTES}[self.cart_route])
        last = ('3. Open Settings > Wi-Fi & USB > Wi-Fi (USB transfers off) and turn it on. It shows an address and a code (0.3.0 and '
                'earlier: press A for the code). You\'ll type both here.' if self.cart_route == 'wifi' else
                '3. Press Menu and open Settings > Wi-Fi & USB: turn Wi-Fi off and USB transfers on. Plug it into this '
                'computer with a USB cable.')
        self.cart_steps.configure(text='1. Put the cart in and switch the Chromatic on.\n2. Let it start the cart\'s '
                                  'Game Boy game or open the menu. Only the Game Boy side reaches the cart: if the '
                                  'cart starts a game for another system, switch off and on holding B to stay in the '
                                  'menu.\n' + last)

    def cart_connection(self):
        """On the UI thread: what cart_open needs, or None. USB: the port. Wi-Fi: the address and WEB CODE
        (asked once; the pairing is kept while Wi-Fi Files stays open)."""
        if getattr(self, 'cart_route', 'wifi') == 'wifi':
            if getattr(self, 'cart_wifi', None):
                return ('wifi', None)
            address = self.ask_text('Wi-Fi: step 1 of 2', 'On the Chromatic, in a Game Boy game, open '
                                             'Settings > Wi-Fi & USB > Wi-Fi\nand turn it on.\n\nType the address it shows.\nIt looks '
                                             'like 192.168.1.23', parent=self.root)
            if not address:
                return None
            code = self.ask_text('Wi-Fi: step 2 of 2', 'On the Chromatic, find the code on the Wi-Fi\nscreen (0.3.0 and earlier: press A to see it).'
                                          '\n\nType its 6 numbers:', parent=self.root)
            return ('wifi', (address, code)) if code else None
        try:
            ports = core.device_ports()
        except Exception:
            ports = []
        if len(ports) != 1:
            messagebox.showinfo('Connect your Chromatic', 'Plug your Chromatic into this computer with a USB cable, '
                                'switch it on (hold B as it starts if the cart starts a game for another system), then press '
                                'Menu and open Settings > Wi-Fi & USB: turn Wi-Fi off and USB transfers on. Then try again.')
            return None
        return ('usb', ports[0])

    def cart_open(self, connection):
        """From the worker: (close function, cart access)."""
        kind, detail = connection
        if kind == 'wifi':
            try:
                if detail:
                    self.cart_wifi = library.WifiTarget(*detail)
                return (lambda: None), cartridge.CartWifi(self.cart_wifi)
            except Exception as exc:
                self.cart_wifi = None   # ask again next time
                if '(401)' in str(exc):
                    raise ValueError('The Chromatic didn\'t accept the pairing. Wi-Fi Files may have restarted: '
                                     'try again and type the WEB CODE it shows now.') from None
                raise
        usb = library.UsbTarget(detail)
        try:
            return usb.close, cartridge.CartUsb(usb)
        except Exception as exc:
            usb.close()
            if 'INVALID_STATE' in str(exc):
                raise ValueError(cartridge.GB_SIDE_ONLY)
            if 'NOT_SUPPORTED' in str(exc):
                raise ValueError('This cart\'s flash chip isn\'t one the installer knows how to write. Nothing was '
                                 'changed.')
            if 'NOT_FOUND' in str(exc):
                raise ValueError('No cart answered. Check it\'s pushed all the way in, then try again.')
            raise

    def show_cart_backup_history(self):
        try:
            snapshots = cart_backups.list_save_snapshots(CART_BACKUPS)
        except OSError as exc:
            messagebox.showerror('Backup History', str(exc), parent=self.root)
            return

        win = tk.Toplevel(self.root)
        win.title('Backup history')
        win.configure(bg=T.bg)
        win.transient(self.root)
        self.label(win, 'Backup history', self.f_display, T.ink).pack(anchor='w', padx=22, pady=(18, 2))
        self.label(win, 'Every cart read makes a timestamped backup. Select one to export its save as a .sav file.',
                   self.f_body, T.mid, wrap=600).pack(anchor='w', padx=22, pady=(0, 6))
        if snapshots:
            frame = tk.Frame(win, bg=T.bg)
            frame.pack(fill='both', expand=True, padx=22, pady=(8, 4))
            card, box = self.list_card(frame, horizontal=True, selectmode='browse', font=self.f_body, width=68,
                                       height=12)
            card.pack(fill='both', expand=True)
            for entry in snapshots:
                stamp = datetime.datetime.fromtimestamp(entry.modified_ns / 1_000_000_000)
                box.insert('end', '%s    %s    %s' % (stamp.strftime('%Y-%m-%d %H:%M:%S'),
                                                     entry.source, entry.path.name))
            box.selection_set(0)
            box.focus_set()
        else:
            empty = self.card(win, padx=22, pady=(8, 4))
            self.label(empty, 'No cart backups yet', self.f_title_small, T.ink).pack(anchor='w')
            self.label(empty, 'Read a cart to make one. Backups are kept in:\n' + str(CART_BACKUPS),
                       self.f_body, T.mid, wrap=520).pack(anchor='w', pady=(4, 0))

        def export():
            selection = box.curselection()
            if not selection:
                return
            snapshot = snapshots[selection[0]]
            chosen = filedialog.asksaveasfilename(**_picker_text({
                'title': 'Export this save snapshot', 'parent': win, 'initialfile': snapshot.path.name,
                'defaultextension': '.sav', 'filetypes': [('Game save', '*.sav')],
            }))
            if not chosen:
                return
            try:
                cart_backups.export_save(snapshot, chosen)
            except FileExistsError:
                messagebox.showerror('Export save', 'That file already exists. Choose another name.', parent=win)
            except OSError as exc:
                messagebox.showerror('Export save', str(exc), parent=win)
            else:
                messagebox.showinfo('Save exported', str(chosen), parent=win)

        actions = tk.Frame(win, bg=T.bg)
        actions.pack(fill='x', padx=22, pady=(8, 18))
        self.button(actions, 'Close', win.destroy).pack(side='right')
        if snapshots:
            self.button(actions, 'Export save…', export, 'primary').pack(side='right', padx=(0, 8))

    def begin_cart_read(self):
        if self.busy:
            return
        port = self.cart_connection()
        if not port:
            return

        def work():
            library.emit('step', key='cart_connect')
            finish, cart = self.cart_open(port)
            try:
                if not cart.save_size:
                    library.emit('plan', steps=[key for key in PLANS['cart_read'] if key != 'cart_read_save'])
                library.emit('step', key='cart_read_rom')
                image = cart.read(lambda done, total: library.progress(done // 1024, total // 1024, 'KB read'))
                save = b''
                if cart.save_size:
                    library.emit('step', key='cart_read_save')
                    save = cart.read_save()
                library.emit('step', key='cart_release')
            except BaseException:
                self.cart_done(cart, finish, failed=True); raise
            self.cart_done(cart, finish)
            library.emit('step', key='cart_backup')
            info = cartridge.parse(image)
            title = info.own_title or ('Chromatic-cart' if info.dedicated else 'cart')
            path = cart_backups.create_snapshot(CART_BACKUPS, image, save, title=title)
            print('Backup saved: %s%s' % (path, ' (+ %d KB save memory)' % (len(save) // 1024) if save else ''))
            library.emit('step', key='cart_editor')
            self.cart_loaded = {'image': image, 'info': info, 'backup': path, 'port': port, 'save': save,
                                'games': list(info.games), 'mode': self.cart_mode_of(info), 'own_art': info.own_art}
        self.cart_loaded = None
        self.cart_result = ''
        self.device_job('cartridge', lambda: self.run('cart_read', work, None, lock='cartridge'))

    @staticmethod
    def cart_done(cart, finish, failed=False):
        """End the cart session and the connection. After a failure, an error while closing must not
        replace the error that explains what went wrong."""
        try:
            return cart.close()
        except Exception:
            if not failed:
                raise
        finally:
            finish()

    @staticmethod
    def cart_mode_of(info):
        return 'keep' if info.own_title and not info.dedicated else 'magic'

    def cart_finished(self, error):
        if self.operation == 'cart_save_snapshot' and error is None:
            self.history.append('DONE: game save backup')
            return self.cart_finish_save_replacement()
        # A closing line, so a copied log says how it ended and how long it took.
        took = int(time.monotonic() - getattr(self, 'started', time.monotonic()))
        self.history.append('%s after %d:%02d: %s' % ('DONE' if error is None else 'STOPPED', took // 60, took % 60,
                                                     (self.cart_result or 'cart read') if error is None else error))
        if error is None and self.operation == 'cart_read' and self.cart_loaded:
            self.busy = True
            self.draw_steps()
            self.draw_progress()
            self.root.after_idle(self.open_loaded_cart)
            return
        if error is None:
            word, role = 'Done', 'up'
            lines = self.cart_result
            extra = ('On the Chromatic, turn Wi-Fi off, then open Games > Cartridge.'
                     if getattr(self, 'cart_route', 'usb') == 'wifi' else
                     'On the Chromatic, turn off USB transfers in Settings > Wi-Fi & USB, then open Games > Cartridge.')
        else:
            word, role = 'Stopped', 'down'
            phase = STEPS[self.current][0].lower() if self.current in STEPS else 'starting'
            lines = f'Stopped while {phase}. {error}'
            extra = ('Read the cartridge again to see what is on it, or restore a backup. Backups are in ' +
                     str(CART_BACKUPS))
        buttons = [('Open backups', lambda: self.open_folder(str(CART_BACKUPS)), 'secondary')] if CART_BACKUPS.is_dir() else []
        buttons += [('Copy log', self.copy_log, 'secondary'), ('Back to cartridge', self.show_cartridge, 'primary')]
        self.set_status(role, 'All done' if error is None else 'Stopped')
        self.result = {'word': word, 'role': role, 'lines': lines, 'extra': extra, 'buttons': buttons, 'note': None}
        self.show_result()

    def open_loaded_cart(self):
        self.cart = self.cart_loaded
        self.busy = False
        self.show_cartridge()
        self.set_status('up', 'Backup saved')

    # The editor: the cart's games, how full it gets, and Write to cart.
    def cart_editor(self, state):
        info = state['info']
        own = info.own_title
        what = own or ('Chromatic cart' if info.dedicated else 'no game of its own')
        top = tk.Frame(self.screen, bg=T.bg); top.pack(fill='x', pady=(6, 0))
        options = ([('keep', 'Keep it', 'Keep %s first: it still plays on any Game Boy. Added games are for the '
                     'Chromatic.' % own)] if own else []) + [
            ('replace', 'Own game', 'Put a Game Boy game of your choice first%s, so any Game Boy plays it. More '
             'games can still go on for the Chromatic.' % (' instead of %s' % own if own else '')),
            ('magic', 'Chromatic cart', 'Only games for the Chromatic, behind a title card. With one game, it '
             'starts straight away.')]
        self.cart_mode_notes = {key: note for key, _, note in options}
        self.cart_mode_switch = Segmented(top, [(key, name) for key, name, _ in options], state['mode'],
                                          self.cart_set_mode, font=self.f_small)
        self.cart_mode_switch.pack(side='right', anchor='n', pady=(6, 0))
        words = tk.Frame(top, bg=T.bg); words.pack(side='left', fill='x', expand=True)
        self.label(words, '%g MB cart' % (info.capacity / 1048576), self.f_display, T.ink).pack(anchor='w')
        line = tk.Frame(words, bg=T.bg); line.pack(anchor='w', pady=(2, 0))
        self.label(line, '%s · backed up' % what, self.f_small, T.dim).pack(side='left')
        self.link(line, 'Open backup folder', lambda: self.open_folder(str(state['backup'].parent)), T.accent,
                  self.f_small, T.ink).pack(side='left', padx=(10, 0))
        self.cart_mode_row = self.cart_mode_note = self.label(self.screen, '', self.f_small, T.mid, wrap=820)
        self.cart_mode_note.pack(anchor='w', pady=(8, 0))
        # Own game: which one goes first, and whether its save chip is wiped (shown by draw_cart).
        self.cart_own_row = tk.Frame(self.screen, bg=T.bg)
        pick = tk.Frame(self.cart_own_row, bg=T.bg); pick.pack(fill='x')
        self.button(pick, 'Choose game…', self.cart_pick_own).pack(side='left')
        self.cart_own_label = self.label(pick, '', self.f_body, T.ink, wrap=560)
        self.cart_own_label.pack(side='left', padx=(12, 0))
        self.cart_save_box = CheckRow(self, self.cart_own_row, '', self.cart_toggle_clear, wrap=700, font=self.f_small)
        self.cart_save_box.pack(fill='x', pady=(10, 0))
        self.cart_clear_note = self.cart_save_box.text
        self.wait_line = self.label(self.screen, '', self.f_small, T.flag, wrap=820)
        self.wait_line.pack(anchor='w', pady=(4, 0))
        self.cart_games_title = self.label(self.screen, 'Games on the cart', self.f_small, T.dim)
        self.cart_games_title.pack(anchor='w', pady=(10, 4))
        self.rule(self.screen)
        games = tk.Frame(self.screen, bg=T.bg); games.pack(fill='x', pady=(6, 6))
        self.cart_list = tk.Listbox(games, activestyle='none', relief='flat', highlightthickness=0, borderwidth=0,
                                    bg=T.bg, fg=T.ink, selectbackground=T.accent, selectforeground=T.on_accent,
                                    exportselection=False, selectmode='extended', font=self.f_mono, height=5)
        bar = ScrollBar(games, self.cart_list.yview); self.cart_list.configure(yscrollcommand=bar.set)
        bar.pack(side='right', fill='y', padx=(8, 0))
        self.cart_list.pack(side='left', fill='both', expand=True)
        self.cart_empty = self.label(games, 'No games on the cart yet. Use Add games to put some on.', self.f_body,
                                     T.mid)
        self.rule(self.screen)
        buttons = tk.Frame(self.screen, bg=T.bg); buttons.pack(fill='x', pady=(10, 0))
        for text, command in [('Add games', self.cart_add_games), ('Replace ROM', self.cart_replace_rom),
                              ('Remove', self.cart_remove)]:
            self.button(buttons, text, command).pack(side='left', padx=(0, 8))
        for text, command in [('None', self.cart_clear_art), ('Pick', self.cart_pick_art), ('Find', self.cart_find_art)]:
            self.button(buttons, text, command).pack(side='right', padx=(8, 0))
        self.label(buttons, 'Box art', self.f_small, T.dim).pack(side='right')
        self.cart_note = self.label(self.screen, '', self.f_small, T.mid, wrap=820)
        self.cart_note.pack(anchor='w', pady=(8, 0))
        self.cart_bar_text = self.label(self.screen, '', self.f_small, T.mid)
        self.cart_bar_text.pack(anchor='w', pady=(14, 4))
        self.cart_bar = tk.Canvas(self.screen, height=20, bg=T.bg, highlightthickness=0); self.cart_bar.pack(fill='x')
        legend = tk.Frame(self.screen, bg=T.bg); legend.pack(fill='x', pady=(4, 0))
        self.cart_legend = []
        for text, role in [('Box art', 'ink'), ('Games', 'accent'), (own or 'Cart program', 'dim')]:
            name = self.label(legend, text, self.f_small, T.mid); name.pack(side='right', padx=(0, 14))
            swatch = tk.Canvas(legend, width=12, height=12, bg=T.bg, highlightthickness=0)
            rounded(swatch, 0, 0, 12, 12, 3, T[role]); swatch.pack(side='right', padx=(0, 6))
            self.cart_legend.append(name)
        self.label(self.screen, 'Saves and states without an SD card', self.f_small, T.mid).pack(anchor='w', pady=(10, 4))
        self.store_bar = tk.Canvas(self.screen, height=20, bg=T.bg, highlightthickness=0); self.store_bar.pack(fill='x')
        self.store_bar_text = self.label(self.screen, '', self.f_small, T.mid, wrap=820)
        self.store_bar_text.pack(anchor='w', pady=(4, 0))
        bottom = tk.Frame(self.screen, bg=T.bg); bottom.pack(fill='x', pady=(16, 0))
        self.cart_write_button = self.button(bottom, 'Write to cart', self.begin_cart_write, 'primary')
        self.cart_write_button.pack(side='right')
        for i, (text, command) in enumerate([('Backup history', self.show_cart_backup_history),
                                             ('Restore a cart backup', self.begin_cart_restore),
                                             ('Read again', self.begin_cart_read), ('Close cart', self.cart_forget)]):
            if i:
                self.label(bottom, '·', self.f_small, T.dim).pack(side='left', padx=6)
            self.link(bottom, text, command, T.accent, self.f_small, T.ink).pack(side='left')
        for canvas in (self.cart_bar, self.store_bar):
            canvas.bind('<Configure>', lambda e: self.draw_cart())
        self.screen.after(50, self.draw_cart)
        self.fit_window()

    def cart_forget(self):
        self.drop_device_job()
        self.cart = None
        self.show_cartridge()

    def cart_changed(self):
        """After an edit in the cart editor: a job waiting for the device was for the cart as it was, so it is
        dropped (the user presses Write again), then the editor is drawn."""
        self.drop_device_job()
        self.draw_cart()

    def cart_set_mode(self, mode):
        self.cart['mode'] = mode
        if mode == 'replace' and not self.cart.get('own_rom'):
            self.cart_pick_own()
        self.cart_changed()
        self.cart_drop_first_copies()

    def cart_pick_own(self):
        path = ask_open_filename(title='Choose the Game Boy or Game Boy Color game to put first on the cart',
                                 filetypes=[('Game Boy games', '*.gb *.gbc *.zip'), ('All files', '*')])
        if not path:
            return
        found = [(n, load) for n, load, _ in library.collect_games([path]) if n.lower().endswith(('.gb', '.gbc'))]
        if not found:
            messagebox.showinfo('Not a Game Boy game', 'Choose a .gb or .gbc file (or a zip with one in it).')
            return
        name, load = found[0]
        try:
            image, title, notes = cartridge.own_game(load(), self.cart_save_size())
        except cartridge.CartError as exc:
            messagebox.showinfo('That game can\'t go first on the cart', str(exc))
            return
        self.cart['own_rom'] = {'name': name, 'image': image, 'title': title, 'notes': notes}
        self.cart['own_art'] = None   # the old game's box art doesn't fit the new one
        self.cart['mode'] = 'replace'
        self.cart.setdefault('clear_save', True)
        self.cart_changed()
        self.cart_drop_first_copies()

    def cart_first(self):
        """The Game Boy game that goes first on the cart (KEEP IT or OWN GAME), or None."""
        state = self.cart
        if state['mode'] == 'replace':
            return (state.get('own_rom') or {}).get('image')
        if state['mode'] == 'keep':
            return state['image'][:state['info'].own_size]
        return None

    def cart_is_first(self, data):
        first = self.cart_first()
        return bool(first) and 0x150 <= len(data) <= len(first) and first[:len(data)] == data

    def cart_drop_first_copies(self):
        """An added game that is the cart's own game would be on the cart twice (and listed twice)."""
        copies = [g for g in self.cart['games'] if self.cart_is_first(g.data)]
        if copies:
            self.cart['games'] = [g for g in self.cart['games'] if g not in copies]
            self.cart_changed()
            messagebox.showinfo('Already the cart\'s own game', '%s is the game that goes first on the cart, so it '
                                'was taken out of the added games (it would be on the cart twice).' %
                                ', '.join(g.name for g in copies))

    def cart_toggle_clear(self):
        self.cart['clear_save'] = not self.cart.get('clear_save', True)
        self.cart_changed()

    def cart_save_size(self):
        return len(self.cart.get('save') or b'') or 32768

    def cart_target(self, state=None):
        """(image or None, error text): the cart as it would be written."""
        if state is None:
            state = self.cart
        info = state['info']
        try:
            if state['mode'] == 'magic':
                if not state['games']:
                    return None, 'Add at least one game.'
                return cartridge.build(info.capacity, state['games'], dedicated=True), ''
            if state['mode'] == 'replace':
                own = state.get('own_rom')
                if not own:
                    return None, 'Choose the Game Boy game to put first on the cart (Choose game…).'
                return cartridge.build(info.capacity, state['games'], own_image=own['image'],
                                       own_art=state.get('own_art')), ''
            return cartridge.build(info.capacity, state['games'], own_image=state['image'],
                                   own_art=state.get('own_art')), ''
        except cartridge.CartFull as exc:
            return None, str(exc)
        except cartridge.CartError as exc:
            return None, str(exc)

    def draw_segments(self, canvas, parts, total, colours):
        """A pill-shaped bar split into parts (label, kind, size), coloured by kind."""
        canvas.delete('all')
        width = max(canvas.winfo_width(), 400)
        y0, y1, r = 2, 18, 8
        rounded(canvas, 0, y0, width, y1, r, T.track)
        x, n = 0, 0
        for label, kind, size in parts:
            w = width * size / max(total, 1)
            if w <= 0:
                continue
            colour = colours.get(kind, T.dim)
            if kind == 'game':
                colour, n = (T.accent, T.accent_soft)[n % 2], n + 1   # tell neighbouring games apart
            canvas.create_rectangle(x, y0, min(x + w, width), y1, fill=colour, outline=T.bg)
            x += w
        # Round the ends: cover the square corners with the background colour.
        quarter = [(math.cos(math.radians(a)), math.sin(math.radians(a))) for a in range(0, 91, 10)]
        for cx, cy, sx, sy in ((r, y0 + r, -1, -1), (width - r, y0 + r, 1, -1),
                               (r, y1 - r, -1, 1), (width - r, y1 - r, 1, 1)):
            corner = [cx + sx * r, cy + sy * r]
            for c, sn in quarter:
                corner += [cx + sx * r * c, cy + sy * r * sn]
            canvas.create_polygon(corner, fill=T.bg, outline='')

    def draw_cart(self):
        if self.mode != 'cartridge' or not getattr(self, 'cart', None):
            return
        state = self.cart
        info = state['info']
        mode = state['mode']
        dedicated = mode == 'magic'
        self.cart_mode_switch.set(mode)
        self.cart_mode_note.configure(text=self.cart_mode_notes.get(mode, ''))
        own = state.get('own_rom')
        if mode == 'replace':
            self.cart_own_row.pack(fill='x', pady=(10, 0), after=self.cart_mode_row)
            self.cart_own_label.configure(text=('%s (%s)' % (own['title'], own['name'])) if own else 'No game chosen yet.')
            on = state.get('clear_save', True)
            self.cart_save_box.set(on)
            old = info.own_title or 'the old game'
            new = own['title'] if own else 'the new game'
            self.cart_clear_note.configure(
                text=('Blank save. The cart\'s save chip still holds %s\'s save. Wipe it so %s starts with no save (the old one '
                      'is in your backup).' % (old, new)) if on else
                     ('Blank save is off. Keep the save chip as it is: %s will see %s\'s save data, which it may read as damaged.' %
                      (new, old)))
        else:
            self.cart_own_row.pack_forget()
        self.cart_games_title.configure(text='More games (for the Chromatic)' if mode == 'replace' else
                                        'Games on the cart' if mode == 'magic' else 'Added games (for the Chromatic)')
        self.cart_list.delete(0, 'end')
        # The game that goes first stays on the cart: show it as a fixed first row.
        first = ((own['title'], len(own['image'])) if mode == 'replace' and own else
                 (info.own_title, info.own_size) if mode == 'keep' else None)
        self.cart_list_offset = 1 if first else 0
        if first:
            self.cart_list.insert('end', '%-13s %7s  %s  %s' % ('Game Boy', '%d KB' % (first[1] // 1024),
                                                              'ART' if state.get('own_art') else '   ',
                                                              '%s  (first on the cart, stays)' % first[0]))
            self.cart_list.itemconfig(0, fg=T.accent)
        for g in state['games']:
            self.cart_list.insert('end', '%-13s %7s  %s  %s' % (g.system_name,
                                                                '%d KB' % (len(g.data) // 1024),
                                                                'ART' if g.art else '   ', g.name))
        if self.cart_list.size():
            self.cart_empty.place_forget()
        else:   # an empty list says what to do next
            self.cart_empty.place(x=4, y=4)
        own_size =len(own['image']) if mode == 'replace' and own else info.own_size
        self.cart_legend[2].configure(text='Title card' if dedicated else (own['title'] if mode == 'replace' and own
                                                                          else info.own_title or 'Cart program'))
        parts, used = cartridge.usage(info.capacity, state['games'], own=own_size, dedicated=dedicated,
                                      own_art=state.get('own_art'))
        colours = {'own': T.dim, 'stub': T.dim, 'directory': T.rule, 'game': T.accent, 'art': T.ink}
        self.draw_segments(self.cart_bar, parts[:-1], info.capacity, colours)
        free = info.capacity - used
        self.cart_bar_text.configure(
            text='Space · %d%% full, %.2f MB of %g MB used, %s' % (round(100 * used / info.capacity), used / 1048576,
                                                             info.capacity / 1048576,
                                                             '%d KB free' % (free // 1024) if free >= 0 else
                                                             '%d KB too much' % (-free // 1024)),
            fg=T.down if free < 0 else T.mid)
        store_parts, store = cartridge.store_usage(state['games'])
        self.draw_segments(self.store_bar, [(n, 'save', b) for n, b in store_parts], cartridge.STORE_BYTES,
                           {'save': T.flag if store > cartridge.STORE_BYTES else T.up})
        text = ('Up to %.2f of %.2f MB if every game saves and uses all 3 states%s' %
                (store / 1048576, cartridge.STORE_BYTES / 1048576,
                 ': without an SD card the newest saves could fail.' if store > cartridge.STORE_BYTES else
                 '. With an SD card in, saves go on the card.'))
        self.store_bar_text.configure(text=text, fg=T.flag if store > cartridge.STORE_BYTES else T.mid)
        target, problem = self.cart_target()
        changed = target is not None and target != state['image']
        if target is not None:
            steps = cartridge.plan(state['image'], target)
            moved = cartridge.plan_bytes(steps)
            note = ('Nothing to write yet.' if not changed else
                    'This write programs %d KB. %s' % (moved // 1024, 'With one game, the Chromatic starts '
                                                               'straight into it.' if dedicated and
                                                               len(state['games']) == 1 else ''))
        else:
            note = problem
        warn = mode == 'replace' and own and own['notes']
        if warn and target is not None:
            note = ' '.join(own['notes']) + ' ' + note
        self.cart_note.configure(text=note, fg=T.down if target is None else (T.flag if warn else T.mid))
        self.cart_write_button.set_text('Write to cart · %d KB' % (moved // 1024) if changed else 'Write to cart')
        self.cart_write_button.set_enabled(changed)

    def cart_selected(self):
        offset = getattr(self, 'cart_list_offset', 0)
        return [self.cart['games'][i - offset] for i in self.cart_list.curselection() if i >= offset]

    def cart_add_games(self):
        paths = list(ask_open_filenames(title='Choose games for the cart', filetypes=[
            ('Games', '*.gb *.gbc *.gg *.sms *.sg *.nes *.lnx *.lyx *.zip'), ('All files', '*')]))
        if not paths:
            return
        have = {g.name.lower() for g in self.cart['games']}
        added, skipped, first, refused = 0, [], [], []
        for name, load, _ in library.collect_games(paths):
            name = cartridge.short_name(name)
            if name.lower() in have:
                skipped.append(name)
                continue
            if Path(name).suffix.lower() in cartridge.SYSTEMS:
                data = load()
                if self.cart_is_first(data):
                    first.append(name)
                    continue
                problem = cartridge.nes_problem(data) if name.lower().endswith('.nes') else None
                if problem:
                    refused.append('%s: %s' % (name, problem))
                    continue
                self.cart['games'].append(cartridge.Game(name, data))
                have.add(name.lower()); added += 1
        self.cart_changed()
        if refused:
            messagebox.showinfo('Not added', 'The Chromatic can\'t run these NES games:\n\n' + '\n'.join(refused[:10]))
        if skipped:
            messagebox.showinfo('Already on the cart', 'These are already in the list:\n\n' + '\n'.join(skipped[:10]))
        if first:
            messagebox.showinfo('Already the cart\'s own game', '%s is the game that goes first on the cart, so it '
                                'isn\'t added again.' % ', '.join(first))

    def cart_own_selected(self):
        return getattr(self, 'cart_list_offset', 0) == 1 and 0 in self.cart_list.curselection()

    def cart_replace_rom(self):
        if self.busy:
            return
        chosen = self.cart_selected()
        own = self.cart_own_selected()
        if len(chosen) + own != 1:
            messagebox.showinfo('Replace ROM', 'Select one game on the cart first.')
            return
        path = ask_open_filename(title='Choose the replacement ROM', filetypes=[
            ('Games', '*.gb *.gbc *.gg *.lnx *.lyx'), ('All files', '*')])
        if not path:
            return
        path = Path(path)
        state = self.cart
        draft = dict(state)
        try:
            data = path.read_bytes()
            if own:
                draft['own_rom'] = cart_replacement.replace_own_game(state['info'], state['image'], path.name,
                                                                   data, self.cart_save_size())
                draft['mode'] = 'replace'
            else:
                game = chosen[0]
                replacement = cart_replacement.replace_game(game, path.name, data)
                draft['games'] = [replacement if g is game else g for g in state['games']]
                if self.cart_is_first(data):
                    raise cartridge.CartError('This ROM is already the first game on the cart.')
        except (OSError, cartridge.CartError) as exc:
            messagebox.showerror('Could not replace ROM', str(exc))
            return
        target, problem = self.cart_target(draft)
        if target is None:
            messagebox.showerror('Could not replace ROM', problem)
            return
        if own:
            save_file = state['backup'].with_suffix('.sav')
            if save_file.is_file():
                keep = messagebox.askyesnocancel('Carry over cartridge save?',
                    'The first game’s cartridge save is backed up at\n%s\n\nKeep the cartridge save for this build? '
                    'Choose No to clear the cartridge’s save memory or Cancel to leave the draft alone. '
                    'Leave the game and let the Chromatic finish saving before writing.' % save_file)
            else:
                keep = True
            if keep is not None:
                state.update(own_rom=draft['own_rom'], mode='replace', clear_save=not keep)
                self.cart_changed()
            return
        self.cart_back_up_replacement(game, replacement)

    def cart_back_up_replacement(self, game, replacement):
        original = next((g for g in self.cart['info'].games if g.name == game.name), None)
        if original is None or original.data == replacement.data:
            self.cart_stage_replacement(game, replacement)
            return
        on_sd = messagebox.askyesnocancel('Where is the save for ' + game.name + '?',
            'Choose Yes to back up the game’s files from the SD card in your Chromatic. '
            'Choose No if the game uses the Chromatic’s internal storage. Leave the game and enter the menu first.')
        if on_sd is None:
            return
        if not on_sd:
            if messagebox.askokcancel('Keep the internal save?',
                    'This firmware gives the installer access to SD cards and cartridge save memory. '
                    'The console’s internal game save can stay under the existing game name. '
                    'Keep that save in place and queue the new ROM?', icon='warning'):
                self.cart_stage_replacement(game, replacement)
            return
        port = self.cart_connection()
        if not port:
            return
        names = self.cart_save_names()
        self.cart_save_replacement = None

        def work():
            library.emit('step', key='cart_connect')
            target = self.cart_save_target(port)
            try:
                library.emit('step', key='cart_read_sd')
                files = cart_game_saves.snapshot_game_saves(target, game.name, game_names=names)
                library.emit('step', key='cart_release')
            finally:
                target.close()
            library.emit('step', key='cart_backup')
            backup = cart_backups.create_game_snapshot(CART_BACKUPS, game.name,
                                                      {Path(p).name: data for p, data in files.items()})
            print('Save backup: %s' % backup if backup else 'No save files found for ' + game.name)
            self.cart_save_replacement = game, replacement, files, backup
            library.emit('step', key='cart_editor')

        self.cart_result = ''
        self.device_job('cartridge', lambda: self.run('cart_save_snapshot', work, None, lock='cartridge'))

    def cart_save_target(self, port):
        route, detail = port
        if route == 'usb':
            return library.UsbTarget(detail)
        if detail:
            self.cart_wifi = library.WifiTarget(*detail)
        return self.cart_wifi

    def cart_save_names(self):
        state = self.cart
        names = {g.name for g in state['info'].games + state['games']}
        if state['info'].own_title:
            first = cart_replacement.own_save_entry(state['image'])
            if not first.startswith('.'):
                names.add(first)
        return names

    def cart_finish_save_replacement(self):
        game, replacement, files, backup = self.cart_save_replacement
        self.cart_save_replacement = None
        self.show_cartridge()
        if files:
            keep = messagebox.askyesnocancel('Carry over the save?',
                'Backed up this game’s save files at\n%s\n\nChoose Yes to keep the save in place, No to clear '
                'the backed-up saves and states after the ROM is written, or Cancel to discard the replacement. '
                'Check that the new build '
                'supports the old save format before loading it. Old save states may be incompatible.' % backup)
            if keep is None:
                return
        else:
            keep = True
            messagebox.showinfo('No existing save', 'No save files for %s were found on the SD card.' % game.name)
        self.cart_stage_replacement(game, replacement, clear_files=None if keep else files, backup=backup)

    def cart_stage_replacement(self, game, replacement, clear_files=None, backup=None):
        state = self.cart
        i = next(i for i, current in enumerate(state['games']) if current is game)
        state['games'][i] = replacement
        resets = state.setdefault('game_save_resets', {})
        if clear_files:
            resets[game.name] = (clear_files, backup)
        else:
            resets.pop(game.name, None)
        self.cart_changed()
        self.cart_list.selection_set(i + self.cart_list_offset)
        self.cart_list.see(i + self.cart_list_offset)

    def cart_own_for_art(self):
        """(name, ROM) of the game that goes first, for a box art lookup, or None."""
        state, info = self.cart, self.cart['info']
        if state['mode'] == 'replace' and state.get('own_rom'):
            return state['own_rom']['name'], state['own_rom']['image']
        if state['mode'] == 'keep' and info.own_title:
            data = state['image'][:info.own_size]
            return info.own_title + ('.gbc' if data[0x143] == 0xc0 else '.gb'), data
        return None

    def cart_remove(self):
        chosen = self.cart_selected()
        if self.cart_own_selected() and not chosen:
            messagebox.showinfo('Remove games', 'The game that goes first stays on the cart. To change it, choose '
                                'Own game or Chromatic cart above.')
            return
        if not chosen:
            messagebox.showinfo('Remove games', 'Click a game in the list first (Shift or Ctrl/Cmd for several).')
            return
        self.cart['games'] = [g for g in self.cart['games'] if g not in chosen]
        resets = self.cart.get('game_save_resets', {})
        for game in chosen:
            resets.pop(game.name, None)
        self.cart_changed()

    def cart_pick_art(self):
        chosen = self.cart_selected()
        own = self.cart_own_selected() and not chosen and self.cart_own_for_art()
        if len(chosen) != 1 and not own:
            messagebox.showinfo('Pick box art', 'Click one game in the list first.')
            return
        path = ask_open_filename(title='Box art for ' + (own[0] if own else chosen[0].name),
                                 filetypes=[('Images', '*.png *.jpg *.jpeg *.bmp *.gif *.webp'), ('All files', '*')])
        if not path:
            return
        try:
            art = library.cover_bytes(Path(path).read_bytes())
            if own:
                self.cart['own_art'] = art
            else:
                chosen[0].art = art
        except Exception as exc:
            messagebox.showinfo('That image didn\'t work', 'It couldn\'t be read as an image: %s' % exc)
            return
        self.cart_changed()

    def cart_clear_art(self):
        if self.cart_own_selected():
            self.cart['own_art'] = None
        for g in self.cart_selected():
            g.art = None
        self.cart_changed()

    def cart_find_art(self):
        chosen = self.cart_selected()
        own_picked = self.cart_own_selected()
        todo = [g for g in (chosen or ([] if own_picked else self.cart['games'])) if not g.art]
        own = self.cart_own_for_art() if (own_picked or not chosen) and not self.cart.get('own_art') else None
        if own:   # the cart's own game too, so the menu shows it with a cover
            todo.append(cartridge.Game(own[0], own[1]))
        if not todo:
            messagebox.showinfo('Box art', 'Every game in the list already has box art.')
            return
        self.cart_note.configure(text='Looking for box art for %s…' % library.plural(len(todo), 'game'), fg=T.mid)
        found = {}

        def work():
            try:
                found.update(library.covers_for([(g.name, g.data) for g in todo], log=lambda *_: None))
            except Exception as exc:
                found['_error'] = str(exc)
            self.events.put(('cart_art', None))

        def done():
            for g in todo:
                if g.name in found:
                    if own and g.name == own[0] and g not in self.cart['games']:
                        self.cart['own_art'] = found[g.name]
                    else:
                        g.art = found[g.name]
            self.cart_changed()
            missing = [g.name for g in todo if g.name not in found]
            if '_error' in found:
                messagebox.showinfo('Box art', 'Couldn\'t reach the box art catalogue: %s' % found['_error'])
            elif missing:
                messagebox.showinfo('Box art', 'No box art was found for:\n\n' + '\n'.join(missing[:10]) +
                                    '\n\nUse Pick art… to choose an image yourself.')
        self.cart_art_done = done
        threading.Thread(target=work, daemon=True).start()

    def begin_cart_write(self):
        if self.busy:
            return
        target, problem = self.cart_target()
        if target is None:
            return
        state = self.cart
        steps = cartridge.plan(state['image'], target)
        moved = cartridge.plan_bytes(steps)
        erases = sum(step[0] == 'erase' for step in steps)
        before = {g.name for g in state['info'].games}
        after = {g.name for g in state['games']}
        lines = ['Add: ' + n for n in sorted(after - before)] + ['Remove: ' + n for n in sorted(before - after)]
        replaced = cart_replacement.changed_games(state['info'].games, state['games'])
        reset_choices = state.get('game_save_resets', {})
        game_resets = [(name, *reset_choices[name]) for name in replaced if name in reset_choices]
        lines += ['Replace ROM: ' + name + (' (start fresh using its save backup)' if name in reset_choices else '')
                  for name in replaced]
        own = state.get('own_rom')
        if state['mode'] == 'magic' and state['info'].own_title:
            lines.insert(0, 'Replace %s with the Chromatic title card' % state['info'].own_title)
        clear = state['mode'] == 'replace' and state.get('clear_save', True)
        replace_own = state['mode'] == 'replace' and own is not None
        if replace_own:
            lines.insert(0, 'Put %s first%s' % (own['title'], ' (instead of %s)' % state['info'].own_title
                                                 if state['info'].own_title else ''))
            if clear:
                lines.insert(1, 'Wipe the cart\'s save chip (%s\'s save is in your backup)' % (state['info'].own_title or 'the old'))
        listing = '\n'.join('• ' + l for l in lines[:10]) + ('\n…and %d more' % (len(lines) - 10) if len(lines) > 10 else '')
        if not messagebox.askyesno('Write to the cart?', (listing + '\n\n' if listing else '') +
                                   'This erases %d flash blocks and programs %d KB. Your backup is saved in:\n%s\n\n'
                                   'Keep the Chromatic on and connected until it says DONE. Continue?' %
                                   (erases, moved // 1024, state['backup'].parent), icon='warning'):
            return
        port = self.cart_connection()
        if not port:
            return
        save = b'\xff' * self.cart_save_size() if clear else None
        self.cart_write_run('cart_write', state['image'], target, port, check=True, save=save,
                            backup_own=replace_own, game_resets=game_resets)

    def begin_cart_restore(self):
        if self.busy:
            return
        path = ask_open_filename(title='Choose a cart backup', initialdir=str(CART_BACKUPS) if CART_BACKUPS.is_dir() else None,
                                 filetypes=[('Cart backups', '*.bin'), ('All files', '*')])
        if not path:
            return
        image = Path(path).read_bytes()
        info = cartridge.parse(image)
        what = info.own_title or ('a Chromatic cart' if info.dedicated else 'a cart')
        save_path = Path(path).with_suffix('.sav')
        save = save_path.read_bytes() if save_path.is_file() else None
        if not messagebox.askyesno('Restore this backup?', '%s\n\n%g MB, %s, %s%s.\n\nEverything on the cart is '
                                   'replaced by this backup. Continue?' % (Path(path).name, len(image) / 1048576, what,
                                   library.plural(len(info.games), 'added game'),
                                   ', and its %d KB save memory' % (len(save) // 1024) if save else ''), icon='warning'):
            return
        port = self.cart_connection()
        if not port:
            return
        self.cart_write_run('cart_restore', None, image, port, check=False, save=save)

    @staticmethod
    def cart_summary(info, operation, rewritten, save_written):
        """The DONE screen's sentence: what is on the cart now."""
        games = library.plural(len(info.games), 'game')
        if info.dedicated:
            what = 'is a Chromatic cart with %s%s' % (games, ', which starts at power-on' if len(info.games) == 1
                                                        else '')
        elif info.own_title:
            what = 'has ' + info.own_title + (' plus %s for the Chromatic' % games if info.games else
                                              ' and no added games')
        else:
            what = 'has %s for the Chromatic' % games
        if operation == 'cart_restore':
            text = ('The ROM already matched the backup. ' if not rewritten else
                    'Restored the ROM from the backup. ') + 'The cart %s.' % what
            return text + (' Its save was restored.' if save_written else '')
        now = 'is now ' + what[3:] if what.startswith('is ') else 'now ' + what
        text = 'ROM written. ' if rewritten else 'The ROM was already up to date. '
        return text + 'The cart %s.' % now + (' Its save was cleared.' if save_written else '')

    def cart_check_game_resets(self, port, game_resets, clear=False):
        files = self.cart_save_target(port)
        try:
            for name, expected, backup in game_resets:
                if clear:
                    try:
                        cart_game_saves.clear_game_saves(files, expected, game_name=name)
                    except (OSError, ValueError, library.UsbError, library.WifiError) as exc:
                        raise ValueError('The ROM was written, but starting fresh for %s stopped. '
                                         '%s Save backup: %s' % (name, exc, backup)) from exc
                elif cart_game_saves.snapshot_game_saves(files, name, game_names=self.cart_save_names()) != expected:
                    raise ValueError('The SD card save for %s changed after backup. Use REPLACE ROM again '
                                     'to back up the latest files before starting fresh.' % name)
        finally:
            files.close()

    def cart_write_run(self, operation, current, target, port, check, save=None, backup_own=False, game_resets=()):
        phases = list(CART_WRITE_STEPS)
        if backup_own:
            phases[2:2] = ['cart_read_save', 'cart_backup']
        if game_resets:
            phases = ['cart_check_sd', *phases, 'cart_clear_sd']

        def work():
            if phases != CART_WRITE_STEPS:
                library.emit('plan', steps=phases)
            if game_resets:
                library.emit('step', key='cart_check_sd')
                self.cart_check_game_resets(port, game_resets)
            library.emit('step', key='cart_connect')
            finish, cart = self.cart_open(port)
            write_save = save is not None and bool(cart.save_size)
            try:
                if cart.capacity != len(target):
                    raise ValueError('This cart holds %g MB, but the image is %g MB.' %
                                     (cart.capacity / 1048576, len(target) / 1048576))
                blocks = range(0, len(target), cartridge.ERASE_BLOCK)
                library.emit('step', key='cart_check')
                if check:
                    # A new full-cart backup pairs the cached image with fresh save memory, so verify all
                    # ROM blocks for that backup. Routine writes check their touched blocks and block 0.
                    steps = cartridge.plan(current, target)
                    touched = [s[1] for s in steps if s[0] != 'keep']
                    checked_blocks = blocks if backup_own else sorted(set([0] + touched))
                    if not cart.matches(current, checked_blocks):
                        raise ValueError('The cart isn\'t the one that was read (or it changed since). Nothing '
                                         'was written: press Back to cartridge, then Read again.')
                else:
                    # A restore: compare every block's checksum and rewrite only the ones that differ.
                    differ = [o for o in blocks if cart.crc(o, cartridge.ERASE_BLOCK) !=
                              cartridge.crc32(target[o:o + cartridge.ERASE_BLOCK])]
                    steps = [('erase', o, [o + b for b in range(0, cartridge.ERASE_BLOCK, cartridge.BLOCK)
                                           if target[o + b:o + b + cartridge.BLOCK] != b'\xff' * cartridge.BLOCK])
                             for o in differ]
                    touched = differ
                skipped = set()
                if not touched:
                    skipped.update(('cart_write', 'cart_verify'))
                if not write_save:
                    skipped.add('cart_write_save')
                if backup_own and not cart.save_size:
                    skipped.update(('cart_read_save', 'cart_backup'))
                if skipped:
                    library.emit('plan', steps=[key for key in phases if key not in skipped])
                if backup_own and cart.save_size:
                    library.emit('step', key='cart_read_save')
                    fresh_save = cart.read_save()
                    if len(fresh_save) != cart.save_size:
                        raise ValueError('The cartridge returned an incomplete save backup. The ROM was not written.')
                    library.emit('step', key='cart_backup')
                    backup = cart_backups.create_snapshot(CART_BACKUPS, current, fresh_save,
                                                           title=cartridge.parse(current).own_title)
                    print('Backup saved: %s' % backup)
                    self.cart.update(backup=backup, save=fresh_save)
                if touched:
                    library.emit('step', key='cart_write')
                    total, done = max(1, cartridge.plan_bytes(steps)), 0
                    shown = lambda d, t: library.progress(d // 1024, t // 1024, 'KB written')
                    for step in steps:
                        if step[0] == 'keep':
                            continue
                        if step[0] == 'erase':
                            print('Erasing 64 KB at 0x%x' % step[1])
                            cart.erase(step[1])
                        done = cart.program_blocks(target, step[2], shown, done, total)
                    library.emit('step', key='cart_verify')
                    if not cart.matches(target, touched):
                        raise ValueError('The cart doesn\'t match what was written. Write it again, or restore your '
                                         'backup.')
                if write_save:
                    library.emit('step', key='cart_write_save')
                    print('Writing %d KB of save memory' % (cart.save_size // 1024))
                    saved_bytes = bytes(save[:cart.save_size]).ljust(cart.save_size, b'\xff')
                    cart.write_save(saved_bytes)
                library.emit('step', key='cart_release')
            except BaseException:
                self.cart_done(cart, finish, failed=True); raise
            games = self.cart_done(cart, finish)
            info = cartridge.parse(target)
            self.cart_result = self.cart_summary(info, operation, bool(touched), write_save)
            if save is not None and not write_save:
                self.cart_result += ' The Chromatic did not report any cartridge save memory.'
            if self.cart:
                self.cart.update({'image': target, 'info': info, 'games': list(info.games),
                                  'mode': self.cart_mode_of(info), 'own_rom': None, 'own_art': info.own_art})
                self.cart.pop('game_save_resets', None)
                if write_save:
                    self.cart['save'] = saved_bytes
            print('The Chromatic reads %s games on the cart.' % games)
            if game_resets:
                library.emit('step', key='cart_clear_sd')
                try:
                    self.cart_check_game_resets(port, game_resets, clear=True)
                except (OSError, ValueError, library.UsbError, library.WifiError) as exc:
                    raise ValueError('ROM verified on the cartridge. SD save cleanup stopped. %s' % exc) from exc
                self.cart_result += ' The selected SD saves were backed up and cleared.'
        self.cart_result = ''
        self.device_job('cartridge', lambda: self.run(operation, work, None, lock='cartridge'))

    # ---------- finished ----------
    def finished(self, error):
        self.busy = False
        self.tabs.set_enabled(True)
        if self.operation in ('update', 'backup', 'uninstall', 'restore'):
            # The Chromatic may have changed: the Update tab reads it again rather than show the old rows.
            self.device = self.read_port = self.read_error = None
            self.choice, self.reading = plan.Choice(), False
        if self.operation in LIBRARY:
            self.counts_cache = None   # count the card again
        if self.operation in CART_OPS:
            return self.cart_finished(error)
        stage = None
        try:
            stage = json.loads((Path(self.folder) / 'installation.json').read_text()).get('stage')
        except (OSError, ValueError, TypeError):
            pass
        folder = str(self.folder)
        unconfirmed = error is None and stage == 'complete_unconfirmed'
        if self.operation in LIBRARY:
            word, role = ('Done', 'up') if error is None else ('Stopped', 'down')
            if error is None:
                lines = self.library_result
                extra = {'folder': 'Next: eject the SD card, put it back in the Chromatic and open Games.',
                         'wifi': 'Next: turn Wi-Fi off on the Chromatic, then open Games.',
                         'usb': 'Next: turn USB transfers off on the Chromatic, then open Games.'}[self.route]
            else:
                lines = 'It stopped before finishing: ' + error
                extra = ('Nothing is lost: everything copied before it stopped is complete. Press Back to library '
                         'and run it again to carry on. Files already on the card are skipped.')
            if self.operation == 'covers':
                extra += '\n' + library.ART_CREDIT
            elif self.operation == 'cheats' or 'cheats ready' in lines:
                extra += '\n' + cheat_packs.CREDIT
            extra += '\nCopy log lists every file, and anything that wasn\'t found.'
            self.set_status(role, 'All done' if error is None else 'Stopped')
        elif error is None and not unconfirmed:
            word, role = 'Done', 'up'
            installed = 'Project Halcyon ' + core.RELEASE.removeprefix('halcyon-') + ' is installed. Turn your Chromatic off and on once.'
            lines = {'install': installed,
                     'update': installed if self.update_plan.table else
                     'Your Chromatic is updated. Turn it off and on once.',
                     'backup': 'Your Chromatic is backed up. Nothing on it was changed.',
                     'uninstall': 'Project Halcyon is uninstalled. Turn your Chromatic off and on. To go all the way '
                                  'back to stock, use ModRetro\'s updater next.',
                     'restore': 'Your backup is back on the Chromatic. Turn it off and on. To go all the way back to '
                                'stock, use ModRetro\'s updater next.'}[self.operation]
            if self.operation == 'restore':
                extra = ('A copy of what was on the Chromatic before the restore is in: ' + folder +
                         '\nYour original backup stays where it was. Keep both private (not in a cloud folder).')
            else:
                extra = 'Your backup is in: ' + folder + '\nKeep it somewhere safe and private (not a cloud folder).'
            self.set_status('up', 'All done')
        elif error is None:
            word, role = 'Almost done', 'flag'
            lines = ('Everything was written and verified. One last step: turn the Chromatic off and on, '
                     'wait for its menu, then press Check again.')
            extra = ('If it doesn\'t start, open the installer again and use ' + RESTORE_MENU + '. Backup: ' + folder)
            self.set_status('flag', 'Check your Chromatic')
        else:
            word, role = 'Stopped', 'down'
            lines = 'It stopped before finishing: ' + error
            again = 'press Update again' if self.operation in ('update', 'install') else 'try again'
            extra = ('Your Chromatic can be recovered. Unplug the USB cable, wait 5 seconds, plug it back in with '
                     'the Chromatic on, then ' + again + '. If it keeps stopping, use ' + RESTORE_MENU + ' and read '
                     '"Installation & recovery". Your backup: ' + folder)
            if self.unknown_firmware:   # refused before any write: Restore is not the next step
                extra = 'Nothing on your Chromatic was changed. Read "Installation & recovery" before you use Restore.'
            self.set_status('down', 'Stopped')
        buttons = []
        if unconfirmed:
            buttons.append(('Check again', self.check_again, 'primary'))
        if self.folder and Path(folder).is_dir():
            buttons.append(('Open folder', lambda: self.open_folder(folder), 'secondary'))
        buttons.append(('Copy log', self.copy_log, 'secondary'))
        if error is not None:
            buttons.append(('Help', lambda: webbrowser.open(DOCS), 'secondary'))
        if self.operation in LIBRARY:
            buttons.append(('Back to library', self.show_library, 'primary'))
        else:
            buttons.append(('Start over', self.start_over, 'secondary' if unconfirmed else 'primary'))
        rows = []
        if self.operation == 'update':   # the rows stay, each saying what happened to it
            for row in self.running_rows():
                if row.key != 'confirm':
                    status, ticked, _ = self.row_state(row.key, finished=True, error=error)
                    rows.append(replace(row, status=status, ticked=ticked, locked=False, reason='', warning=''))
        self.result = {'word': word, 'role': role, 'lines': lines, 'extra': extra, 'buttons': buttons, 'note': None,
                       'rows': rows}
        self.show_result()

    def show_result(self):
        """The Done, Almost done or Stopped screen, from self.result (so a light or dark switch can draw it
        again without running the end of the operation twice)."""
        r = self.result
        self.clear(); self.mode = 'finished'
        box = tk.Frame(self.screen, bg=T.bg); box.pack(fill='both', expand=True, pady=(24, 0))
        row = tk.Frame(box, bg=T.bg); row.pack(fill='x')
        badge = tk.Canvas(row, width=56, height=56, bg=T.bg, highlightthickness=0); badge.pack(side='left', anchor='n')
        badge.create_oval(2, 2, 54, 54, fill=T[r['role']], outline='')
        mark = T.on_accent
        if r['role'] == 'up':
            badge.create_line(17, 29, 25, 37, 40, 20, fill=mark, width=5, capstyle='round', joinstyle='round')
        elif r['role'] == 'down':
            badge.create_line(20, 20, 36, 36, fill=mark, width=5, capstyle='round')
            badge.create_line(36, 20, 20, 36, fill=mark, width=5, capstyle='round')
        else:
            badge.create_line(28, 15, 28, 32, fill=mark, width=5, capstyle='round')
            badge.create_oval(25, 38, 31, 44, fill=mark, outline='')
        words = tk.Frame(row, bg=T.bg); words.pack(side='left', fill='x', expand=True, padx=(18, 0))
        self.label(words, r['word'], self.f_hero, T[r['role']]).pack(anchor='w')
        self.label(words, r['lines'], self.f_body_big, T.ink, wrap=740).pack(anchor='w', pady=(6, 0))
        self.label(box, r['extra'], self.f_body, T.mid, wrap=820).pack(anchor='w', pady=(18, 0))
        self.recheck_note = self.label(box, '', self.f_body, T.flag, wrap=820)
        self.recheck_note.pack(anchor='w', pady=(8, 0))
        if r['note']:
            self.recheck_note.configure(text=r['note'][1], fg=T[r['note'][0]])
        self.row_widgets = {}
        if r.get('rows'):
            table = tk.Frame(box, bg=T.bg); table.pack(fill='x', pady=(16, 0))
            for row in r['rows']:
                self.rule(table)
                widget = TickRow(self, table, row, lambda key: None)
                widget.configure(cursor='arrow')
                widget.pack(fill='x')
                self.row_widgets[row.key] = widget
            self.rule(table)
        buttons = tk.Frame(box, bg=T.bg); buttons.pack(anchor='w', pady=(20, 0))
        for text, command, kind in r['buttons']:
            self.button(buttons, text, command, kind).pack(side='left', padx=(0, 10))

    def start_over(self):
        """Back to the Update tab, with a fresh read of the Chromatic."""
        self.device = self.read_port = self.read_error = None
        self.choice, self.reading = plan.Choice(), False
        self.show_update()

    def set_recheck_note(self, role, text):
        self.result['note'] = (role, text)
        self.recheck_note.configure(text=text, fg=T[role])

    def check_again(self):
        if self.busy:
            return
        if not core.DEVICE_LOCK.try_take('recheck'):
            held = DEVICE_BUSY.get(core.DEVICE_LOCK.owner(), 'Another job is using your Chromatic')
            self.set_recheck_note('flag', held + '. Wait until it finishes, then press Check again.')
            return
        self.busy = True
        self.set_recheck_note('mid', 'Asking the Chromatic. This can take up to a minute.')
        folder = self.folder

        def worker():
            try:
                ok, found = core.recheck(folder)
            except (OSError, ValueError) as exc:
                ok, found = False, str(exc)
            finally:
                core.DEVICE_LOCK.release('recheck')
            self.events.put(('recheck', (ok, found)))
        try:
            threading.Thread(target=worker, daemon=True).start()
        except BaseException:
            self.busy = False
            core.DEVICE_LOCK.release('recheck')
            raise

    def rechecked(self, result):
        ok, found = result
        if ok:
            self.log('Confirmed after the power cycle: ' + json.dumps(found))
            self.save_log(self.folder)
            self.finished(None)
        elif isinstance(found, dict):
            then = ('Turn it off and on, then press Update again.' if self.operation in ('update', 'install') else
                    'Try More > Uninstall or More > Restore a backup… on the Update tab again.')
            self.set_recheck_note('flag', 'The Chromatic answered, but with other versions: MCU %s, FPGA %s. %s'
                                  % (found.get('mcu'), found.get('fpga'), then))
        else:
            self.set_recheck_note('flag', 'No answer yet. Make sure it is switched on, plugged in and showing '
                                  'its menu, then press Check again.')

    def open_folder(self, folder):
        try:
            if sys.platform == 'win32':
                os.startfile(folder)
            elif sys.platform == 'darwin':
                subprocess.Popen(['open', folder])
            else:
                subprocess.Popen(['xdg-open', folder])
        except OSError:
            pass

    # ---------- plumbing ----------
    def log(self, text):
        if text and text.strip():
            line = text.rstrip()
            # Progress lines drive the bar; the saved/copied log keeps one per 10% (and the last).
            m = re.match(r'Progress: (\d+) of (\d+)', line)
            if m:
                done, total = int(m.group(1)), max(int(m.group(2)), 1)
                step = done * 10 // total
                if step != getattr(self, 'progress_logged', None) or done >= total:
                    self.progress_logged = step
                    self.history.append(line)
            else:
                self.history.append(line)
            self.events.put(('log', line))

    def copy_log(self):
        self.root.clipboard_clear()
        self.root.clipboard_append('\n'.join(self.history))

    def save_log(self, folder):
        """Keep a log on disk for every run, even one that stopped before the backup folder existed."""
        folder = Path(folder)
        target = folder / 'installer-log.txt' if folder.is_dir() else folder.parent / (folder.name + '-log.txt')
        try:
            target.write_text('\n'.join(self.history) + '\n', encoding='utf-8')
            self.log('Log saved: ' + str(target))
        except OSError:
            pass

    def poll(self):
        # Always come back: an error while handling one event must not leave the screen frozen for good.
        try:
            self.poll_events()
            self.layout_screen()   # a new or changed screen may need the scroll bar (its frame gets no event)
        finally:
            self.root.after(100, self.poll)

    def poll_events(self):
        changed = False
        while not self.events.empty():
            kind, payload = self.events.get()
            if kind == 'log' and self.mode == 'running':
                self.output.configure(state='normal'); self.output.insert('end', payload + '\n')
                self.output.see('end'); self.output.configure(state='disabled')
                self.on_line(payload); changed = True
            elif kind == 'event':
                name, data = payload
                if name == 'plan':
                    self.plan = list(data['steps'])
                elif name == 'step':
                    if self.current and self.current != data['key']:
                        self.done_steps.add(self.current)
                    if data['key'] not in self.plan:
                        self.plan.append(data['key'])
                    self.current = data['key']; self.step_started = time.monotonic()
                    self.step_fraction = None; self.note = ''
                    self.transfer_progress = None
                changed = True
            elif kind == 'pick':
                self.pick_games(*payload)
            elif kind == 'finished':
                self.finished(payload)
            elif kind == 'cart_art':
                if getattr(self, 'cart_art_done', None):
                    self.cart_art_done()
            elif kind == 'inspected':
                self.inspected(payload)
            elif kind == 'firmware':
                self.firmware_checked(payload)
            elif kind == 'recheck':
                self.busy = False
                if self.mode == 'finished':
                    self.rechecked(payload)
        if changed and self.mode == 'running':
            self.draw_steps(); self.draw_progress()
        if self.firmware_waiting is not None and not self.busy:
            self.apply_waiting_firmware()

    def animate(self):
        """The little bits of life: the pulsing step marker (twice a second), and the progress bar's swell and
        the end screen's waves (smoothly, about 16 times a second)."""
        self.tick += 1
        if self.mode == 'running':
            self.draw_steps(); self.draw_progress()
        self.root.after(450, self.animate)

    def animate_smooth(self):
        try:
            if self.mode == 'running' and self.operation != 'update':
                self.draw_bar(self.step_fraction if self.operation in CART_OPS else self.progress()[0])
        finally:
            self.root.after(60, self.animate_smooth)

    def close(self):
        if self.busy:
            messagebox.showinfo('Still working', 'Keep the installer open until it says Done or Stopped.'); return
        self.root.destroy()


def self_test():
    core.check_images()
    assert core.known_running(core.TARGET)
    import esptool, serial   # noqa: F401  (bundled dependencies)
    out = subprocess.run(core.esptool_command() + ['version'], capture_output=True, text=True, timeout=60).stdout
    assert 'esptool' in out, 'bundled esptool did not run: ' + out
    assert (ASSETS / 'halcyon-mark.png').is_file() and (ASSETS / 'halcyon-icon.png').is_file(), 'installer artwork missing'
    fpga.run(['--version'], print)
    import certifi   # noqa: F401  (cover downloads need its certificates in the packaged app)
    from PIL import Image
    png = io.BytesIO(); Image.new('RGB', (40, 30), (200, 30, 30)).save(png, 'PNG')
    assert len(library.cover_bytes(png.getvalue())) == library.COVER_BYTES, 'cover conversion failed'
    cheats = cheat_packs.load_index()   # bundled cheat list + the converter (mcu/tools/prepare_cheats.py)
    assert cheats.sources('GB', 'Tetris (World)'), 'cheat list missing'
    ffmpeg = library.find_ffmpeg()
    assert ffmpeg, 'bundled FFmpeg missing'
    out = subprocess.run([ffmpeg, '-hide_banner', '-version'], capture_output=True, text=True, timeout=60).stdout
    assert out.startswith('ffmpeg version'), 'bundled FFmpeg did not run: ' + out[:200]
    print(APP_NAME + ' ' + APP_VERSION + ' (installer core ' + core.INSTALLER_VERSION + ', MCU image ' + core.RELEASE + '): '
          'bundled firmware and dependencies OK')


def run_esptool(args):
    """Child-process entry point used by core.run_tool in the packaged app."""
    import esptool
    sys.argv = ['esptool'] + args
    code = 0
    try:
        esptool._main()
    except SystemExit as exc:
        code = exc.code if isinstance(exc.code, int) else (0 if exc.code is None else 1)
    except BaseException:
        import traceback
        traceback.print_exc()
        code = 1
    finally:
        sys.stdout.flush(); sys.stderr.flush()
        # Exit at once: closing the serial port during interpreter shutdown can hang on Windows.
        os._exit(code)


DEMO_SPEED = float(os.environ.get('DEMO_SPEED', '1'))   # --demo: shorter pauses below 1
DEMO_FAIL = '--fail' in sys.argv                           # --demo --fail: the pretend run stops at an FPGA write


def demo_device(stock=False):
    """The Chromatic --demo shows: Halcyon 1.2.0 with an older Game Boy core and the other cores current, and a
    backup from 14 Dec, so the 1.3.0 update is on screen. --demo-stock: a first install on stock firmware."""
    if stock:
        return plan.Device('stock', None, {}, '02:00:00:00:00:01', None)
    record = {core.SLOT_GB: '0' * 64, core.SLOT_GG: core.digest('fpga_gg'), core.SLOT_NES: core.digest('fpga_nes'),
              core.SLOT_LYNX: core.digest('fpga_lynx')}
    running = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1', 'chromatic': 'Halcyon 1.2.0 (ChroMagic)'}
    return plan.Device('three-systems', running, record, '02:00:00:00:00:01', '14 Dec')


def demo_work(speed=1.0, fail=False, steps=None):
    """A pretend run for screenshots and UI checks: no device is touched."""
    pause = lambda s: time.sleep(s * speed)
    steps = steps or ['check', 'backup', 'mcu', 'fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb', 'confirm']
    core.emit('plan', steps=steps)
    for key in steps:
        core.emit('step', key=key)
        if key == 'check':
            print('Device versions: {"mcu": "vhalcyon-1.2.0", "fpga": "50.1"}'); pause(2)
        elif key == 'backup':
            for pct in range(0, 101, 4):
                print(f'Read {pct}% of the MCU flash.'); pause(0.4)
                if pct == 36:
                    print('Read at 0x170000 failed (Corrupt data); reconnecting and retrying (attempt 1 of 6).')
        elif key in ('mcu', 'table'):
            for pct in range(0, 101, 5):
                print(f'Writing at 0x{0x260000 + pct * 0x3000:08x}... ({pct} %)'); pause(0.2)
        elif key.startswith('fpga_'):
            print('FPGA write at 0x000000, attempt 1 of 12…'); pause(3)
            if key == 'fpga_chromagic':
                print('Verification failed at 196609'); print('FPGA write at 0x000000, attempt 2 of 12…'); pause(3)
            if fail:
                raise ValueError('The FPGA write did not finish. (demo)')
        else:
            pause(3)


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):   # a cp1252 console or redirect must not crash on device output
        try:
            stream.reconfigure(errors='replace')
        except (AttributeError, ValueError, OSError):
            pass
    if len(sys.argv) > 1 and sys.argv[1] in ('--demo', '--demo-stock'):
        # The Update tab with a pretend Chromatic; Update, Back up only and Uninstall pretend too.
        App(demo=demo_device(stock=sys.argv[1] == '--demo-stock')).root.mainloop()
    elif len(sys.argv) > 1 and sys.argv[1] == '--esptool':
        run_esptool(sys.argv[2:])
    elif len(sys.argv) == 6 and sys.argv[1] == '--read-flash':
        # Child process used by core.read_flash: --read-flash PORT OFFSET SIZE OUT
        code = 0
        try:
            core.read_flash_session(sys.argv[2], int(sys.argv[3], 16), int(sys.argv[4], 16), sys.argv[5])
        except BaseException as exc:
            print('A fatal error occurred: ' + str(exc), flush=True)
            code = 2
        sys.stdout.flush()
        os._exit(code)
    elif len(sys.argv) == 3 and sys.argv[1] == '--status':
        # Read-only diagnostic: app.py --status PORT. Prints what the console says and the parsed versions.
        try:
            print('VERSIONS:', json.dumps(core.version(sys.argv[2], trace=lambda s: print(s, flush=True))))
        except ValueError as exc:
            print('NO VERSION:', exc)
    elif len(sys.argv) > 1 and sys.argv[1] == '--library':
        try:
            sys.exit(library.main(sys.argv[2:]))
        except (ValueError, OSError) as exc:
            print('ERROR: ' + str(exc), flush=True)
            sys.exit(1)
    elif '--self-test' in sys.argv:
        self_test()
    elif sys.argv[1:2] and sys.argv[1] in ('--install', '--uninstall', '--restore') and (
            len(sys.argv) == 4 or sys.argv[1] == '--restore' and sys.argv[4:] == ['--allow-unknown']):
        # Command-line mode for hardware testing: app.py --install|--uninstall PORT BACKUP_DIR,
        # or app.py --restore path/to/mcu-backup.bin NEW_FOLDER [--allow-unknown]
        try:
            if sys.argv[1] == '--restore' and len(sys.argv) == 4:
                risk = core.connected_restore_risk(Path(sys.argv[3]).parent)
                if risk:
                    raise ValueError(risk + ' To restore anyway, add --allow-unknown. Nothing was written.')
            getattr(core, sys.argv[1][2:])(sys.argv[2], sys.argv[3], print)
        except (ValueError, OSError) as exc:
            print('ERROR: ' + str(exc), flush=True)
            sys.exit(1)
    else:
        window = App()
        window.start_firmware()
        window.root.mainloop()
