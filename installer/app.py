import contextlib, datetime, io, json, math, os, queue, re, subprocess, sys, threading, time, webbrowser
from pathlib import Path
try:
    import tkinter as tk
    from tkinter import messagebox, filedialog, simpledialog, font as tkfont
except ImportError:   # command-line mode does not need a window
    tk = None
import core, fpga, library, cartridge, cart_backups
import cart_game_saves, cart_replacement, cheat_packs

APP_NAME = 'Project Halcyon Installer'
HALCYON = 'https://github.com/callmemitch27/Project-Halcyon'
DOCS = HALCYON + '/blob/main/docs/recovery.md'
SOURCE = HALCYON
ISSUES = HALCYON + '/issues/new'
MAGIC_TRICK = 'https://github.com/agentichunter-blip/magic-trick'
MAGIC_TRICK_KOFI = 'https://ko-fi.com/ryansag'
CHROMAGIC = 'https://github.com/cursedtoast2/ChroMagic'
# Until Project Halcyon has a firmware release, the bundled firmware is Magic Trick's. Say so wherever it matters.
FIRMWARE = 'Magic Trick 1.0 beta'
FIRMWARE_NOTE = ('Installs ' + FIRMWARE + ' firmware (MCU ' + core.RELEASE + '), the base Halcyon builds on. '
                 'Project Halcyon builds are coming.')
ASSETS = Path(getattr(sys, '_MEIPASS', Path(__file__).parent)) / 'assets'

# Halcyon palette: a calm sea at dusk, with the kingfisher's blue and orange used sparingly.
BG, PANEL, PANEL_2, LINE, LINE_2 = '#0b1419', '#111e25', '#182a33', '#223640', '#2f4a57'
INK, MUTED, FAINT = '#e9f1f4', '#98adb7', '#5f7682'
ACCENT, ACCENT_HOVER, ACCENT_INK, BLUE = '#3bb3e0', '#6cc8ea', '#06202b', '#1f6f91'
GREEN, AMBER, RED, LILAC = '#4fcca3', '#f2a65a', '#ef6b6b', '#86d3c7'   # LILAC: seafoam, the library's colour
SUN = '#f28c4a'

# Steps the core reports (core.emit), with a short label, what's happening in plain words,
# and a rough duration in minutes used for the progress bar and the time-left estimate.
STEPS = {
    'check': ('Check', 'Making sure your Chromatic is connected and the firmware files are intact.', 0.5),
    'backup': ('Back up', 'Saving a full copy of your MCU, so you can always go back. This is the longest step.', 6),
    'precopy': ('Safety copy', 'Saving a copy of what is on the MCU right now, just in case.', 6),
    'mcu': ('MCU app', 'Writing the Magic Trick app to the MCU.', 1.5),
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
    'restore': ['check', 'precopy', 'fpga_chromagic', 'mcu_restore', 'confirm'],
    'games': ['lib_scan', 'lib_copy'],
    'covers': ['lib_scan', 'art_match', 'art_write'],
    'cheats': ['lib_scan', 'cheat_fetch', 'cheat_write'],
    'previews': ['lib_scan', 'vid_write'],
    'remove': ['lib_scan', 'lib_remove'],
}
TITLES = {'install': 'Installing', 'uninstall': 'Uninstalling', 'restore': 'Restoring',
          'games': 'Adding games', 'covers': 'Getting box art', 'cheats': 'Getting cheats', 'previews': 'Adding clips',
          'remove': 'Removing games'}
LIBRARY = ('games', 'covers', 'cheats', 'previews', 'remove')
# How the library reaches the SD card: key, label, speed note.
ROUTES = [('folder', 'Card reader', 'Fastest. Take the SD card out of the Chromatic and put it in this computer.'),
          ('wifi', 'Wi-Fi', 'No cable needed. On the Chromatic, open Settings, then Wi-Fi Files.'),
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


def documents_folder():
    """The Documents folder the file manager shows (on Windows it may be moved, e.g. into OneDrive)."""
    if sys.platform == 'win32':
        try:
            import ctypes
            from ctypes import wintypes

            class GUID(ctypes.Structure):
                _fields_ = [('Data1', wintypes.DWORD), ('Data2', wintypes.WORD), ('Data3', wintypes.WORD),
                            ('Data4', ctypes.c_ubyte * 8)]
            # FOLDERID_Documents {FDD39AD0-238F-46AF-ADB4-6C85480369C7}
            folder = GUID(0xFDD39AD0, 0x238F, 0x46AF, (ctypes.c_ubyte * 8)(0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7))
            path = ctypes.c_wchar_p()
            if ctypes.windll.shell32.SHGetKnownFolderPath(ctypes.byref(folder), 0, None, ctypes.byref(path)) == 0:
                try:
                    return Path(path.value)
                finally:
                    ctypes.windll.ole32.CoTaskMemFree(path)
        except Exception:
            pass
    return Path.home() / 'Documents'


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


def rounded(canvas, x0, y0, x1, y1, r, fill, **kw):
    return canvas.create_polygon(rounded_points(x0, y0, x1, y1, r), smooth=True, fill=fill, outline='', **kw)


class PixelButton(tk.Canvas if tk else object):
    """A rounded button that looks the same on every platform (native buttons ignore colours on macOS).
    It acts when the mouse button is released over it (on_click), or on Return/space when focused.
    The name is historical: it was a pixel-font button in Magic Trick's installer."""
    KINDS = {   # fill, text, hover fill
        'primary': (ACCENT, ACCENT_INK, ACCENT_HOVER),
        'secondary': (PANEL_2, INK, LINE_2),
        'danger': (RED, '#2a0a0d', '#f48a8a'),
        'quiet': (None, ACCENT, None),   # text only, for small inline actions
    }

    def __init__(self, master, text, command, font, kind='primary', **kw):
        self.fill, self.ink, self.hover_fill = self.KINDS[kind]
        self.kind, self.text, self.font = kind, text, tkfont.Font(root=master, font=font)
        pad_x, pad_y = (4, 2) if kind == 'quiet' else (16, 9)
        self.w = self.font.measure(text) + 2 * pad_x
        self.h = self.font.metrics('linespace') + 2 * pad_y
        super().__init__(master, width=self.w, height=self.h, bg=master.cget('bg'), highlightthickness=0,
                         borderwidth=0, cursor='hand2', takefocus=1, **kw)
        self.command, self.enabled, self.hovered, self.focused = command, True, False, False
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
        if self.kind == 'quiet':
            colour = (ACCENT_HOVER if self.hovered else self.ink) if self.enabled else FAINT
        else:
            if self.focused and self.enabled:
                rounded(self, 0, 0, w, h, 9, INK)
            fill = (self.hover_fill if self.hovered else self.fill) if self.enabled else PANEL
            inset = 2 if self.focused and self.enabled else 0
            rounded(self, inset, inset, w - inset, h - inset, 8 - inset, fill)
            colour = self.ink if self.enabled else FAINT
        self.create_text(w / 2, h / 2, text=self.text, font=self.font, fill=colour)

    def set_hover(self, on):
        self.hovered = on and self.enabled
        self.draw()

    def set_focus(self, on):
        self.focused = on
        self.draw()

    def invoke(self):
        if self.enabled:
            self.command()

    def set_enabled(self, enabled):
        self.enabled = enabled
        if not enabled:
            self.hovered = False
        self.configure(cursor='hand2' if enabled else 'arrow')
        self.draw()


class Indicator(tk.Canvas if tk else object):
    """The round (radio) or square (check) mark in front of an option."""
    def __init__(self, master, kind='radio', size=18):
        super().__init__(master, width=size, height=size, bg=master.cget('bg'), highlightthickness=0, borderwidth=0)
        self.kind, self.size, self.on, self.colour = kind, size, False, ACCENT
        self.draw()

    def set(self, on, colour=ACCENT):
        self.on, self.colour = on, colour
        self.configure(bg=self.master.cget('bg'))
        self.draw()

    def draw(self):
        self.delete('all')
        s = self.size
        if self.kind == 'radio':
            self.create_oval(1, 1, s - 1, s - 1, outline=self.colour if self.on else LINE_2, width=2)
            if self.on:
                self.create_oval(5, 5, s - 5, s - 5, fill=self.colour, outline='')
        else:
            rounded(self, 0, 0, s, s, 5, self.colour if self.on else LINE_2)
            if not self.on:
                rounded(self, 2, 2, s - 2, s - 2, 3, self.master.cget('bg'))
            else:
                self.create_line(s * 0.26, s * 0.52, s * 0.43, s * 0.7, s * 0.76, s * 0.3, fill=ACCENT_INK,
                                 width=2.2, capstyle='round', joinstyle='round')


class OptionTile(tk.Frame if tk else object):
    """A selectable card: a radio mark, a name and a short note. Clicking anywhere on it picks it."""
    def __init__(self, app, master, name, note, command, note_fg=MUTED, wrap=230):
        super().__init__(master, bg=PANEL, highlightthickness=1, highlightbackground=LINE, cursor='hand2')
        head = tk.Frame(self, bg=PANEL); head.pack(fill='x', padx=14, pady=(12, 0))
        self.mark = Indicator(head); self.mark.pack(side='left')
        self.name = app.label(head, name, app.f_title_small, INK); self.name.pack(side='left', padx=(9, 0))
        self.note = app.label(self, note, app.f_small, note_fg, wrap=wrap)
        self.note.pack(anchor='w', padx=14, pady=(6, 12))
        self.parts = (self, head, self.mark, self.name, self.note)
        for w in self.parts:
            on_click(w, lambda e: command())
        self.selected = None

    def set(self, on, colour=ACCENT):
        if on == self.selected:
            return
        self.selected = on
        bg = PANEL_2 if on else PANEL
        for w in self.parts:
            w.configure(bg=bg)
        self.configure(highlightbackground=colour if on else LINE)
        self.mark.set(on, colour)
        self.name.configure(fg=INK if on else MUTED)


class CheckRow(tk.Frame if tk else object):
    """A checkbox and its sentence; clicking either toggles it."""
    def __init__(self, app, master, text, command, wrap=760, font=None):
        super().__init__(master, bg=master.cget('bg'), cursor='hand2')
        self.mark = Indicator(self, 'check'); self.mark.pack(side='left', anchor='n', pady=(1, 0))
        self.text = app.label(self, text, font or app.f_body_strong, INK, wrap=wrap)
        self.text.pack(side='left', padx=(10, 0))
        for w in (self, self.mark, self.text):
            on_click(w, lambda e: command())

    def set(self, on, text=None, colour=ACCENT):
        self.mark.set(on, colour)
        if text is not None:
            self.text.configure(text=text)


class App:
    def __init__(self):
        self.root = tk.Tk()
        self.root.title(APP_NAME)
        self.root.geometry('920x720'); self.root.minsize(840, 660)
        self.root.configure(bg=BG)
        try:
            self.icon = tk.PhotoImage(file=str(ASSETS / 'halcyon-icon.png'))
            self.root.iconphoto(True, self.icon)
        except tk.TclError:
            self.icon = None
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
        self.f_tiny = (body, 11)
        self.f_mono = (mono, 11)
        self.events = queue.Queue(); self.busy = False; self.history = []
        self.operation = None; self.folder = None; self.tick = 0
        self.cart = None   # the cart read in the Cartridge tab
        core.EVENT_HOOK = lambda kind, data: self.events.put(('event', (kind, data)))

        self.build_header()
        self.build_footer()   # packed before the screen so a short window squeezes the screen, not the footer
        self.build_scroller()
        self.show_home()
        self.root.protocol('WM_DELETE_WINDOW', self.close)
        self.root.after(100, self.poll)
        self.root.after(200, self.animate)
        self.root.after(250, self.animate_smooth)

    # ---------- shared pieces ----------
    def label(self, master, text='', font=None, fg=INK, bg=None, wrap=0, **kw):
        return tk.Label(master, text=text, font=font or self.f_body, fg=fg, bg=bg or master['bg'],
                        wraplength=wrap, justify='left', anchor='w', **kw)

    def button(self, master, text, command, kind='secondary'):
        return PixelButton(master, text, command, self.f_button, kind)

    def link(self, master, text, command, fg=MUTED, font=None, hover=ACCENT):
        link = self.label(master, text, font or self.f_small, fg, cursor='hand2')
        on_click(link, lambda e: command())
        link.bind('<Enter>', lambda e: link.configure(fg=hover))
        link.bind('<Leave>', lambda e: link.configure(fg=fg))
        return link

    def eyebrow(self, master, text, colour=ACCENT, pady=(16, 7)):
        """A small capitalised section heading."""
        row = tk.Frame(master, bg=master['bg']); row.pack(fill='x', pady=pady)
        self.label(row, text.upper(), self.f_eyebrow, colour).pack(side='left')
        tk.Frame(row, bg=LINE, height=1).pack(side='left', fill='x', expand=True, padx=(12, 0), pady=(2, 0))
        return row

    def card(self, master, accent=None, bg=PANEL, **pack):
        """A flat panel with a hairline edge; accent adds a coloured strip down its left side.
        Returns the frame to put things in."""
        outer = tk.Frame(master, bg=bg, highlightthickness=1, highlightbackground=LINE)
        outer.pack(**({'fill': 'x', 'pady': 5} | pack))
        if accent:
            tk.Frame(outer, bg=accent, width=4).pack(side='left', fill='y')
        return outer

    def action_card(self, master, title, text, title_colour=INK, accent=None, wrap=560, **pack):
        """A card with a title and a sentence on the left; returns (card, the frame for buttons on the right)."""
        tile = self.card(master, accent, **pack)
        words = tk.Frame(tile, bg=PANEL); words.pack(side='left', fill='x', expand=True, padx=18, pady=13)
        self.label(words, title, self.f_title, title_colour).pack(anchor='w')
        self.label(words, text, self.f_body, MUTED, wrap=wrap).pack(anchor='w', pady=(4, 0))
        buttons = tk.Frame(tile, bg=PANEL); buttons.pack(side='right', padx=(0, 18))
        return tile, buttons, words

    def column_cards(self, master, cards, stripe=False):
        """Cards side by side, each with a title, a sentence and a button under them. Returns {key: button}."""
        row = tk.Frame(master, bg=master['bg']); row.pack(fill='x', pady=5)
        buttons = {}
        for column, (key, title, text, colour, label, command) in enumerate(cards):
            row.columnconfigure(column, weight=1, uniform='cards')
            tile = tk.Frame(row, bg=PANEL, highlightthickness=1, highlightbackground=LINE)
            tile.grid(row=0, column=column, sticky='nsew', padx=(0 if column == 0 else 5, 5 if column < len(cards) - 1 else 0))
            if stripe:
                tk.Frame(tile, bg=colour, height=3).pack(fill='x')
            head = tk.Frame(tile, bg=PANEL); head.pack(fill='x', padx=(18, 14), pady=(12, 0))
            self.label(head, title, self.f_title, colour).pack(side='left')
            buttons[key] = self.button(head, label, command)
            buttons[key].pack(side='right')
            self.label(tile, text, self.f_body, MUTED, wrap=370).pack(anchor='w', padx=18, pady=(2, 14))
        return buttons

    def notice(self, master, text, colour=AMBER, title=None, wrap=780):
        """A tinted note with a coloured edge: warnings (amber) and information (blue)."""
        box = self.card(master, colour, bg=PANEL)
        inner = tk.Frame(box, bg=PANEL); inner.pack(side='left', fill='x', expand=True, padx=16, pady=11)
        if title:
            self.label(inner, title, self.f_title_small, colour).pack(anchor='w')
        self.label(inner, text, self.f_body, INK if title else MUTED, wrap=wrap).pack(anchor='w', pady=(3 if title else 0, 0))
        return inner

    def screen_title(self, title, back=None, colour=INK, subtitle=None, extra=()):
        """The heading row of a screen: title (and subtitle) on the left, BACK and other buttons on the right."""
        top = tk.Frame(self.screen, bg=BG); top.pack(fill='x', pady=(6, 4))
        words = tk.Frame(top, bg=BG); words.pack(side='left', fill='x', expand=True)
        heading = self.label(words, title, self.f_display, colour); heading.pack(anchor='w')
        if subtitle:
            self.label(words, subtitle, self.f_body_big, MUTED, wrap=640).pack(anchor='w', pady=(4, 0))
        if back:
            self.button(top, '← Back', back).pack(side='right', anchor='n', pady=(4, 0))
        for text, command in extra:
            self.button(top, text, command).pack(side='right', anchor='n', pady=(4, 0), padx=(0, 8))
        return heading

    def set_status(self, colour, text):
        """The pill in the header: a coloured dot and a few words about what's going on."""
        self.status_colour = colour
        self.status_dot.delete('all')
        self.status_dot.create_oval(2, 2, 10, 10, fill=colour, outline='')
        self.status_text.configure(text=text)

    def build_header(self):
        bar = tk.Frame(self.root, bg=BG)
        bar.pack(fill='x', padx=28, pady=(20, 0))
        try:
            self.logo = tk.PhotoImage(file=str(ASSETS / 'halcyon-mark.png'))
            tk.Label(bar, image=self.logo, bg=BG).pack(side='left', padx=(0, 14))
        except tk.TclError:
            self.logo = None
        words = tk.Frame(bar, bg=BG); words.pack(side='left')
        name = tk.Frame(words, bg=BG); name.pack(anchor='w')
        self.label(name, 'Project Halcyon', self.f_title, INK).pack(side='left')
        self.label(name, ' Installer', self.f_title, MUTED).pack(side='left')
        self.label(words, 'Version %s · bundles %s firmware' % (core.INSTALLER_VERSION, FIRMWARE), self.f_tiny,
                   FAINT).pack(anchor='w', pady=(2, 0))
        self.status_box = tk.Frame(bar, bg=PANEL, highlightthickness=1, highlightbackground=LINE)
        self.status_box.pack(side='right')
        self.status_dot = tk.Canvas(self.status_box, width=12, height=12, bg=PANEL, highlightthickness=0)
        self.status_dot.pack(side='left', padx=(12, 8), pady=8)
        self.status_text = self.label(self.status_box, '', self.f_small, INK, PANEL)
        self.status_text.pack(side='left', padx=(0, 14), pady=6)
        self.set_status(AMBER, 'Looking for your Chromatic…')
        tk.Frame(self.root, bg=LINE, height=1).pack(fill='x', padx=28, pady=(16, 0))

    def build_footer(self):
        bar = tk.Frame(self.root, bg=BG); bar.pack(fill='x', side='bottom', padx=28, pady=(8, 14))
        for text, command in [('Installation & recovery', lambda: webbrowser.open(DOCS)),
                              ('Source code', lambda: webbrowser.open(SOURCE)),
                              ('Credits', self.show_credits)]:
            self.link(bar, text, command).pack(side='left', padx=(0, 20))
        self.link(bar, 'Copy log', self.copy_log).pack(side='right')
        tk.Frame(self.root, bg=LINE, height=1).pack(fill='x', side='bottom', padx=28)

    def show_credits(self):
        """Who made what: Halcyon is a fork, and the installer and firmware it bundles are other people's work."""
        win = tk.Toplevel(self.root); win.title('Credits'); win.configure(bg=BG); win.transient(self.root)
        win.resizable(False, False)
        body = tk.Frame(win, bg=BG); body.pack(fill='both', expand=True, padx=24, pady=(20, 8))
        self.label(body, 'Credits', self.f_display, INK).pack(anchor='w')
        self.label(body, 'Project Halcyon is an independent community fork. It is not made, endorsed or supported '
                   'by ModRetro.', self.f_body, MUTED, wrap=520).pack(anchor='w', pady=(4, 6))
        for title, text, links in [
                ('Magic Trick by Ryan Sag', 'This installer, its safety checks and the firmware it installs today '
                 'come from Magic Trick (GPL-3.0). Halcyon starts from Magic Trick 1.0 beta.',
                 [('Magic Trick on GitHub', MAGIC_TRICK), ('Support Magic Trick\'s author', MAGIC_TRICK_KOFI)]),
                ('ChroMagic by CursedToast', 'The firmware Magic Trick is built on, and the ChroMagic 1.0.1 FPGA '
                 'image the installer uses for safe FPGA writes and uninstalls. The Windows and Linux FPGA '
                 'programmer comes from ChroMagician.', [('ChroMagic on GitHub', CHROMAGIC)]),
                ('ModRetro', 'Open-sourced the Chromatic\'s MCU firmware and FPGA design.', []),
                ('MiSTer cores and SameBoy', 'Game Boy, SMS / Game Gear, NES and Atari Lynx cores, and the boot '
                 'ROM sources.', []),
                ('Bundled tools', 'esptool, openFPGALoader and FFmpeg, each under its own license. Box art: '
                 'ScreenScraper via the MiSTer Artwork Pack by chipster6502. Cheats: the libretro cheat '
                 'database.', [])]:
            box = self.card(body)
            inner = tk.Frame(box, bg=PANEL); inner.pack(fill='x', padx=16, pady=12)
            self.label(inner, title, self.f_title_small, INK).pack(anchor='w')
            self.label(inner, text, self.f_small, MUTED, wrap=500).pack(anchor='w', pady=(3, 0))
            if links:
                row = tk.Frame(inner, bg=PANEL); row.pack(anchor='w', pady=(6, 0))
                for text, url in links:
                    self.link(row, text + ' ↗', lambda u=url: webbrowser.open(u), ACCENT,
                              hover=ACCENT_HOVER).pack(side='left', padx=(0, 16))
        self.label(body, 'Full provenance is in NOTICE and CREDITS.md in the source.', self.f_small, FAINT,
                   wrap=520).pack(anchor='w', pady=(8, 0))
        row = tk.Frame(win, bg=BG); row.pack(fill='x', padx=24, pady=(4, 18))
        self.button(row, 'Close', win.destroy).pack(side='right')
        self.link(row, 'Project Halcyon on GitHub ↗', lambda: webbrowser.open(HALCYON), ACCENT,
                  hover=ACCENT_HOVER).pack(side='left')
        win.bind('<Escape>', lambda e: win.destroy())

    def build_scroller(self):
        """self.screen sits in a canvas that scrolls when the window is shorter than the screen's content.
        The canvas asks for the content's size, so fit_window still grows the window to fit; when the
        window is taller, the screen is stretched to fill it, as before (logs and lists expand)."""
        holder = tk.Frame(self.root, bg=BG)
        holder.pack(fill='both', expand=True, padx=28, pady=(10, 0))
        self.scroller = tk.Canvas(holder, bg=BG, highlightthickness=0, borderwidth=0, yscrollincrement=16)
        self.scroll_bar = tk.Scrollbar(holder, orient='vertical', command=self.scroller.yview)
        self.scroller.configure(yscrollcommand=self.scroll_bar.set)
        self.scroller.pack(side='left', fill='both', expand=True)
        self.screen = tk.Frame(self.scroller, bg=BG)
        self.screen_item = self.scroller.create_window(0, 0, window=self.screen, anchor='nw')
        self.scroll_shown = False
        self.screen.bind('<Configure>', lambda e: self.layout_screen())
        self.scroller.bind('<Configure>', lambda e: self.layout_screen())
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

    # ---------- home ----------
    def show_home(self):
        self.clear(); self.mode = 'home'
        self.label(self.screen, 'Six systems, one Chromatic.', self.f_display, INK).pack(anchor='w', pady=(4, 0))
        self.label(self.screen, 'Game Boy, Game Boy Color, Game Gear, Master System, NES and Atari Lynx. '
                   'What would you like to do?', self.f_body_big, MUTED, wrap=840).pack(anchor='w', pady=(2, 10))
        warning = self.notice(self.screen, 'It rewrites your Chromatic\'s MCU and FPGA firmware, isn\'t made or '
                              'supported by ModRetro and may void your warranty. Read "Installation & recovery" first, '
                              'and keep the backup folder from your first install somewhere safe (not a cloud folder).',
                              AMBER, 'Beta firmware, installed at your own risk', wrap=800)
        if sys.platform == 'win32':
            self.label(warning, 'Windows: before your first install, install ModRetro\'s Chromatic Firmware Updater, '
                       'run its USB driver setup once, then close it completely.', self.f_body, MUTED,
                       wrap=780).pack(anchor='w', pady=(6, 0))
        self.consent = getattr(self, 'consent', False)
        self.check = CheckRow(self, warning, 'I\'ve backed up my SD card and I accept the risk',
                              self.toggle_consent, font=self.f_body_strong)
        self.check.pack(anchor='w', pady=(10, 0))
        self.draw_consent()
        self.eyebrow(self.screen, 'Firmware', pady=(14, 6))
        self.tiles = {}
        _, buttons, words = self.action_card(self.screen, 'Install or update', 'Put the firmware on your '
                                             'Chromatic, or update it. Works from stock or ChroMagic firmware. About '
                                             '15 minutes.', ACCENT, ACCENT, wrap=620)
        self.label(words, FIRMWARE_NOTE, self.f_small, FAINT, wrap=620).pack(anchor='w', pady=(4, 0))
        self.tiles['install'] = self.button(buttons, 'Install', lambda: self.begin('install'), 'primary')
        self.tiles['install'].pack(side='right')
        self.tiles.update(self.column_cards(self.screen, [
            ('uninstall', 'Uninstall', 'Back to the firmware you had before Magic Trick 1.0. ModRetro\'s updater '
             'can then take you to stock.', INK, 'Uninstall', lambda: self.begin('uninstall')),
            ('restore', 'Restore backup', 'Won\'t start, or something went wrong? Puts back the backup from your '
             'first install.', INK, 'Restore', lambda: self.begin('restore'))]))
        self.eyebrow(self.screen, 'Games and carts', pady=(14, 6))
        cards = [('library', 'SD card library', 'Add games, box art, cheats and clips to your SD card. No '
                  'firmware change, so no backup needed.', LILAC, 'Open', self.show_library)]
        if CARTRIDGE:
            cards.append(('cartridge', 'Cartridge', 'Put games for all six systems on a rewritable Game Boy cart, '
                          'with box art. They play without an SD card.',
                          AMBER, 'Open', self.show_cartridge))
        self.column_cards(self.screen, cards, stripe=True)
        self.refresh_device()
        self.fit_window()

    # ---------- SD card library ----------
    def show_library(self):
        if self.busy:
            return
        self.clear(); self.mode = 'library'
        self.set_status(LILAC, 'SD card library')
        self.route = getattr(self, 'route', 'folder')
        self.replace = getattr(self, 'replace', False)
        self.screen_title('SD card library', self.show_home, subtitle='Add games, box art, cheats and gameplay clips. '
                          'Everything goes in the right folder with the right name. Nothing on the card is deleted '
                          'unless you use Remove games.')
        self.eyebrow(self.screen, 'Step 1 · How to reach your SD card', LILAC)
        routes = tk.Frame(self.screen, bg=BG); routes.pack(fill='x')
        self.route_rows = {}
        for column, (key, name, note) in enumerate(ROUTES):
            routes.columnconfigure(column, weight=1, uniform='routes')
            tile = OptionTile(self, routes, name, note, lambda k=key: self.pick_route(k),
                              AMBER if key == 'usb' else MUTED)
            tile.grid(row=0, column=column, sticky='nsew', padx=(0 if column == 0 else 5, 0 if column == 2 else 5))
            self.route_rows[key] = tile
        self.draw_routes()
        self.eyebrow(self.screen, 'Step 2 · What to do', LILAC)
        for key, title, text, buttons in [
                ('games', 'Add games', 'Pick game files (.gb .gbc .gg .sms .nes .lnx) or a folder of them. Zip files are '
                 'fine. No need to sort them: each game is put in its system\'s folder for you.',
                 [('Files', 'files'), ('Folder', 'folder')]),
                ('covers', 'Get box art', 'Finds box art for every game on the card that has none yet. ' +
                 library.ART_CREDIT, [('Start', None)]),
                ('cheats', 'Get cheats', 'Adds Game Genie, GameShark and Action Replay cheats for every Game Boy, '
                 'Game Boy Color, Game Gear and NES game on the card that has some. Then press SELECT on a game. '
                 'New games get theirs when you add them.', [('Start', None)]),
                ('previews', 'Add gameplay clips', 'Pick video clips, 10 seconds or longer, or a folder of them. '
                 'Each clip needs the same name as its game, for example Tetris.mp4.',
                 [('Files', 'files'), ('Folder', 'folder')]),
                ('remove', 'Remove games', 'Pick games on the card to delete, with their box art and clips. Their '
                 'saves and save states stay on the card.', [('Choose', None)])]:
            _, row, words = self.action_card(self.screen, title, text, wrap=520)
            if key == 'previews':
                self.link(words, 'How do I get clips? →', self.clips_help, ACCENT, self.f_small,
                          ACCENT_HOVER).pack(anchor='w', pady=(6, 0))
            for label, pick in reversed(buttons):
                self.button(row, label, (lambda k=key, p=pick: self.begin_library(k, p)),
                            'primary' if key == 'covers' else 'secondary').pack(side='right', padx=(8, 0))
        self.replace_box = CheckRow(self, self.screen, 'Replace box art, clips and cheats already there',
                                    self.toggle_replace, font=self.f_body)
        self.replace_box.pack(anchor='w', pady=(12, 4))
        self.draw_replace()
        self.fit_window()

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
                '5. Come back here, press FOLDER next to ADD GAMEPLAY CLIPS, and pick the unzipped folder.\n\n'
                'The clips are already named like the games, so they match by themselves. Clips for games that '
                'aren\'t on your card are skipped. Your own recordings work too: 10 seconds or longer, named '
                'like the game.\n\nOpen emumovies.com now?')):
            webbrowser.open('https://emumovies.com')

    def pick_route(self, key):
        self.route = key
        self.draw_routes()

    def draw_routes(self):
        for key, tile in self.route_rows.items():
            tile.set(key == self.route, LILAC)

    def toggle_replace(self):
        self.replace = not self.replace
        self.draw_replace()

    def draw_replace(self):
        self.replace_box.set(self.replace, colour=LILAC)

    def begin_library(self, operation, pick):
        if self.busy:
            return
        sources = []
        if operation not in ('covers', 'cheats', 'remove'):
            if operation == 'games':
                kinds = [('Games', '*.gb *.gbc *.gg *.sms *.nes *.lnx *.lyx *.zip'), ('All files', '*')]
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
        self.run(operation, work, folder)

    def ask_games(self, games):
        """From the worker thread: show the game picker and wait for the user's choice ([] = cancel)."""
        answer = {'paths': [], 'done': threading.Event()}
        self.events.put(('pick', (games, answer)))
        answer['done'].wait()
        return answer['paths']

    def pick_games(self, games, answer):
        """Pick games to delete: a filter box and a multi-select list, then a confirmation."""
        rows = sorted(((library.SYSTEM_NAMES.get(system, system), Path(path).name, path)
                       for path, _, system in games), key=lambda r: (r[0], r[1].lower()))
        win = tk.Toplevel(self.root); win.title('Remove games'); win.configure(bg=BG); win.transient(self.root)
        self.label(win, 'Remove games', self.f_display, INK).pack(anchor='w', padx=20, pady=(18, 2))
        self.label(win, 'Pick the games to delete. Click to select or unselect; you can pick several. Type to filter.',
                   self.f_body, MUTED, wrap=620).pack(anchor='w', padx=20, pady=(0, 10))
        search = tk.StringVar()
        entry = tk.Entry(win, textvariable=search, font=self.f_body_big, bg=PANEL, fg=INK, insertbackground=INK,
                         relief='flat', highlightthickness=1, highlightbackground=LINE_2, highlightcolor=ACCENT)
        entry.pack(fill='x', padx=20, ipady=6)
        frame = tk.Frame(win, bg=BG); frame.pack(fill='both', expand=True, padx=20, pady=10)
        box = tk.Listbox(frame, selectmode='multiple', activestyle='none', font=self.f_body, width=70, height=18,
                         bg=PANEL, fg=INK, selectbackground=RED, selectforeground='#2a0a0d', relief='flat',
                         highlightthickness=1, highlightbackground=LINE, exportselection=False)
        bar = tk.Scrollbar(frame, command=box.yview); box.configure(yscrollcommand=bar.set)
        box.pack(side='left', fill='both', expand=True); bar.pack(side='right', fill='y')
        count = self.label(win, '', self.f_body_strong, MUTED); count.pack(anchor='w', padx=20)
        picked, shown = set(), []

        def refresh(*_):
            words = search.get().lower().split()
            shown[:] = [r for r in rows if all(w in (r[0] + ' ' + r[1]).lower() for w in words)]
            box.delete(0, 'end')
            for i, (system, name, path) in enumerate(shown):
                box.insert('end', '  %-15s %s' % (system, name))
                if path in picked:
                    box.selection_set(i)
            count.configure(text='%d selected' % len(picked), fg=RED if picked else MUTED)

        def toggled(_):
            visible = {r[2] for r in shown}
            chosen = {shown[i][2] for i in box.curselection()}
            picked.difference_update(visible - chosen); picked.update(chosen)
            count.configure(text='%d selected' % len(picked), fg=RED if picked else MUTED)

        def finish(paths):
            answer['paths'] = paths; answer['done'].set()
            win.grab_release(); win.destroy()

        def delete():
            if not picked:
                return
            names = [r[1] for r in rows if r[2] in picked]
            listing = '\n'.join('• ' + n for n in names[:8]) + ('\n…and %d more' % (len(names) - 8) if len(names) > 8 else '')
            if messagebox.askyesno('Delete %s?' % library.plural(len(names), 'game'),
                                   'These will be deleted from the SD card, with their box art and clips:\n\n' +
                                   listing + '\n\nThis can\'t be undone. Saves and save states stay on the card.',
                                   icon='warning', parent=win):
                finish([r[2] for r in rows if r[2] in picked])

        search.trace_add('write', refresh); box.bind('<<ListboxSelect>>', toggled)
        row = tk.Frame(win, bg=BG); row.pack(anchor='e', padx=20, pady=(4, 18))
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
            return (lambda: library.FolderTarget(root)), root
        if self.route == 'wifi':
            address = self.ask_text('Wi-Fi: step 1 of 2', 'On the Chromatic, open Settings, then Wi-Fi '
                                             'Files.\n\nType the address it shows.\nIt looks like 192.168.1.23',
                                             parent=self.root)
            if not address:
                return None, None
            code = self.ask_text('Wi-Fi: step 2 of 2', 'On the Chromatic, press A to see the WEB CODE.'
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
                                   'go on, on the Chromatic:\n1. Turn Wi-Fi off.\n2. Turn USB TRANSFERS on.\n\n'
                                   'Continue over USB?'):
            return None, None
        port = ports[0]
        return (lambda: library.UsbTarget(port)), None

    def ask_text(self, title, prompt, parent=None):
        """A one-line question in the installer's own style (Tk's simpledialog fails on some Mac Tk builds)."""
        win = tk.Toplevel(self.root); win.title(title); win.configure(bg=BG); win.transient(self.root)
        win.resizable(False, False)
        self.label(win, title, self.f_title, INK).pack(anchor='w', padx=22, pady=(18, 0))
        self.label(win, prompt, self.f_body, MUTED, wrap=460).pack(anchor='w', padx=22, pady=(6, 12))
        value = tk.StringVar()
        entry = tk.Entry(win, textvariable=value, font=self.f_body_big, bg=PANEL, fg=INK, insertbackground=INK,
                         relief='flat', highlightthickness=1, highlightbackground=LINE_2, highlightcolor=ACCENT)
        entry.pack(fill='x', padx=22, ipady=6)
        answer = {'text': None}

        def finish(text):
            answer['text'] = text
            win.grab_release(); win.destroy()
        row = tk.Frame(win, bg=BG); row.pack(anchor='e', padx=22, pady=(16, 18))
        self.button(row, 'Cancel', lambda: finish(None)).pack(side='left', padx=(0, 10))
        self.button(row, 'OK', lambda: finish(value.get().strip() or None), 'primary').pack(side='left')
        entry.bind('<Return>', lambda e: finish(value.get().strip() or None))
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

    def toggle_consent(self):
        self.consent = not self.consent
        self.draw_consent()

    def draw_consent(self):
        self.check.set(self.consent, colour=GREEN)

    def refresh_device(self):
        """Home screen only: show whether a Chromatic is connected. Listing ports doesn't touch the device."""
        if self.mode != 'home':
            return
        try:
            ports = core.device_ports()
        except Exception:
            ports = []
        self.ports = ports
        if len(ports) == 1:
            dot, text = GREEN, 'Chromatic connected · ' + Path(ports[0]).name
        elif len(ports) > 1:
            dot, text = AMBER, 'Unplug all but one Chromatic'
        else:
            dot, text = AMBER, 'Plug in and switch on your Chromatic'
        self.set_status(dot, text)
        for key in ('install', 'uninstall'):
            self.tiles[key].set_enabled(len(ports) == 1)
        self.tiles['restore'].set_enabled(len(ports) <= 1)
        if not getattr(self, 'refresh_pending', False):
            self.refresh_pending = True
            self.root.after(1500, self.refresh_again)

    def refresh_again(self):
        self.refresh_pending = False
        self.refresh_device()

    # ---------- starting an operation ----------
    def begin(self, operation):
        if self.busy:
            return
        if not self.consent:
            messagebox.showinfo('Before you start', 'Tick the box under the beta warning first: you understand the risk, backed '
                                'up your SD card, and will keep the Chromatic on and plugged in.'); return
        if operation == 'restore':
            return self.begin_restore()
        if len(self.ports) != 1:
            messagebox.showinfo('Project Halcyon', 'Connect one Chromatic and switch it on first.'); return
        parent = ask_directory(title='Choose where to keep your private device backup')
        if not parent:
            return
        service = core.cloud_service(parent)
        if service and not messagebox.askyesno('Project Halcyon', (
                'This folder looks like it syncs to ' + service + '.\n\nThe backup holds your Chromatic\'s settings, '
                'including any saved Wi-Fi password, and would be uploaded there. A folder that stays on this '
                'computer (or a USB drive) is safer.\n\nUse this folder anyway?')):
            return
        if operation == 'install':
            question = ('Install Magic Trick ' + core.RELEASE + '?\n\nThe installer backs up your MCU first, then writes '
                        'Magic Trick. It takes about 15 minutes. Some steps retry a few times; that\'s normal. Keep '
                        'the Chromatic on and plugged in. Your SD card isn\'t touched.')
        else:
            question = ('Uninstall Magic Trick?\n\nThe installer backs up your MCU, puts back the ChroMagic FPGA and '
                        'switches back to the firmware you had before Magic Trick 1.0. About 10 minutes. To return '
                        'fully to stock afterwards, use ModRetro\'s official updater.')
        if not messagebox.askyesno('Project Halcyon', question):
            return
        port = self.ports[0]
        folder = Path(parent) / ('Halcyon-backup-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
        self.run(operation, lambda: getattr(core, operation)(port, folder, self.log), folder)

    def begin_restore(self):
        """Recovery: put back the backup made before Magic Trick was first installed. Works without
        a USB serial port, because the FPGA (which provides it) is repaired first."""
        chosen = ask_open_filename(
            title='Choose mcu-backup.bin from your FIRST Magic Trick install',
            filetypes=[('MCU backup', '*.bin'), ('All files', '*')])
        if not chosen:
            return
        try:
            _, app = core.check_restore_backup(chosen)
        except (OSError, ValueError) as exc:
            messagebox.showerror('Project Halcyon', str(exc)); return
        if not messagebox.askyesno('Project Halcyon', (
                'Restore this backup?\n\nUse this if install, update or uninstall can\'t finish, or the Chromatic '
                'no longer starts. The installer writes the ChroMagic FPGA, then puts back your saved MCU flash '
                '(application ' + app + ' and your settings). About 15 minutes. Keep the Chromatic on and plugged '
                'in. Your SD card isn\'t touched.\n\nTo return fully to stock afterwards, use ModRetro\'s '
                'official updater.')):
            return
        folder = Path(chosen).parent.parent / ('Halcyon-restore-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
        self.run('restore', lambda: core.restore(chosen, folder, self.log), folder)

    # ---------- running ----------
    def run(self, operation, work, folder):
        self.busy, self.operation, self.folder = True, operation, folder
        self.plan = list(PLANS[operation]); self.current = None; self.done_steps = set()
        self.step_started = self.started = time.monotonic(); self.step_fraction = None; self.note = ''
        self.transfer_progress = None
        self.history = [APP_NAME + ' ' + core.INSTALLER_VERSION + ' (firmware: ' + FIRMWARE + ', MCU ' + core.RELEASE + ') on ' + sys.platform,
                        'Started ' + datetime.datetime.now().isoformat(timespec='seconds')]
        self.show_running()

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
                self.log('STOPPED: ' + error)
            finally:
                if operation not in LIBRARY + CART_OPS:
                    self.save_log(folder)
                self.events.put(('finished', error))
        threading.Thread(target=worker, daemon=True).start()

    def show_running(self):
        self.clear(); self.mode = 'running'
        status = 'Working… keep it plugged in'
        if self.operation in LIBRARY:
            status = 'Working…'
        if self.operation in CART_OPS:
            status = 'Working… leave the cart in'
        self.set_status(ACCENT, status)
        self.run_title = self.screen_title(TITLES[self.operation])
        main = tk.Frame(self.screen, bg=BG); main.pack(fill='x', pady=(14, 0))
        steps_box = tk.Frame(main, bg=PANEL, highlightthickness=1, highlightbackground=LINE)
        steps_box.pack(side='left', fill='y')
        self.label(steps_box, 'STEPS', self.f_eyebrow, FAINT, PANEL).pack(anchor='w', padx=20, pady=(16, 6))
        self.step_rows = tk.Frame(steps_box, bg=PANEL); self.step_rows.pack(padx=(16, 24), pady=(0, 16), anchor='n')
        self.step_widgets = {}
        right = tk.Frame(main, bg=BG); right.pack(side='left', fill='both', expand=True, padx=(28, 0))
        self.now_title = self.label(right, '', self.f_display, INK); self.now_title.pack(anchor='w', pady=(6, 0))
        self.now_text = self.label(right, '', self.f_body_big, MUTED, wrap=470); self.now_text.pack(anchor='w', pady=(8, 0))
        self.bar = tk.Canvas(right, height=14, bg=BG, highlightthickness=0); self.bar.pack(fill='x', pady=(24, 10))
        self.stats = self.label(right, '', self.f_body_strong, MUTED); self.stats.pack(anchor='w')
        self.note_label = self.label(right, '', self.f_body, AMBER, wrap=470); self.note_label.pack(anchor='w', pady=(14, 0))
        reminder = {'folder': 'Leave the SD card in the reader until it says Done.',
                    'wifi': 'Keep the Chromatic on Wi-Fi Files until it says Done.'}.get(
            getattr(self, 'route', None) if self.operation in LIBRARY else None,
            'Keep the Chromatic switched on and the USB cable plugged in until it says Done.')
        if self.operation in CART_OPS:
            reminder = ('Keep Wi-Fi Files open on the Chromatic until this finishes.'
                        if getattr(self, 'cart_route', 'usb') == 'wifi' else
                        'Keep the Chromatic switched on and the USB cable plugged in until this finishes.')
        self.notice(right, reminder, BLUE, wrap=500).master.pack_configure(pady=(18, 0))
        self.details_toggle = self.link(self.screen, '▸  Show details', self.toggle_details, MUTED, self.f_small)
        self.details_toggle.pack(anchor='w', pady=(18, 6))
        self.output = tk.Text(self.screen, height=10, wrap='word', bg=PANEL, fg=MUTED, insertbackground=INK,
                              relief='flat', font=self.f_mono, highlightthickness=1, highlightbackground=LINE,
                              padx=10, pady=8)
        self.output.insert('end', '\n'.join(self.history) + '\n'); self.output.configure(state='disabled')
        self.details_shown = False
        self.draw_steps(); self.draw_progress()
        self.fit_window()

    def toggle_details(self):
        self.details_shown = not self.details_shown
        if self.details_shown:
            self.output.pack(fill='both', expand=True)
            self.details_toggle.configure(text='▾  Hide details')
            self.output.see('end')
        else:
            self.output.pack_forget()
            self.details_toggle.configure(text='▸  Show details')

    def step_name(self, key):
        name = STEPS[key][0]
        if key == 'fpga_chromagic' and self.operation != 'install':
            name = 'ChroMagic core'
        if key == 'table' and self.operation == 'uninstall':
            name = 'Switch back'
        return name

    def draw_steps(self):
        """The step list as a timeline: done steps are ticked, the current one pulses, the rest wait."""
        if [k for k in self.step_widgets] != self.plan:   # the plan changed: build the rows again
            for child in self.step_rows.winfo_children():
                child.destroy()
            self.step_widgets = {}
            for key in self.plan:
                row = tk.Frame(self.step_rows, bg=PANEL); row.pack(anchor='w', fill='x')
                icon = tk.Canvas(row, width=22, height=30, bg=PANEL, highlightthickness=0)
                icon.pack(side='left')
                text = self.label(row, '', self.f_body, FAINT, PANEL); text.pack(side='left', padx=(10, 0))
                self.step_widgets[key] = (icon, text)
        last = len(self.plan) - 1
        for i, key in enumerate(self.plan):
            icon, text = self.step_widgets[key]
            done, current = key in self.done_steps, key == self.current
            icon.delete('all')
            above = GREEN if done or current else LINE
            below = GREEN if done else LINE
            if i > 0:
                icon.create_line(11, 0, 11, 8, fill=above, width=2)
            if i < last:
                icon.create_line(11, 22, 11, 30, fill=below, width=2)
            if done:
                icon.create_oval(3, 7, 19, 23, fill=GREEN, outline='')
                icon.create_line(7, 15, 10, 18, 15, 11, fill=BG, width=2, capstyle='round', joinstyle='round')
            elif current:
                glow = (ACCENT, BLUE)[self.tick % 2]
                icon.create_oval(3, 7, 19, 23, outline=glow, width=2)
                icon.create_oval(8, 12, 14, 18, fill=ACCENT, outline='')
            else:
                icon.create_oval(5, 9, 17, 21, outline=LINE_2, width=2)
            text.configure(text=self.step_name(key), fg=INK if current else (MUTED if done else FAINT),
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
        """A rounded progress bar with a slow swell of light running along it; with no fraction, a band that
        drifts back and forth."""
        self.bar.delete('all')
        # The canvas can reach past the window's right edge when the window is narrower than the screen asks
        # for: draw only within what's visible.
        visible = self.root.winfo_width() - (self.bar.winfo_rootx() - self.root.winfo_rootx()) - 28
        width = max(min(self.bar.winfo_width(), visible), 240); h = 12
        rounded(self.bar, 0, 1, width, h + 1, h / 2, PANEL_2)
        phase = time.monotonic() % 2.4 / 2.4
        if fraction is None:
            band = width * 0.28
            x = (width - band) * (0.5 - 0.5 * math.cos(phase * 2 * math.pi))
            rounded(self.bar, x, 1, x + band, h + 1, h / 2, ACCENT)
            return
        end = max(h, width * fraction)
        rounded(self.bar, 0, 1, end, h + 1, h / 2, ACCENT)
        if end > 3 * h:   # the swell: a lighter section moving along the filled part
            x = (end - 2 * h) * phase
            rounded(self.bar, x, 4, x + 2 * h, h - 2, 3, ACCENT_HOVER)

    def draw_progress(self):
        if self.mode != 'running':
            return
        is_cart = self.operation in CART_OPS
        fraction, left = (self.step_fraction, None) if is_cart else self.progress()
        self.draw_bar(fraction)
        elapsed = int(time.monotonic() - self.started)
        clock = '%d:%02d' % divmod(elapsed, 60)
        if is_cart:
            phase = self.plan.index(self.current) + 1 if self.current in self.plan else 1
            stats = f'Phase {phase} of {len(self.plan)} · {clock} elapsed'
            if self.transfer_progress is not None:
                done, total, units = self.transfer_progress
                stats += f'\n{done}/{total} {units}'
            self.stats.configure(text=stats)
        else:
            left_text = 'about %d min left' % max(1, math.ceil(left)) if fraction < 0.95 else 'almost there'
            if self.current == 'confirm' and time.monotonic() - self.step_started > 75:
                left_text = 'checking…'
            self.stats.configure(text='%d%%  ·  %s elapsed  ·  %s' % (int(fraction * 100), clock, left_text))
        key = self.current
        if key in STEPS:
            name, text, _ = STEPS[key]
            name = self.step_name(key)
            if key == 'fpga_chromagic' and self.operation != 'install':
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
        if self.busy:
            return
        self.clear(); self.mode = 'cartridge'
        self.set_status(AMBER, 'Cartridge')
        state = getattr(self, 'cart', None)
        # From the editor, BACK goes to the Cartridge start screen (connection, restore); from there, home.
        self.screen_title('Cartridge', self.cart_forget if state else self.show_home,
                          extra=[('Backup history', self.show_cart_backup_history)],
                          subtitle=None if state else
                          'Put Game Gear, Master System, NES, Lynx and Game Boy games on a rewritable Game Boy cart: '
                          'a ModRetro cart or most flash carts. A Chromatic with Magic Trick firmware lists them under '
                          'Games > Cartridge and plays them, even without an SD card. First the whole cart is copied '
                          'to this computer as a backup.')
        if state:
            return self.cart_editor(state)
        self.cart_route = getattr(self, 'cart_route', 'wifi')
        self.cart_route_picked = getattr(self, 'cart_route_picked', False)
        self.eyebrow(self.screen, 'How to reach the Chromatic', AMBER)
        routes = tk.Frame(self.screen, bg=BG); routes.pack(fill='x')
        self.cart_route_rows = {}
        for column, (key, name, note) in enumerate(CART_ROUTES):
            routes.columnconfigure(column, weight=1, uniform='routes')
            tile = OptionTile(self, routes, name, note, lambda k=key: self.pick_cart_route(k), wrap=360)
            tile.grid(row=0, column=column, sticky='nsew', padx=(0 if column == 0 else 5, 0 if column == 1 else 5))
            self.cart_route_rows[key] = tile
        self.eyebrow(self.screen, 'Before you start, on the Chromatic', AMBER)
        self.cart_steps = self.label(self.screen, '', self.f_body, MUTED, wrap=820)
        self.cart_steps.pack(anchor='w')
        self.cart_route_poll = object()
        self.cart_route_auto(self.cart_route_poll)
        self.eyebrow(self.screen, 'Start', AMBER)
        for title, text, button, command, kind in [
                ('Read cart', 'Back up the ROM and any save memory, then open the cartridge editor.',
                 'Read cart', self.begin_cart_read, 'primary'),
                ('Restore a cart backup', 'Write a backup made here back onto the cart, exactly as it was.',
                 'Choose…', self.begin_cart_restore, 'secondary')]:
            _, buttons, _ = self.action_card(self.screen, title, text, ACCENT if kind == 'primary' else INK,
                                             ACCENT if kind == 'primary' else None)
            self.button(buttons, button, command, kind).pack(side='right')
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
        for key, tile in self.cart_route_rows.items():
            tile.set(key == self.cart_route, AMBER)
        last = ('3. Open Settings > Wi-Fi Files (USB TRANSFERS off). It shows an address and, after you press A, a '
                'WEB CODE: you\'ll type both here.' if self.cart_route == 'wifi' else
                '3. Press Menu and open the System tab: set WI-FI off and USB TRANSFERS on. Plug it into this '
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
                                             'Settings, then Wi-Fi Files.\n\nType the address it shows.\nIt looks '
                                             'like 192.168.1.23', parent=self.root)
            if not address:
                return None
            code = self.ask_text('Wi-Fi: step 2 of 2', 'On the Chromatic, press A to see the WEB CODE.'
                                          '\n\nType its 6 numbers:', parent=self.root)
            return ('wifi', (address, code)) if code else None
        try:
            ports = core.device_ports()
        except Exception:
            ports = []
        if len(ports) != 1:
            messagebox.showinfo('Connect your Chromatic', 'Plug your Chromatic into this computer with a USB cable, '
                                'switch it on (hold B as it starts if the cart starts a game for another system), then press '
                                'Menu and open the System tab: set WI-FI off and USB TRANSFERS on. Then try again.')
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
        win.title('Backup History')
        win.configure(bg=BG)
        win.transient(self.root)
        self.label(win, 'Backup history', self.f_display, INK).pack(anchor='w', padx=20, pady=(18, 2))
        self.label(win, 'Every cart read makes a timestamped backup. Select one to export its save as a .sav file.',
                   self.f_body, MUTED, wrap=600).pack(anchor='w', padx=20, pady=(0, 6))
        if snapshots:
            frame = tk.Frame(win, bg=BG)
            frame.pack(fill='both', expand=True, padx=20, pady=(8, 4))
            box = tk.Listbox(frame, selectmode='browse', activestyle='none', font=self.f_body, width=68,
                             height=12, bg=PANEL, fg=INK, selectbackground=BLUE, selectforeground=INK,
                             relief='flat', highlightthickness=1, highlightbackground=LINE, exportselection=False)
            vertical = tk.Scrollbar(frame, command=box.yview)
            horizontal = tk.Scrollbar(frame, orient='horizontal', command=box.xview)
            box.configure(yscrollcommand=vertical.set, xscrollcommand=horizontal.set)
            horizontal.pack(side='bottom', fill='x')
            vertical.pack(side='right', fill='y')
            box.pack(side='left', fill='both', expand=True)
            for entry in snapshots:
                stamp = datetime.datetime.fromtimestamp(entry.modified_ns / 1_000_000_000)
                box.insert('end', '%s  ·  %s  ·  %s' % (stamp.strftime('%Y-%m-%d %H:%M:%S'),
                                                       entry.source, entry.path.name))
            box.selection_set(0)
            box.focus_set()
        else:
            self.label(win, 'No save snapshots yet.', self.f_body, FAINT).pack(anchor='w', padx=20, pady=(14, 6))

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

        actions = tk.Frame(win, bg=BG)
        actions.pack(fill='x', padx=20, pady=(8, 18))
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
            title = info.own_title or ('Magic-Trick-cart' if info.dedicated else 'cart')
            path = cart_backups.create_snapshot(CART_BACKUPS, image, save, title=title)
            print('Backup saved: %s%s' % (path, ' (+ %d KB save memory)' % (len(save) // 1024) if save else ''))
            library.emit('step', key='cart_editor')
            self.cart_loaded = {'image': image, 'info': info, 'backup': path, 'port': port, 'save': save,
                                'games': list(info.games), 'mode': self.cart_mode_of(info), 'own_art': info.own_art}
        self.cart_loaded = None
        self.cart_result = ''
        self.run('cart_read', work, None)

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
        self.clear(); self.mode = 'finished'; self.finish_colour = None
        box = tk.Frame(self.screen, bg=BG); box.pack(fill='both', expand=True)
        if error is None:
            word, colour = 'Done!', GREEN
            lines = self.cart_result
            extra = ('On the Chromatic, press B to leave Wi-Fi Files, then open Games > Cartridge.'
                     if getattr(self, 'cart_route', 'usb') == 'wifi' else
                     'On the Chromatic, press Menu, turn off USB TRANSFERS in the System tab, then open Games > Cartridge.')
        else:
            word, colour = 'Stopped', RED
            phase = STEPS[self.current][0].lower() if self.current in STEPS else 'starting'
            lines = f'Stopped while {phase}. {error}'
            extra = ('Read the cartridge again to see what is on it, or restore a backup. Backups are in ' +
                     str(CART_BACKUPS))
        self.set_status(colour, 'All done' if error is None else 'Stopped')
        self.finish_colour = colour
        self.result_header(box, word, lines, colour)
        self.label(box, extra, self.f_body, MUTED, wrap=820).pack(anchor='w', pady=(14, 0))
        row = tk.Frame(box, bg=BG); row.pack(anchor='w', pady=(20, 0))
        if CART_BACKUPS.is_dir():
            self.button(row, 'Open backups', lambda: self.open_folder(str(CART_BACKUPS))).pack(side='left', padx=(0, 10))
        self.button(row, 'Copy log', self.copy_log).pack(side='left', padx=(0, 10))
        self.button(row, 'Back to cartridge', self.show_cartridge, 'primary').pack(side='left')

    def open_loaded_cart(self):
        self.cart = self.cart_loaded
        self.busy = False
        self.show_cartridge()
        self.set_status(GREEN, 'Backup saved')

    # The editor: the cart's games, how full it gets, and WRITE.
    def cart_editor(self, state):
        info = state['info']
        size = '%g MB' % (info.capacity / 1048576)
        what = info.own_title or ('Magic Trick cart' if info.dedicated else 'no game of its own')
        head = tk.Frame(self.screen, bg=BG); head.pack(fill='x', pady=(2, 0))
        self.label(head, '%s cart · %s' % (size, what), self.f_body_big, MUTED).pack(side='left')
        self.link(head, 'Backup folder →', lambda: self.open_folder(str(state['backup'].parent)), GREEN,
                  self.f_small, INK).pack(side='right')
        row = tk.Frame(self.screen, bg=BG); row.pack(fill='x', side='bottom', pady=(14, 0))
        self.cart_write_button = self.button(row, 'Write to cart', self.begin_cart_write, 'primary')
        self.cart_write_button.pack(side='right')
        self.button(row, 'Read again', self.begin_cart_read).pack(side='right', padx=(0, 10))
        self.button(row, 'Restore backup…', self.begin_cart_restore).pack(side='right', padx=(0, 10))
        self.eyebrow(self.screen, 'What kind of cart', AMBER, pady=(14, 8))
        self.cart_modes = {}
        own = info.own_title
        options = ([('keep', 'Keep it', 'Keep %s first: it still plays on any Game Boy.' % own)] if own else []) + [
            ('replace', 'Own game', 'Put a Game Boy game of your choice first%s, so any Game Boy plays it. More '
             'games can still go on for the Chromatic.' % (' instead of %s' % own if own else '')),
            ('magic', 'Magic Trick cart', 'Only games for the Chromatic, behind a title card. With one game, it '
             'starts straight away.')]
        self.cart_mode_row = modes = tk.Frame(self.screen, bg=BG); modes.pack(fill='x')
        for column, (key, name, text) in enumerate(options):
            modes.columnconfigure(column, weight=1, uniform='modes')
            tile = OptionTile(self, modes, name, text, lambda k=key: self.cart_set_mode(k),
                              wrap=230 if len(options) == 3 else 360)
            tile.grid(row=0, column=column, sticky='nsew',
                      padx=(0 if column == 0 else 5, 0 if column == len(options) - 1 else 5))
            self.cart_modes[key] = tile
        self.cart_own_row = tk.Frame(self.screen, bg=PANEL, highlightthickness=1, highlightbackground=LINE)
        pick = tk.Frame(self.cart_own_row, bg=PANEL); pick.pack(fill='x', padx=16, pady=(12, 0))
        self.button(pick, 'Choose game…', self.cart_pick_own).pack(side='left')
        self.cart_own_label = self.label(pick, '', self.f_body, INK, wrap=560)
        self.cart_own_label.pack(side='left', padx=(12, 0))
        self.cart_save_box = CheckRow(self, self.cart_own_row, '', self.cart_toggle_clear, wrap=700, font=self.f_body)
        self.cart_save_box.pack(fill='x', padx=16, pady=(10, 12))
        self.cart_clear_note = self.cart_save_box.text
        self.cart_games_title = self.eyebrow(self.screen, 'Games on the cart', AMBER, pady=(16, 8)).winfo_children()[0]
        frame = tk.Frame(self.screen, bg=PANEL, highlightthickness=1, highlightbackground=LINE); frame.pack(fill='x')
        self.cart_list = tk.Listbox(frame, selectmode='extended', activestyle='none', font=self.f_mono, height=5,
                                    bg=PANEL, fg=INK, selectbackground=BLUE, selectforeground=INK, relief='flat',
                                    highlightthickness=0, borderwidth=0, exportselection=False)
        bar = tk.Scrollbar(frame, command=self.cart_list.yview); self.cart_list.configure(yscrollcommand=bar.set)
        self.cart_list.pack(side='left', fill='x', expand=True, padx=8, pady=6); bar.pack(side='right', fill='y')
        buttons = tk.Frame(self.screen, bg=BG); buttons.pack(fill='x', pady=(8, 0))
        for text, command in [('Add games…', self.cart_add_games), ('Replace ROM…', self.cart_replace_rom),
                              ('Remove', self.cart_remove)]:
            self.button(buttons, text, command).pack(side='left', padx=(0, 8))
        tk.Frame(buttons, bg=LINE, width=1, height=24).pack(side='left', padx=(4, 12))
        self.label(buttons, 'Box art', self.f_small, FAINT).pack(side='left', padx=(0, 8))
        for text, command in [('Find art', self.cart_find_art), ('Pick art…', self.cart_pick_art),
                              ('No art', self.cart_clear_art)]:
            self.button(buttons, text, command).pack(side='left', padx=(0, 8))
        self.cart_note = self.label(self.screen, '', self.f_body, MUTED, wrap=820)
        self.cart_note.pack(anchor='w', pady=(8, 0))
        self.eyebrow(self.screen, 'Cart space', AMBER, pady=(16, 8))
        self.cart_bar = tk.Canvas(self.screen, height=20, bg=BG, highlightthickness=0); self.cart_bar.pack(fill='x')
        legend = tk.Frame(self.screen, bg=BG); legend.pack(fill='x', pady=(6, 0))
        self.cart_bar_text = self.label(legend, '', self.f_small, MUTED); self.cart_bar_text.pack(side='left')
        self.cart_legend = []
        for text, colour in [('Box art', LILAC), ('Games', ACCENT), (info.own_title or 'Cart program', FAINT)]:
            name = self.label(legend, text, self.f_small, MUTED); name.pack(side='right', padx=(0, 14))
            dot = tk.Canvas(legend, width=10, height=10, bg=BG, highlightthickness=0)
            dot.create_oval(1, 1, 9, 9, fill=colour, outline=''); dot.pack(side='right', padx=(0, 6))
            self.cart_legend.append(name)
        self.eyebrow(self.screen, 'Saves and states without an SD card', AMBER, pady=(16, 8))
        self.store_bar = tk.Canvas(self.screen, height=20, bg=BG, highlightthickness=0); self.store_bar.pack(fill='x')
        self.store_bar_text = self.label(self.screen, '', self.f_small, MUTED, wrap=820)
        self.store_bar_text.pack(anchor='w', pady=(6, 0))
        for canvas in (self.cart_bar, self.store_bar):
            canvas.bind('<Configure>', lambda e: self.draw_cart())
        self.screen.after(50, self.draw_cart)
        self.fit_window()

    def cart_forget(self):
        self.cart = None
        self.show_cartridge()

    def cart_set_mode(self, mode):
        self.cart['mode'] = mode
        if mode == 'replace' and not self.cart.get('own_rom'):
            self.cart_pick_own()
        self.draw_cart()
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
        self.draw_cart()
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
            self.draw_cart()
            messagebox.showinfo('Already the cart\'s own game', '%s is the game that goes first on the cart, so it '
                                'was taken out of the added games (it would be on the cart twice).' %
                                ', '.join(g.name for g in copies))

    def cart_toggle_clear(self):
        self.cart['clear_save'] = not self.cart.get('clear_save', True)
        self.draw_cart()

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
        canvas.delete('all')
        width = max(canvas.winfo_width(), 400)
        rounded(canvas, 0, 2, width, 18, 8, PANEL_2)
        x, n = 0, 0
        for label, kind, size in parts:
            w = width * size / max(total, 1)
            if w <= 0:
                continue
            colour = colours.get(kind, PANEL)
            if kind == 'game':
                colour, n = (ACCENT, BLUE)[n % 2], n + 1   # tell neighbouring games apart
            canvas.create_rectangle(x, 2, min(x + w, width), 18, fill=colour, outline=BG)
            x += w


    def draw_cart(self):
        if self.mode != 'cartridge' or not getattr(self, 'cart', None):
            return
        state = self.cart
        info = state['info']
        mode = state['mode']
        dedicated = mode == 'magic'
        for key, tile in getattr(self, 'cart_modes', {}).items():
            tile.set(key == mode, AMBER)
        own = state.get('own_rom')
        if mode == 'replace':
            self.cart_own_row.pack(fill='x', pady=(10, 0), after=self.cart_mode_row)
            self.cart_own_label.configure(text=('%s (%s)' % (own['title'], own['name'])) if own else 'No game chosen yet.')
            on = state.get('clear_save', True)
            self.cart_save_box.set(on, colour=AMBER)
            old = info.own_title or 'the old game'
            new = own['title'] if own else 'the new game'
            self.cart_clear_note.configure(
                text=('Blank save. The cart\'s save chip still holds %s\'s save. Wipe it so %s starts with no save (the old one '
                      'is in your backup).' % (old, new)) if on else
                     ('Blank save is off. Keep the save chip as it is: %s will see %s\'s save data, which it may read as damaged.' %
                      (new, old)))
        else:
            self.cart_own_row.pack_forget()
        self.cart_games_title.configure(text='MORE GAMES (FOR THE CHROMATIC)' if mode == 'replace' else
                                        'GAMES ON THE CART' if mode == 'magic' else 'ADDED GAMES (FOR THE CHROMATIC)')
        self.cart_list.delete(0, 'end')
        # The game that goes first stays on the cart: show it as a fixed first row.
        first = ((own['title'], len(own['image'])) if mode == 'replace' and own else
                 (info.own_title, info.own_size) if mode == 'keep' else None)
        self.cart_list_offset = 1 if first else 0
        if first:
            self.cart_list.insert('end', '%-13s %7s  %s  %s' % ('Game Boy', '%d KB' % (first[1] // 1024),
                                                              'ART' if state.get('own_art') else '   ',
                                                              '%s  (first on the cart, stays)' % first[0]))
            self.cart_list.itemconfig(0, fg=ACCENT)
        for g in state['games']:
            self.cart_list.insert('end', '%-13s %7s  %s  %s' % (g.system_name,
                                                                '%d KB' % (len(g.data) // 1024),
                                                                'ART' if g.art else '   ', g.name))
        own_size = len(own['image']) if mode == 'replace' and own else info.own_size
        self.cart_legend[2].configure(text='Title card' if dedicated else (own['title'] if mode == 'replace' and own
                                                                          else info.own_title or 'Cart program'))
        parts, used = cartridge.usage(info.capacity, state['games'], own=own_size, dedicated=dedicated,
                                      own_art=state.get('own_art'))
        colours = {'own': FAINT, 'stub': FAINT, 'directory': LINE, 'game': ACCENT, 'art': LILAC}
        self.draw_segments(self.cart_bar, parts[:-1], info.capacity, colours)
        free = info.capacity - used
        self.cart_bar_text.configure(
            text='%d%% full · %.2f MB of %g MB used · %s' % (round(100 * used / info.capacity), used / 1048576,
                                                             info.capacity / 1048576,
                                                             '%d KB free' % (free // 1024) if free >= 0 else
                                                             '%d KB too much' % (-free // 1024)),
            fg=RED if free < 0 else MUTED)
        store_parts, store = cartridge.store_usage(state['games'])
        self.draw_segments(self.store_bar, [(n, 'save', b) for n, b in store_parts], cartridge.STORE_BYTES,
                           {'save': AMBER if store > cartridge.STORE_BYTES else GREEN})
        text = ('Up to %.2f of %.2f MB if every game saves and uses all 3 states%s' %
                (store / 1048576, cartridge.STORE_BYTES / 1048576,
                 ': without an SD card the newest saves could fail.' if store > cartridge.STORE_BYTES else
                 '. With an SD card in, saves go on the card.'))
        self.store_bar_text.configure(text=text, fg=AMBER if store > cartridge.STORE_BYTES else MUTED)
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
        self.cart_note.configure(text=note, fg=RED if target is None else (AMBER if warn else MUTED))
        self.cart_write_button.set_enabled(changed)

    def cart_selected(self):
        offset = getattr(self, 'cart_list_offset', 0)
        return [self.cart['games'][i - offset] for i in self.cart_list.curselection() if i >= offset]

    def cart_add_games(self):
        paths = list(ask_open_filenames(title='Choose games for the cart', filetypes=[
            ('Games', '*.gb *.gbc *.gg *.sms *.nes *.lnx *.lyx *.zip'), ('All files', '*')]))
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
        self.draw_cart()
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
                self.draw_cart()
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
        self.run('cart_save_snapshot', work, None)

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
        self.draw_cart()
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
                                'Own game or Magic Trick cart above.')
            return
        if not chosen:
            messagebox.showinfo('Remove games', 'Click a game in the list first (Shift or Ctrl/Cmd for several).')
            return
        self.cart['games'] = [g for g in self.cart['games'] if g not in chosen]
        resets = self.cart.get('game_save_resets', {})
        for game in chosen:
            resets.pop(game.name, None)
        self.draw_cart()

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
        self.draw_cart()

    def cart_clear_art(self):
        if self.cart_own_selected():
            self.cart['own_art'] = None
        for g in self.cart_selected():
            g.art = None
        self.draw_cart()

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
        self.cart_note.configure(text='Looking for box art for %s…' % library.plural(len(todo), 'game'), fg=ACCENT)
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
            self.draw_cart()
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
            lines.insert(0, 'Replace %s with the Magic Trick title card' % state['info'].own_title)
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
        what = info.own_title or ('a Magic Trick cart' if info.dedicated else 'a cart')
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
            what = 'is a Magic Trick cart with %s%s' % (games, ', which starts at power-on' if len(info.games) == 1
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
        self.run(operation, work, None)

    # ---------- finished ----------
    def finished(self, error):
        self.busy = False
        if self.operation in CART_OPS:
            return self.cart_finished(error)
        stage = None
        try:
            stage = json.loads((Path(self.folder) / 'installation.json').read_text()).get('stage')
        except (OSError, ValueError, TypeError):
            pass
        self.clear(); self.mode = 'finished'
        box = tk.Frame(self.screen, bg=BG); box.pack(fill='both', expand=True)
        folder = str(self.folder)
        if self.operation in LIBRARY:
            word, colour = ('Done!', GREEN) if error is None else ('Stopped', RED)
            if error is None:
                lines = self.library_result
                extra = {'folder': 'Next: eject the SD card, put it back in the Chromatic and open BACKUPS.',
                         'wifi': 'Next: press B on the Chromatic to close Wi-Fi Files, then open BACKUPS.',
                         'usb': 'Next: turn USB TRANSFERS off on the Chromatic, then open BACKUPS.'}[self.route]
            else:
                lines = 'It stopped before finishing: ' + error
                extra = ('Nothing is lost: everything copied before it stopped is complete. Press Back to library '
                         'and run it again to carry on. Files already on the card are skipped.')
            if self.operation == 'covers':
                extra += '\n' + library.ART_CREDIT
            elif self.operation == 'cheats' or 'cheats ready' in lines:
                extra += '\n' + cheat_packs.CREDIT
            extra += '\nCopy log lists every file, and anything that wasn\'t found.'
            self.set_status(colour, 'All done' if error is None else 'Stopped')
        elif error is None and stage != 'complete_unconfirmed':
            word, colour = 'Done!', GREEN
            lines = {'install': FIRMWARE + ' is installed. Turn your Chromatic off and on once, then enjoy.',
                     'uninstall': 'Magic Trick is uninstalled. Turn your Chromatic off and on. To go all the way back '
                                  'to stock, use ModRetro\'s updater next.',
                     'restore': 'Your backup is back on the Chromatic. Turn it off and on. To go all the way back to '
                                'stock, use ModRetro\'s updater next.'}[self.operation]
            if self.operation == 'restore':
                extra = ('A copy of what was on the Chromatic before the restore is in: ' + folder +
                         '\nYour original backup stays where it was. Keep both private (not in a cloud folder).')
            else:
                extra = 'Your backup is in: ' + folder + '\nKeep it somewhere safe and private (not a cloud folder).'
            self.set_status(GREEN, 'All done')
        elif error is None:
            word, colour = 'Almost done', AMBER
            lines = ('Everything was written and verified. One last step: turn the Chromatic off and on, '
                     'wait for its menu, then press Check again.')
            extra = ('If it doesn\'t start, open the installer again and use Restore backup. Backup: ' + folder)
            self.set_status(AMBER, 'Check your Chromatic')
        else:
            word, colour = 'Stopped', RED
            lines = 'It stopped before finishing: ' + error
            extra = ('Don\'t panic: your Chromatic can be recovered. Unplug the USB cable, wait 5 seconds, plug it '
                     'back in with the Chromatic on, then try again. If it keeps stopping, use Restore backup and '
                     'read "Installation & recovery". Your backup: ' + folder)
            self.set_status(RED, 'Stopped')
        self.finish_colour = colour
        self.result_header(box, word, lines, colour)
        self.label(box, extra, self.f_body, MUTED, wrap=820).pack(anchor='w', pady=(14, 0))
        if error is None and stage != 'complete_unconfirmed' and self.operation == 'install':
            thanks = tk.Frame(box, bg=BG); thanks.pack(anchor='w', pady=(14, 0))
            self.label(thanks, 'Project Halcyon builds on Magic Trick by Ryan Sag and ChroMagic by CursedToast.',
                       self.f_body, MUTED).pack(side='left')
            self.link(thanks, ' Credits →', self.show_credits, ACCENT, self.f_body, ACCENT_HOVER).pack(side='left')
        self.recheck_note = self.label(box, '', self.f_body, AMBER, wrap=820)
        self.recheck_note.pack(anchor='w', pady=(8, 0))
        row = tk.Frame(box, bg=BG); row.pack(anchor='w', pady=(20, 0))
        if error is None and stage == 'complete_unconfirmed':
            self.button(row, 'Check again', self.check_again, 'primary').pack(side='left', padx=(0, 10))
        if self.folder and Path(folder).is_dir():
            self.button(row, 'Open folder', lambda: self.open_folder(folder)).pack(side='left', padx=(0, 10))
        self.button(row, 'Copy log', self.copy_log).pack(side='left', padx=(0, 10))
        if error is not None:
            self.button(row, 'Help', lambda: webbrowser.open(DOCS)).pack(side='left', padx=(0, 10))
        if self.operation in LIBRARY:
            self.button(row, 'Back to library', self.show_library, 'primary').pack(side='left')
            return
        self.button(row, 'Start over', self.show_home,
                    'secondary' if error is None and stage == 'complete_unconfirmed' else 'primary').pack(side='left')

    def result_header(self, box, word, lines, colour):
        """The top of a DONE / ALMOST DONE / STOPPED screen: a calm horizon, a badge and the headline."""
        self.sparkles = tk.Canvas(box, height=96, bg=BG, highlightthickness=0); self.sparkles.pack(fill='x')
        self.sparkles.bind('<Configure>', lambda e: self.draw_horizon())
        self.draw_horizon()
        row = tk.Frame(box, bg=BG); row.pack(fill='x', pady=(6, 0))
        badge = tk.Canvas(row, width=56, height=56, bg=BG, highlightthickness=0); badge.pack(side='left', anchor='n')
        badge.create_oval(2, 2, 54, 54, fill=colour, outline='')
        if colour == GREEN:
            badge.create_line(17, 29, 25, 37, 40, 20, fill=BG, width=5, capstyle='round', joinstyle='round')
        elif colour == RED:
            badge.create_line(20, 20, 36, 36, fill=BG, width=5, capstyle='round')
            badge.create_line(36, 20, 20, 36, fill=BG, width=5, capstyle='round')
        else:
            badge.create_line(28, 15, 28, 32, fill=BG, width=5, capstyle='round')
            badge.create_oval(25, 38, 31, 44, fill=BG, outline='')
        words = tk.Frame(row, bg=BG); words.pack(side='left', fill='x', expand=True, padx=(18, 0))
        self.label(words, word, self.f_hero, colour).pack(anchor='w')
        self.label(words, lines, self.f_body_big, INK, wrap=740).pack(anchor='w', pady=(6, 0))

    def draw_horizon(self):
        """Gentle waves under a low sun. They drift while the result is a success; otherwise they hold still."""
        c = getattr(self, 'sparkles', None)
        if c is None or not c.winfo_exists():
            return
        c.delete('all')
        width, height = max(c.winfo_width(), 600), 96
        calm = getattr(self, 'finish_colour', None) == GREEN
        t = time.monotonic() if calm else 0
        sun = SUN if calm else (AMBER if getattr(self, 'finish_colour', None) == AMBER else LINE_2)
        c.create_oval(width - 150, 22, width - 86, 86, fill=sun, outline='')
        c.create_rectangle(width - 160, 54, width - 76, 96, fill=BG, outline='')
        for i, (y, colour, amp, speed) in enumerate([(56, ACCENT if calm else LINE_2, 3.5, 0.9),
                                                     (70, BLUE if calm else LINE, 3, 0.6),
                                                     (84, LINE_2 if calm else LINE, 2.5, 0.4)]):
            points = []
            for x in range(0, width + 12, 12):
                points += [x, y + amp * math.sin(x / 70 + t * speed + i)]
            c.create_line(*points, fill=colour, width=3 - i * 0.5, smooth=True, capstyle='round')

    def check_again(self):
        if self.busy:
            return
        self.busy = True
        self.recheck_note.configure(text='Asking the Chromatic… (up to a minute)', fg=MUTED)
        folder = self.folder

        def worker():
            try:
                ok, found = core.recheck(folder)
            except (OSError, ValueError) as exc:
                ok, found = False, str(exc)
            self.events.put(('recheck', (ok, found)))
        threading.Thread(target=worker, daemon=True).start()

    def rechecked(self, result):
        ok, found = result
        if ok:
            self.log('Confirmed after the power cycle: ' + json.dumps(found))
            self.save_log(self.folder)
            self.finished(None)
        elif isinstance(found, dict):
            self.recheck_note.configure(fg=AMBER, text='The Chromatic answered, but with other versions: MCU %s, FPGA %s. '
                                        'Try Uninstall or Restore backup again.' % (found.get('mcu'), found.get('fpga')))
        else:
            self.recheck_note.configure(fg=AMBER, text='No answer yet. Make sure it is switched on, plugged in and showing '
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
            elif kind == 'recheck':
                self.busy = False
                if self.mode == 'finished':
                    self.rechecked(payload)
        if changed and self.mode == 'running':
            self.draw_steps(); self.draw_progress()

    def animate(self):
        """The little bits of life: the pulsing step marker (twice a second), and the progress bar's swell and
        the end screen's waves (smoothly, about 16 times a second)."""
        self.tick += 1
        if self.mode == 'running':
            self.draw_steps(); self.draw_progress()
        self.root.after(450, self.animate)

    def animate_smooth(self):
        try:
            if self.mode == 'running':
                self.draw_bar(self.step_fraction if self.operation in CART_OPS else self.progress()[0])
            elif self.mode == 'finished' and getattr(self, 'finish_colour', None) == GREEN:
                self.draw_horizon()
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
    print(APP_NAME + ' ' + core.INSTALLER_VERSION + ' (firmware: ' + FIRMWARE + ', MCU ' + core.RELEASE + '): '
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


def demo_work(speed=1.0, fail=False):
    """A pretend install for screenshots and UI checks: no device is touched."""
    pause = lambda s: time.sleep(s * speed)
    core.emit('plan', steps=['check', 'backup', 'mcu', 'fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb', 'confirm'])
    core.emit('step', key='check'); print('Device versions: {"mcu": "v1.0.0-beta", "fpga": "50.1"}'); pause(2)
    core.emit('step', key='backup')
    for pct in range(0, 101, 4):
        print(f'Read {pct}% of the MCU flash.'); pause(0.4)
        if pct == 36:
            print('Read at 0x170000 failed (Corrupt data); reconnecting and retrying (attempt 1 of 6).')
    core.emit('step', key='mcu')
    for pct in range(0, 101, 5):
        print(f'Writing at 0x{0x260000 + pct * 0x3000:08x}... ({pct} %)'); pause(0.2)
    for key in ('fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb'):
        core.emit('step', key=key)
        print('FPGA write at 0x000000, attempt 1 of 12…'); pause(3)
        if key == 'fpga_chromagic':
            print('Verification failed at 196609'); print('FPGA write at 0x000000, attempt 2 of 12…'); pause(3)
        if fail and key == 'fpga_gg':
            raise ValueError('The FPGA write did not finish. (demo)')
    core.emit('step', key='confirm'); pause(3)


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):   # a cp1252 console or redirect must not crash on device output
        try:
            stream.reconfigure(errors='replace')
        except (AttributeError, ValueError, OSError):
            pass
    if len(sys.argv) > 1 and sys.argv[1] == '--demo':
        import tempfile
        app = App(); app.consent = True
        folder = Path(tempfile.mkdtemp()) / 'Halcyon-backup-demo'
        folder.mkdir()
        speed = float(os.environ.get('DEMO_SPEED', '1'))
        app.root.after(800, lambda: app.run('install', lambda: demo_work(speed, '--fail' in sys.argv), folder))
        app.root.mainloop()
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
    elif len(sys.argv) == 4 and sys.argv[1] in ('--install', '--uninstall', '--restore'):
        # Command-line mode for hardware testing: app.py --install|--uninstall PORT BACKUP_DIR,
        # or app.py --restore path/to/mcu-backup.bin NEW_FOLDER
        try:
            getattr(core, sys.argv[1][2:])(sys.argv[2], sys.argv[3], print)
        except (ValueError, OSError) as exc:
            print('ERROR: ' + str(exc), flush=True)
            sys.exit(1)
    else:
        App().root.mainloop()
