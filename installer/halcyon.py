"""Project Halcyon from the command line: the installer's own update engine, without the window.

    python halcyon.py status [--json] [--online|--offline]
    python halcyon.py update [--only mcu,gb,ggnes,lynx] [--all] [--gb standard|halcyon]
                             [--mcu PATH] [--gb-image PATH] [--fresh-backup] [--no-backup]
                             [--backup-dir DIR] [--online|--offline] [--yes]
    python halcyon.py backup [--backup-dir DIR]
    python halcyon.py restore [BACKUP] [--yes] [--allow-unknown]

status and update first look on GitHub for newer firmware (online.py), as the window does, unless the
setting is off: --online checks anyway, --offline uses only the firmware in this download.
status shows what the connected Chromatic runs (as halcyon_versions.py did) and the pick list.
update writes what differs, or the items in --only; a locked item is added with a line saying why.
--mcu and --gb-image write a local build instead of the bundled image (this replaces halcyon_mcu.py;
--mcu also takes installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin, the way back to Magic Trick).
An update that writes only the MCU needs esptool alone: it never runs the FPGA programmer.
Only updates that write a core, and restore, run the programmer.

restore asks once more when the Chromatic runs firmware this installer doesn't know (ModRetro's beta, for example)
or can't be read: --yes alone stops there, --allow-unknown accepts it.

Going back to Magic Trick: the Magic Trick installer's Restore takes only the backup from the first
install (stock layout), and it refuses to update or uninstall while a Halcyon build runs, so put
Magic Trick's MCU app back first (update --only mcu --mcu installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin).
"""
import argparse, contextlib, dataclasses, datetime, json, sys, time
from pathlib import Path

import core, online, plan, settings
import halcyon_mcu

ITEMS = ('mcu', 'gb', 'ggnes', 'lynx')
sleep = time.sleep   # the engine's waits (tests replace it)


def reader_command():
    """core.read_flash runs this file as its reader child (app.py needs the GUI's dependencies)."""
    return [sys.executable, str(Path(__file__).resolve()), '--read-flash']


class Stop(Exception):
    """A refusal before anything was written: printed, exit code 1."""


class Usage(Exception):
    """A wrong argument, found before the Chromatic is touched: printed, exit code 2."""


def stamp():
    return datetime.datetime.now().strftime('%Y%m%d-%H%M%S')


def the_port():
    ports = core.device_ports()
    if len(ports) != 1:
        raise Stop('Connect exactly one Chromatic, switched on and in its menu. Nothing was written.')
    core.check_port_access(ports[0])
    return ports[0]


def read_device(port, root):
    """core.inspect, with the tools' chatter sent to stderr so stdout stays the report. A three-systems
    Chromatic that gave no versions is a failed read, not a plan (plan.versions_unread)."""
    with contextlib.redirect_stdout(sys.stderr):
        device = core.inspect(port, Path(root) / ('Halcyon-backup-' + stamp()), log=lambda *_: None,
                              roots=settings.known_roots())
    if plan.versions_unread(device):
        raise Stop(plan.VERSIONS_UNREAD.rstrip('.') + ': switch the Chromatic on, wait for its menu, then run the '
                   'same command again. Nothing was written.')
    if plan.stock_unread(device):
        print(plan.STOCK_UNREAD, file=sys.stderr)
    return device


def gb_core(device):
    return core.gb_core(device.record, device.running) if device.layout == 'three-systems' else 'unknown'


def row_line(row, status=None):
    mark = '#' if row.locked else ('x' if row.ticked else ' ')
    line = f'[{mark}] {row.label}  {(status or row.status).replace(chr(0x2192), "->")}'
    if row.locked and row.reason:
        line += f' ({row.reason})'
    if row.warning:
        line += f'\n      ! {row.warning}'
    return line


def print_plan(p, notes=None):
    """The rows; notes replaces the status of a ticked row (a local build)."""
    for row in p.rows:
        print(row_line(row, (notes or {}).get(row.key) if row.ticked else None))
    print(f'About {plan.minutes(p)} min.' if p.writes else 'Nothing to write.')


def firmware(args):
    """Pick the firmware to write (online.prepare) and say which on stderr. Returns the Check."""
    want = args.online or (not args.offline and settings.check_firmware())
    result = online.prepare(online=want, log=lambda line: print(line, file=sys.stderr))
    if result.status == 'needs_installer':
        print(f'{result.manifest.label} is out, but it needs the new installer: {online.RELEASES_URL}',
              file=sys.stderr)
    if core.FIRMWARE_SOURCE == 'downloaded':
        print(f'Using Halcyon {core.RELEASE.removeprefix("halcyon-")} firmware downloaded from GitHub.',
              file=sys.stderr)
    elif want and result.status == 'offline' and result.error != 'offline':
        print(f"Couldn't check GitHub for new firmware ({result.error}). Using this download's.", file=sys.stderr)
    return result


def status(args):
    checked = firmware(args)
    port = the_port()
    try:
        device = read_device(port, settings.backups_root())
    except core.UnknownFirmware as exc:
        if not args.json:
            raise
        print(json.dumps({'versions': exc.running, 'unrecognised': str(exc)}, indent=2))
        return 1
    p = plan.make_plan(device)
    versions = {**(device.running or {}), 'gb_core': gb_core(device)}
    if args.json:
        print(json.dumps({'versions': device.running, 'gb_core': gb_core(device), 'layout': device.layout,
                          'mac': device.mac, 'earlier_backup': device.earlier,
                          'rows': [dataclasses.asdict(r) for r in p.rows], 'steps': p.steps,
                          'estimate_s': p.estimate_s,
                          'firmware': {'release': core.RELEASE, 'source': core.FIRMWARE_SOURCE},
                          'needs_installer': checked.manifest.release if checked.status == 'needs_installer'
                          else None}, indent=2))
        return 0
    print(json.dumps(versions))
    print(f'Layout: {device.layout}. This installer: Project Halcyon {core.INSTALLER_VERSION}.')
    print_plan(p)
    return 0


def parse_only(text):
    keys = [k.strip() for k in text.split(',') if k.strip()]
    unknown = [k for k in keys if k not in ITEMS]
    if unknown or not keys:
        raise argparse.ArgumentTypeError(f"unknown item {', '.join(repr(k) for k in unknown) or repr(text)} "
                                         f"in --only: use {', '.join(ITEMS)}")
    return frozenset(keys)


def local_images(args):
    """Check --mcu and --gb-image before the Chromatic is touched. Returns ({step: Path} or None, notes)."""
    images, notes = {}, {}
    try:
        if args.mcu:
            info = core.check_mcu_image(args.mcu)
            images['mcu'] = Path(args.mcu)
            notes['mcu'] = f'local build {info[1]}'
        if args.gb_image:
            core.check_core_image(args.gb_image)
    except (OSError, ValueError) as exc:
        raise Usage(str(exc)) from exc
    if args.gb_image:
        path = Path(args.gb_image)
        images['fpga_gb'] = path
        notes['gb'] = f'local build {path.name}'
    return images or None, notes


def update(args):
    images, notes = local_images(args)
    firmware(args)
    port = the_port()
    root = Path(args.backup_dir) if args.backup_dir else settings.backups_root()
    device = read_device(port, root)
    asked = ITEMS if args.all else args.only
    gb = {'halcyon': 'experimental'}.get(args.gb, args.gb)
    if asked is None and images:
        # The defaults, plus the items a local build was given for.
        defaults = plan.make_plan(device, plan.Choice(None, gb))
        asked = frozenset(r.key for r in defaults.rows if r.ticked and r.key in ITEMS)
    if asked is not None and images:
        asked = frozenset(asked) | {item for item, step in (('mcu', 'mcu'), ('gb', 'fpga_gb')) if step in images}
    choice = plan.Choice(None if asked is None else frozenset(asked), gb, args.fresh_backup)
    p = plan.make_plan(device, choice)
    print(json.dumps(device.running))
    print_plan(p, notes)
    if asked is not None:
        for row in p.rows:
            if row.key in ITEMS and row.locked and row.ticked and row.key not in asked:
                print(f'+ {row.label}: {row.reason}')
    if 'fpga_gb' in (images or {}) and not p.row('gb').ticked:
        reason = p.row('gb').reason or 'it is not ticked'
        raise Stop(f'The Game Boy core is not written in this plan ({reason}), so --gb-image would be ignored. '
                   'Nothing was written.')
    if args.mcu_alias and p.writes and p.writes != ['mcu']:
        raise Stop('This Chromatic needs more than the MCU firmware, so halcyon_mcu.py stops here. To see and write '
                   'the whole plan, run: python halcyon.py update. Nothing was written.')
    if not p.writes:
        return 0
    if args.no_backup and p.writes != ['mcu']:
        raise Stop(core.NO_BACKUP_CORES)
    if not args.yes and input('Write this? [y/N] ').strip().lower() != 'y':
        print('Nothing was written.')
        return 1
    folder = root / ('Halcyon-backup-' + stamp())
    core.run(port, folder, print, choice=choice, sleep=sleep, expect=device, images=images,
             backup=not args.no_backup, roots=settings.known_roots())
    return 0


def backup(args):
    port = the_port()
    root = Path(args.backup_dir) if args.backup_dir else settings.backups_root()
    core.backup_only(port, root / ('Halcyon-backup-' + stamp()), print, sleep=sleep, programmer=False)
    return 0


def restore(args):
    root = settings.backups_root()
    if args.backup:
        chosen = Path(args.backup)
        if chosen.is_dir():
            chosen = chosen / 'mcu-backup.bin'
    else:
        if not core.device_ports():
            raise Stop('No Chromatic was found over USB serial. To restore without it, name the backup: '
                       'python halcyon.py restore PATH. Nothing was written.')
        port = the_port()
        mac = core.read_mac(port)
        if not mac:
            raise Stop('The Chromatic did not give its MAC address, so its backup cannot be found. '
                       'Name the backup: python halcyon.py restore PATH. Nothing was written.')
        chosen = core.restore_backup(mac, [root, *settings.known_roots()])
        if chosen is None:
            raise Stop(f'No backup of this Chromatic ({mac}) was found in the backups folders. Nothing was written.')
    _, app = core.check_restore_backup(chosen)
    risk = core.connected_restore_risk(root)
    print(f'Restore {chosen} (MCU {app}) and the ChroMagic 1.0.1 FPGA.')
    if risk:
        print(risk)
    if risk and not args.allow_unknown:
        if args.yes:
            raise Stop('--yes does not cover this. To restore anyway, add --allow-unknown. Nothing was written.')
        if input('Type RESTORE to go on: ').strip().lower() != 'restore':
            print('Nothing was written.')
            return 1
    elif not args.yes and input('Write this? [y/N] ').strip().lower() != 'y':
        print('Nothing was written.')
        return 1
    core.restore(chosen, root / ('Halcyon-restore-' + stamp()), print, sleep=sleep)
    return 0


def online_flags(sub):
    net = sub.add_mutually_exclusive_group()
    net.add_argument('--online', action='store_true', help='check GitHub for newer firmware even if turned off')
    net.add_argument('--offline', action='store_true', help="use only the firmware in this download")


def parser():
    top = argparse.ArgumentParser(prog='halcyon.py', description=__doc__.split('\n\n')[0])
    sub = top.add_subparsers(dest='command', required=True)
    s = sub.add_parser('status', help="show the Chromatic's versions and what an update would write")
    s.add_argument('--json', action='store_true', help='print it as JSON')
    online_flags(s)
    s.set_defaults(func=status)

    u = sub.add_parser('update', help='write what differs (or the items in --only)')
    which = u.add_mutually_exclusive_group()
    which.add_argument('--only', type=parse_only, help='comma-separated: ' + ','.join(ITEMS))
    which.add_argument('--all', action='store_true', help='write every item, current or not')
    u.add_argument('--gb', choices=('standard', 'halcyon', 'experimental'),
                   help='the Game Boy core: standard or halcyon (default: the installed one; experimental is the old name)')
    u.add_argument('--mcu', metavar='PATH', help='a local MCU build (Halcyon, or Magic Trick 1.0.0-beta.17)')
    u.add_argument('--gb-image', metavar='PATH', help='a local Game Boy core (Gowin .fs)')
    kind = u.add_mutually_exclusive_group()
    kind.add_argument('--fresh-backup', action='store_true', help='make a full backup even if one of this unit exists')
    kind.add_argument('--no-backup', action='store_true',
                      help='read only the partition table (MCU-only updates; keep an earlier backup)')
    u.add_argument('--backup-dir', metavar='DIR', help='the backups folder (default: the installer\'s)')
    online_flags(u)
    u.add_argument('--yes', action='store_true', help='don\'t ask before writing')
    u.add_argument('--mcu-alias', action='store_true', help=argparse.SUPPRESS)   # halcyon_mcu.py: MCU-only or refuse
    u.set_defaults(func=update)

    b = sub.add_parser('backup', help='a full, verified MCU backup; nothing is written')
    b.add_argument('--backup-dir', metavar='DIR', help='the backups folder (default: the installer\'s)')
    b.set_defaults(func=backup)

    r = sub.add_parser('restore', help='return to the state saved before the first install')
    r.add_argument('backup', nargs='?', metavar='BACKUP',
                   help='an mcu-backup.bin or its folder (default: the newest of this Chromatic)')
    r.add_argument('--yes', action='store_true', help='don\'t ask before writing')
    r.add_argument('--allow-unknown', action='store_true',
                   help="restore even if the Chromatic runs firmware this installer doesn't know (ModRetro's beta, for "
                        "example) or can't be read; its save states can be lost")
    r.set_defaults(func=restore)
    return top


def main(argv=None):
    argv = sys.argv[1:] if argv is None else list(argv)
    if len(argv) == 5 and argv[0] == '--read-flash':
        return halcyon_mcu.read_flash_child(argv[1:])
    try:
        args = parser().parse_args(argv)
    except SystemExit as exc:
        return exc.code if isinstance(exc.code, int) else 2
    core.reader_command = reader_command
    try:
        with core.PROCESS_LOCK:   # one installer or halcyon.py at a time on the Chromatic
            return args.func(args)
    except Usage as exc:
        print('halcyon.py: ' + str(exc), file=sys.stderr)
        return 2
    except (Stop, ValueError, OSError) as exc:
        print('STOPPED: ' + str(exc))
        return 1


if __name__ == '__main__':
    sys.exit(main())
