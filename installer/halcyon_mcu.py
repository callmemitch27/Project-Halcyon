"""Install a Project Halcyon MCU app on a Chromatic that already runs Magic Trick 1.0 or Halcyon.

    python3 halcyon_mcu.py ../mcu/build-wifi/halcyon-0.2.1-mcu.bin [--backup-dir DIR] [--no-backup] [--yes]

App-only: it writes the MCU application at 0x260000 and nothing else. The FPGA cores and the
partition table must already be Magic Trick's (install Magic Trick 1.0.0-beta.28 first). It uses
the installer's own steps: a verified 4 MiB MCU backup first, then write and verify.

Going back to Magic Trick: run it with installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin.
The Magic Trick installer's Restore backup takes only the backup from the first install (stock
layout), not the backups made here; the Magic Trick installer also refuses to update or
uninstall while a Halcyon build runs, so go back to Magic Trick first.
Needs only esptool (pip install esptool==4.13.0); it never runs the FPGA programmer.
"""
import argparse, datetime, json, os, sys, time
from pathlib import Path

import core

MAGIC_TRICK_RELEASE = '1.0.0-beta.17'   # installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin, for going back

def check_image(path):
    """Refuse anything that isn't an ESP-IDF mcu_fw app the installer recognises and that fits the slot."""
    data = Path(path).read_bytes()
    if len(data) > core.THREE_SYSTEMS_APP[1]:
        raise ValueError(f'{path} is {len(data)} bytes; the MCU app slot holds {core.THREE_SYSTEMS_APP[1]}.')
    info = core.app_info(data, 0) if data else None
    if not core.known_app(info):
        raise ValueError(f'{path} is not an mcu_fw app with a version the installer recognises ({info}).')
    if not info[1].startswith('halcyon-') and info[1] != MAGIC_TRICK_RELEASE:
        raise ValueError(f'{path} reports version {info[1]}: not a Halcyon build or Magic Trick {MAGIC_TRICK_RELEASE}.')
    return info


def reader_command():
    # The installer's reader child is app.py, which needs the GUI's dependencies. Use this file instead.
    return [sys.executable, str(Path(__file__).resolve()), '--read-flash']


def wait_for_version(log, sleep=time.sleep, window=120):
    """The write ends with a hard reset. Ask the Chromatic for its versions without the FPGA programmer."""
    sleep(8)
    waited, after = 8, None
    while waited < window:
        ports = core.device_ports()
        if len(ports) == 1:
            try:
                after = core.version(ports[0])
            except (OSError, ValueError):
                after = None
            if after is not None:
                return after
        sleep(3)
        waited += 3
    return after


def install(image, backup_root, log=print, sleep=time.sleep, backup=True):
    info = check_image(image)
    ports = core.device_ports()
    if len(ports) != 1:
        raise ValueError('Connect exactly one Chromatic, switched on and in its menu. Nothing was written.')
    port = ports[0]
    core.check_port_access(port)
    running = core.version(port)
    log('Device versions: ' + json.dumps(running))
    if not core.known_running(running) or not running.get('fpga', '').startswith('50.'):
        raise ValueError('This Chromatic is not running Magic Trick 1.0 or Halcyon. Install Magic Trick 1.0.0-beta.28 '
                         'with its installer first. Nothing was written.')
    folder = Path(backup_root) / ('Halcyon-backup-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S'))
    s = core.Session(port, folder, log, 'halcyon-mcu', sleep)
    if backup:
        _, layout, _ = s.backup()
    else:
        # Without a backup the layout comes from the partition table alone.
        folder.mkdir(parents=True, exist_ok=False)
        table = folder / 'partition-table.bin'
        core.read_flash(port, core.TABLE_OFFSET, 0xC00, table, log)
        layout = core.classify(core.parse_table(table.read_bytes()))
        log('No backup made (--no-backup).')
    if layout != 'three-systems':
        raise ValueError('The MCU uses the stock partition layout, not Magic Trick\'s. Install Magic Trick 1.0.0-beta.28 '
                         'with its installer first. Nothing was written.')
    s.checkpoint('mcu_write_started', image=str(image), image_version=info[1])
    log(f'Writing {image} (mcu_fw {info[1]}) at 0x{core.THREE_SYSTEMS_APP[0]:06x}.')
    core.write_and_verify(s.port, core.THREE_SYSTEMS_APP[0], image, log)
    s.checkpoint('mcu_verified')
    log('Written and verified. Waiting for the Chromatic to restart…')
    after = wait_for_version(log, sleep)
    if after is not None and after.get('mcu') == 'v' + info[1]:
        s.checkpoint('complete', confirmed=after)
        log('Done: ' + json.dumps(after) + '. Turn the Chromatic off and on once. Backup: ' + str(folder))
    else:
        s.checkpoint('complete_unconfirmed', after=after)
        log('Written and verified, but the Chromatic did not confirm its version (' + json.dumps(after) + '). '
            'Turn it off and on. If it does not start, run this script again with the Magic Trick firmware '
            '(installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin).')
    return folder


def main(argv):
    if len(argv) == 6 and argv[1] == '--read-flash':
        try:
            core.read_flash_session(argv[2], int(argv[3], 16), int(argv[4], 16), argv[5])
        except BaseException as exc:
            print('A fatal error occurred: ' + str(exc), flush=True)
            sys.stdout.flush()
            os._exit(2)
        sys.stdout.flush()
        os._exit(0)
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('image', help='the build from mcu/tools/build_wifi.sh (mcu/build-wifi/halcyon-<version>-mcu.bin)')
    parser.add_argument('--backup-dir', default=str(Path.home() / 'Documents'),
                        help='where the Halcyon-backup-<time> folder goes (default: ~/Documents)')
    parser.add_argument('--no-backup', action='store_true', help='skip the 4 MiB backup (keep an earlier one)')
    parser.add_argument('--yes', action='store_true', help='don\'t ask before writing')
    args = parser.parse_args(argv[1:])
    info = check_image(args.image)
    print(f'Image: mcu_fw {info[1]}, {Path(args.image).stat().st_size} bytes.')
    question = 'Write this app' if args.no_backup else 'Back up the MCU, then write this app'
    if not args.yes and input(question + '? Keep USB and power connected. [y/N] ').strip().lower() != 'y':
        print('Nothing was written.')
        return 1
    core.reader_command = reader_command
    try:
        install(args.image, args.backup_dir, backup=not args.no_backup)
    except ValueError as exc:
        print('STOPPED: ' + str(exc))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
