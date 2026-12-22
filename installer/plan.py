"""Pure planner: what the device has plus what the user ticked gives rows, ordered write steps and an estimate.
No I/O. core.run executes a Plan; the window draws its rows."""
import math
from dataclasses import dataclass, field

ITEMS = ('backup', 'mcu', 'gb', 'ggnes', 'lynx')
ESTIMATE_S = {'backup_full': 180, 'backup_reused': 10, 'mcu': 60, 'fpga_core': 150, 'table': 10, 'confirm': 30}
LABELS = {'backup': 'Backup', 'mcu': 'MCU firmware', 'gb': 'Game Boy core', 'ggnes': 'Game Gear + NES',
          'lynx': 'Atari Lynx'}
NOT_WRITES = ('check', 'backup', 'confirm')

FIRST_INSTALL = 'Needed for the first install'
UNTRUSTED = "Your Chromatic's cores can't be checked, so all are written"
AFTER_OTHERS = 'Needed after writing other cores'
SWITCHING = 'Switching the Game Boy core'
FIRST_BACKUP = 'First backup of this Chromatic'
# What each Game Boy core is called on screen. The values stay 'standard' and 'experimental' (records, settings,
# halcyon.py); the opt-in gb-gbc-next core is shown as the Halcyon core from 1.5.0 (was Experimental).
GB_NAMES = {'standard': 'Standard', 'experimental': 'Halcyon'}
KEPT = "Your Halcyon core is kept: this download doesn't include it"
MIXING = 'Mixing releases is untested'
REWRITING = 'Already current, rewriting anyway'
VERSIONS_UNREAD = "Couldn't read the versions. Read again."
STOCK_UNREAD = ("This Chromatic didn't give its version. Older ModRetro firmware doesn't, so you can go on. If you put "
                "ModRetro's beta on it, stop here: first use ModRetro's updater on the normal (not beta) channel. The "
                "beta's save states may be lost when you do.")


def link_warning():
    """'The link cable needs the 1.3.0 Game Boy core', from core.RELEASE (also plan.LINK_WARNING)."""
    import core   # core imports plan: read at use, not at import
    return f"The link cable needs the {core.RELEASE.removeprefix('halcyon-')} Game Boy core"


def __getattr__(name):
    if name == 'LINK_WARNING':
        return link_warning()
    raise AttributeError(f"module 'plan' has no attribute {name!r}")


@dataclass(frozen=True)
class Device:
    layout: str                     # 'stock' or 'three-systems'
    running: dict | None            # {'mcu', 'fpga', 'chromatic'} from the console, or None
    record: dict                    # core record: {slot offset: sha256 of the core written there}
    mac: str | None
    earlier: str | None             # date label of an earlier full backup of this unit, or None


@dataclass(frozen=True)
class Choice:
    ticks: frozenset | None = None  # None means the defaults
    gb: str | None = None           # 'standard', 'experimental' or None (the installed core, or Standard)
    fresh_backup: bool = False


@dataclass(frozen=True)
class Row:
    key: str
    label: str
    status: str
    ticked: bool
    locked: bool
    reason: str = ''
    warning: str = ''


@dataclass(frozen=True)
class Plan:
    rows: list
    steps: list
    gb_key: str
    temporary: bool
    estimate_s: int
    record_after: dict
    table: bool
    run_steps: list = field(default_factory=list)   # steps as core.run writes them (Game Gear + NES per slot)

    @property
    def writes(self):
        return [s for s in self.steps if s not in NOT_WRITES]

    def row(self, key):
        return next(r for r in self.rows if r.key == key)


def _running_fpga(device):
    return (device.running or {}).get('fpga', '')


def trusted(device):
    """The core record is believed only on the three-systems layout with a 50.x core answering."""
    return device.layout == 'three-systems' and _running_fpga(device).startswith('50.')


def versions_unread(device):
    """A three-systems unit that gave no versions: a failed read, not a plan. Planned, its record couldn't be
    believed, so an Experimental unit would read as unknown and default to Standard. The window and halcyon.py
    say VERSIONS_UNREAD instead. (Stock firmware too old for fwversion, and an old FPGA, stay plans.)"""
    return device.layout == 'three-systems' and device.running is None


def stock_unread(device):
    """A unit on the stock layout that gave no versions: most likely old stock firmware (it has no fwversion), so it
    stays a plan, with STOCK_UNREAD said first."""
    return device.layout == 'stock' and device.running is None


def installed_gb(device):
    """Which Game Boy core slot 0 holds: 'standard', 'experimental' or 'unknown' (core.gb_core, in the
    planner's words). A record that can't be trusted reads as 'unknown', so the choice defaults to Standard."""
    import core
    if not trusted(device):
        return 'unknown'
    return {'stock': 'standard', 'opt-in': 'experimental'}.get(core.gb_core(device.record, device.running), 'unknown')


def _version(label):
    return label.removeprefix('v').removeprefix('halcyon-')


def make_plan(device, choice=Choice()):
    import core
    slots = {'gb': (core.SLOT_GB,), 'ggnes': (core.SLOT_GG, core.SLOT_NES), 'lynx': (core.SLOT_LYNX,)}
    images = {'gb': None, 'ggnes': ('fpga_gg', 'fpga_nes'), 'lynx': ('fpga_lynx',)}
    stock = device.layout == 'stock'
    is_trusted = trusted(device)
    multiboot_in_slot0 = device.layout == 'three-systems' or _running_fpga(device).startswith('50.')
    installed = installed_gb(device)
    gb_choice = choice.gb or ('experimental' if installed == 'experimental' else 'standard')
    gb_key = 'fpga_gb_next' if gb_choice == 'experimental' else 'fpga_gb'
    images['gb'] = (gb_key,)

    def digests(key):
        return [core.digest(i) for i in images[key]]

    def current(key):
        want = digests(key)
        return is_trusted and None not in want and [device.record.get(s) for s in slots[key]] == want

    mcu_current = bool(device.running) and device.running.get('mcu') == core.TARGET['mcu']
    is_current = {'mcu': mcu_current, **{k: current(k) for k in slots}}

    # Defaults: everything that is not current. Backup is always taken.
    wanted = {k for k in is_current if not is_current[k]} if choice.ticks is None \
        else set(choice.ticks) & set(is_current)
    fresh = device.earlier is None or choice.fresh_backup

    locked = {}                     # key -> (ticked, reason); the first lock set wins

    def lock(key, ticked, reason):
        locked.setdefault(key, (ticked, reason))

    if stock:
        for k in ('mcu', *slots):
            lock(k, True, FIRST_INSTALL)
        lock('backup', True, FIRST_INSTALL)
    elif not is_trusted:
        for k in slots:
            lock(k, True, UNTRUSTED)
    # Only a trusted record says Experimental is installed, so the locks above always win over this one.
    keep_experimental = installed == 'experimental' and gb_choice == 'experimental' and not core.bundled('fpga_gb_next')
    if keep_experimental:
        for k in slots:
            lock(k, False, KEPT)
    if device.earlier is None:
        lock('backup', True, FIRST_BACKUP)

    def final(k):
        return locked[k][0] if k in locked else k in wanted

    if multiboot_in_slot0 and (final('ggnes') or final('lynx')):
        lock('gb', True, AFTER_OTHERS)
    temporary = multiboot_in_slot0 and (final('ggnes') or final('lynx'))
    if choice.gb is not None and installed != 'unknown' and choice.gb != installed:
        lock('gb', True, SWITCHING)
    ticked = {k: final(k) for k in ('mcu', *slots)}

    gb_record = device.record.get(core.SLOT_GB)
    warnings = {}
    if ticked['mcu'] and not ticked['gb'] and not keep_experimental and gb_record != core.digest(gb_key):
        warnings['gb'] = link_warning()
    if ticked['gb'] and not ticked['mcu'] and not mcu_current:
        warnings['mcu'] = MIXING
    for k, on in ticked.items():
        if on and is_current[k] and k not in locked:
            warnings.setdefault(k, REWRITING)

    steps = ['check', 'backup']
    steps += ['mcu'] * ticked['mcu']
    steps += ['fpga_chromagic'] * temporary
    steps += ['fpga_gg', 'fpga_nes'] * ticked['ggnes']
    steps += ['fpga_lynx'] * ticked['lynx']
    steps += ['fpga_gb'] * ticked['gb']
    steps += ['table'] * stock
    steps.append('confirm')

    new_record = dict(device.record)
    for k in slots:
        if ticked[k]:
            new_record.update(zip(slots[k], digests(k)))
    record_after = {s: d for s, d in new_record.items() if d is not None}

    old_mcu = _version(device.running['mcu']) if device.running else 'unknown'
    statuses = {'mcu': 'current' if mcu_current else f"{old_mcu} \u2192 {_version(core.TARGET['mcu'])}"}
    for k in slots:
        have = [device.record.get(s) for s in slots[k]]
        if is_current[k] or (k == 'gb' and keep_experimental):
            statuses[k] = 'current'
        elif stock:
            statuses[k] = 'new'
        elif not is_trusted or None in have:
            statuses[k] = 'unknown'
        else:
            statuses[k] = 'rebuilt'
    statuses['backup'] = 'new backup' if fresh else f'reuse {device.earlier}'

    rows = []
    for key in ITEMS:
        if key == 'backup':
            is_locked, reason = key in locked, locked.get(key, (True, ''))[1]
            rows.append(Row(key, LABELS[key], statuses[key], True, is_locked, reason))
        else:
            on = ticked[key]
            rows.append(Row(key, LABELS[key], statuses[key], on, key in locked,
                            locked[key][1] if key in locked else '', warnings.get(key, '')))

    # Game Gear + NES ticked by default because it differs: only the slot whose record differs is written
    # (with a trusted record). Ticked by the user (Reinstall everything too) or while current: both are.
    run_steps = list(steps)
    by_default = choice.ticks is None or 'ggnes' not in choice.ticks
    if ticked['ggnes'] and by_default and not is_current['ggnes'] and is_trusted:
        same = {key for key, slot in (('fpga_gg', core.SLOT_GG), ('fpga_nes', core.SLOT_NES))
                if device.record.get(slot) == core.digest(key)}
        run_steps = [step for step in steps if step not in same]

    est = ESTIMATE_S
    estimate = est['backup_full'] if fresh else est['backup_reused']
    estimate += est['mcu'] * ticked['mcu'] + est['fpga_core'] * sum(s.startswith('fpga_') for s in run_steps)
    estimate += est['table'] * stock + est['confirm']
    return Plan(rows, steps, gb_key, temporary, estimate, record_after, stock, run_steps)


def minutes(p):
    """The estimate in whole minutes, rounded up (the window's button and halcyon.py)."""
    return max(1, math.ceil(p.estimate_s / 60))
