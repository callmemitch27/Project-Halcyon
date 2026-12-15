# Recovery: getting back to a working Chromatic

> **Beta firmware, installed at your own risk.** Halcyon is an independent community mod, built on Magic Trick. Neither is made, endorsed or supported by ModRetro. Installing it rewrites your Chromatic's MCU and FPGA firmware. It may void your warranty. If something goes wrong, the steps below are the only official way back. There is no warranty (see the GPL-3.0 license).

Read this page **before** you install.

## The one file that matters

Every run of the installer saves an MCU backup in a new folder: `Halcyon-backup-<date>/mcu-backup.bin`, inside the installer's backups folder (`Documents/Project Halcyon/backups` unless you changed it with **Change folder**; the choice is remembered in `~/.halcyon-installer.json`). `halcyon.py` and `halcyon_mcu.py` use the same folder. Backups made by older installers are in `Magic-Trick-backup-<date>/`. A later update of the same Chromatic may reuse an earlier full backup instead of reading the flash again; the new folder's `backup.json` names it. The **first** one, made before Halcyon or Magic Trick was ever installed, is your way back to how the device was. Its `backup.json` says `"layout": "stock"`.

- Copy that folder somewhere safe (a second drive or a cloud folder you control) as soon as the install finishes.
- Keep it private. It holds your device's settings, including saved Wi-Fi credentials if you set any.
- Never share it in an issue or a chat.

## Why the device stays recoverable

- The installer never writes the MCU bootloader and never erases the whole flash. The MCU's built-in ROM loader can always be reached over USB.
- The FPGA is programmed through a separate USB programming chip. It works whatever the FPGA flash holds, even after an interrupted write.
- The Chromatic's USB serial port is provided by the FPGA. When the FPGA isn't running a working core, the serial port is missing, but the programming chip still works. **More > Restore a backup…** on the Update tab repairs the FPGA first for exactly this reason.
- The installer writes the MCU partition table last. Until then, your old firmware still starts.

## What happened → what to do

| What you see | Do this |
|---|---|
| The installer ends on **Almost done** (common on Windows after Uninstall or Restore) | Everything was written and verified; only the final check couldn't reach the firmware. Turn the Chromatic off and on, wait for its menu, then press **Check again**. |
| The installer stopped with an error during install or update | Press **Update** again (or run `python halcyon.py update`). It picks up where it left off. |
| "Another Project Halcyon installer or halcyon.py is using the Chromatic" | Only one installer window or `halcyon.py` uses the Chromatic at a time. Let the other one finish (or close it), then try again. The lock goes away by itself when that program ends. |
| An FPGA write failed after all its attempts | Unplug, power-cycle, reconnect, then run the same operation again. |
| The screen stays dark after a failed FPGA write | Run the installer again. If no Chromatic port is listed, use **More > Restore a backup…** on the Update tab (it doesn't need one). |
| "The USB programmer stopped responding" or "The FPGA isn't answering", or the screen goes dark while the cable is plugged in | Unplug the USB cable, wait 5 seconds, plug it back in with the Chromatic switched on, then run the same operation again. |
| Linux: "This user can't open the Chromatic's serial port" or "USB programmer isn't accessible" | Nothing was written. Add the udev rule from [Linux: USB permissions](../installer/README.md#linux-usb-permissions), replug the Chromatic, then run the same operation again. |
| "The Chromatic did not enter its programming mode" | Nothing was written. Turn the Chromatic off and on, stay in its menu without starting a game, wait a minute, then run the same operation again. Seen once, within a minute after the firmware resumed a game on the other game system at power-on. The installer already waits and retries twice before showing this. |
| The installer refuses with "partition table checksum" or "unsupported layout" | Use **More > Restore a backup…** on the Update tab. |
| The Chromatic starts but Settings → About shows the wrong versions | Press **Update** again, or use **More > Uninstall**. `python halcyon.py status` shows what the Chromatic runs. If a different version answered after a write, the installer stops with an error rather than call it done: run the update again. |
| You want Halcyon gone | **More > Uninstall** on the Update tab, then ModRetro's updater if you want full stock. |
| Uninstall refuses ("no earlier application") | Use **More > Restore a backup…** on the Update tab. |
| ModRetro's updater or ChroMagician fails on the FPGA | Expected while Halcyon is installed. **More > Uninstall** (or **More > Restore a backup…**) on the Update tab first. |

**A faint high-pitched whine during install, update or restore is normal.** It starts while the MCU is held in programming mode (most likely the power circuitry) and stops when the installer finishes. Don't unplug because of it.

## The steps, in order

Try each step only if the one before it didn't work.

### 1. Run the same operation again

Every write is checked, and the installer works out what is already done. A rerun is always safe. FPGA writes often fail a few times before they go through; that's normal, and the installer retries up to 12 times on its own.

If the Chromatic isn't detected: unplug it, turn it off and on, plug it back in, close ModRetro's updater, ChroMagician and any serial monitor. The Update tab looks for it again every second or so.

### 2. Uninstall

**More > Uninstall (back to ChroMagic)** writes the ChroMagic 1.0.1 FPGA and switches the MCU back to the application you had before Halcyon (or Magic Trick) was installed. That application was never touched by the install. Your settings stay as they are now.

### 3. Restore a backup

**More > Restore a backup…** (or `python halcyon.py restore`) puts the device back the way your first backup saved it, whatever state it's in now:

1. Choose `mcu-backup.bin` from your **first** install. The app offers this Chromatic's newest backup from your backups folders first; check it is the one marked stock layout. The installer refuses a backup made while Halcyon or Magic Trick was installed, and a file that doesn't match its `backup.json`.
2. It saves a copy of the current flash, if it can be read, into a new `Halcyon-restore-<date>` folder.
3. It writes the ChroMagic 1.0.1 FPGA (retrying as needed), waits for the Chromatic to reconnect, then writes and verifies your saved MCU flash (everything from the partition table on, including your settings).

This takes 10–20 minutes. The device ends up with the ChroMagic 1.0.1 FPGA and the MCU application you had before. If you started from stock, the application is stock again, and step 4 finishes the job.

### 4. Back to full stock

After **More > Uninstall** or **More > Restore a backup…**, ModRetro's official updater works normally again. Use it to install stock firmware. Don't use it before then: it can't write the FPGA while Halcyon is installed, and it doesn't retry.

### 5. Still stuck

Open an issue with your `installation.json` (from the newest backup or restore folder) and the installer's log. Say which operating system you used. **Never attach `mcu-backup.bin` or `pre-restore-flash.bin`**, ROMs or saves.

Please don't try `esptool erase_flash`, other people's flash dumps, or random FPGA images. Each one makes recovery harder. An erased flash loses the settings and calibration your backup holds.

## What has been tested on hardware

These paths were tested with Magic Trick 1.0's installer, which Halcyon's installer is built on.

| Path | Tested on hardware |
|---|---|
| Install from ChroMagic 1.0.1 / art-series | Yes |
| Update an existing Magic Trick 1.0 install, including from a half-written FPGA slot | Yes |
| Uninstall to ChroMagic | Yes |
| Restore backup from an installed Magic Trick 1.0 | Yes |
| Restore backup after an interrupted partition-table write (installer refused the device) | Yes |
| Restore backup with a blank FPGA slot 0 (dark screen, no USB serial port) | Yes |
| Install from stock 4.6 | Yes |
| Uninstall back to the stock application, then ModRetro's updater to full stock | Yes |
| Restore backup, then ModRetro's updater to full stock | Yes |
| Windows x64: install from stock, update, uninstall to stock (needs ModRetro's USB driver setup first) | Yes |
| Windows: Restore backup (and refusing a Magic Trick backup) | Yes |
| Windows: Check again after an Almost done ending | Not yet |
| Linux x64 (Arch-based): install from stock, uninstall to stock (needs the udev rule first) | Yes |

This is a beta tested on a small number of devices. If your situation isn't covered here, stop and open an issue before you try anything else.
