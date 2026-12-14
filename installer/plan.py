"""Pure planner: what the device has plus what the user ticked gives rows, ordered write steps and an estimate.
No I/O. core.run executes a Plan; the window draws its rows."""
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
KEPT = "Your Experimental core is kept: this download doesn't include it"
LINK_WARNING = 'The link cable needs the 1.3.0 Game Boy core'
MIXING = 'Mixing releases is untested'
REWRITING = 'Already current, rewriting anyway'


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
        warnings['gb'] = LINK_WARNING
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

    est = ESTIMATE_S
    estimate = est['backup_full'] if fresh else est['backup_reused']
    estimate += est['mcu'] * ticked['mcu'] + est['fpga_core'] * sum(s.startswith('fpga_') for s in steps)
    estimate += est['table'] * stock + est['confirm']
    return Plan(rows, steps, gb_key, temporary, estimate, record_after, stock)
