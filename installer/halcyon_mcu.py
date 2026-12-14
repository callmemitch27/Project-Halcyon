"""Install a Project Halcyon MCU app on a Chromatic. Now an alias:

    python3 halcyon_mcu.py IMAGE [--backup-dir DIR] [--no-backup] [--yes]

runs python3 halcyon.py update --only mcu --mcu IMAGE (with the same options): a verified MCU backup
first, then write and verify the app at 0x260000. Run halcyon.py directly; this alias is removed one
release later. check_image (Halcyon builds and Magic Trick 1.0.0-beta.17, the way back) and the
--read-flash child entry stay here.
Needs only esptool (pip install esptool==4.13.0) for an MCU-only update; it never runs the FPGA programmer.
"""
import argparse, os, sys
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


wait_for_version = core.wait_for_version   # the esptool-only wait, now in core


def read_flash_child(args):
    """The reader child of core.read_flash: PORT OFFSET SIZE OUT. Never returns."""
    try:
        core.read_flash_session(args[0], int(args[1], 16), int(args[2], 16), args[3])
    except BaseException as exc:
        print('A fatal error occurred: ' + str(exc), flush=True)
        sys.stdout.flush()
        os._exit(2)
    sys.stdout.flush()
    os._exit(0)


def main(argv):
    if len(argv) == 6 and argv[1] == '--read-flash':
        return read_flash_child(argv[2:])
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('image', help='the build from mcu/tools/build_wifi.sh (mcu/build-wifi/halcyon-<version>-mcu.bin)')
    parser.add_argument('--backup-dir', help='where the Halcyon-backup-<time> folder goes (default: the installer\'s '
                                             'backups folder)')
    parser.add_argument('--no-backup', action='store_true', help='skip the 4 MiB backup (keep an earlier one)')
    parser.add_argument('--yes', action='store_true', help='don\'t ask before writing')
    args = parser.parse_args(argv[1:])
    print('halcyon_mcu.py is now: python halcyon.py update --only mcu --mcu IMAGE')
    import halcyon
    return halcyon.main(['update', '--only', 'mcu', '--mcu', args.image] +
                        ['--backup-dir', args.backup_dir] * bool(args.backup_dir) +
                        ['--no-backup'] * args.no_backup + ['--yes'] * args.yes)


if __name__ == '__main__':
    sys.exit(main(sys.argv))
