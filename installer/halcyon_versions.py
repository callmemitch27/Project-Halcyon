"""Read-only: show what a connected Chromatic runs, including which Game Boy core is installed. Now an alias:

    python3 halcyon_versions.py

runs python3 halcyon.py status, which prints the MCU, FPGA and Chromatic versions with 'gb_core'
('stock', 'opt-in' or 'unknown'), then what an update would write. Reading the partition table and
the core record briefly resets the MCU. Nothing is ever written. Needs only esptool and pyserial.
Run halcyon.py directly; this alias is removed one release later.
"""
import sys

import halcyon_mcu


def main(argv):
    if len(argv) == 6 and argv[1] == '--read-flash':
        return halcyon_mcu.main(argv)
    print('halcyon_versions.py is now: python halcyon.py status')
    import halcyon
    return halcyon.main(['status'])


if __name__ == '__main__':
    sys.exit(main(sys.argv))
