"""Read-only: show what a connected Chromatic runs, including which Game Boy core is installed.

    python3 halcyon_versions.py

Prints the MCU, FPGA and Chromatic versions, and 'gb_core': 'stock', 'opt-in' or 'unknown'.
The stock and opt-in Game Boy cores both report FPGA 50.1 (the minor number names the slot, and
core switching relies on it), so the Game Boy core comes from the installer's core record in MCU
flash. Reading it briefly resets the MCU. Nothing is ever written. Needs only esptool and pyserial.
"""
import json, os, sys, tempfile

import core
import halcyon_mcu


def main(argv):
    if len(argv) == 6 and argv[1] == '--read-flash':
        return halcyon_mcu.main(argv)
    ports = core.device_ports()
    if not ports:
        print('No Chromatic found. Connect it by USB and switch it on.')
        return 1
    core.reader_command = lambda: [sys.executable, os.path.abspath(__file__), '--read-flash']
    try:
        with tempfile.TemporaryDirectory() as folder:
            running = core.version(ports[0])
            cores = core.read_installed_cores(ports[0], folder, log=lambda *_: None)
    except ValueError as exc:
        print('STOPPED: ' + str(exc))
        return 1
    print(json.dumps({**running, 'gb_core': cores['gb']}))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
