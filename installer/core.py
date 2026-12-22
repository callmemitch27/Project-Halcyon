"""Project Halcyon installer (built on Magic Trick's): three-system firmware install, upgrade and uninstall with backup gates."""
import dataclasses, functools, hashlib, json, os, re, struct, subprocess, sys, threading, time
from pathlib import Path
import fpga, plan

RELEASE = 'halcyon-1.5.0'          # MCU firmware this installer installs
INSTALLER_VERSION = '1.5.0'
FIRMWARE_DIR = Path(getattr(sys, '_MEIPASS', Path(__file__).parent)) / 'firmware'
IMAGES = {
    'mcu': ('halcyon-1.5.0-mcu.bin', 'b993c2013b6bab08ce12ca85967b1287b375b667b7a8f240ad8557db20c8c093'),
    'table_three_systems': ('partition-table-three-systems.bin', '20e934b5a603f40f0851baf5e5037dd36f9f1c4c2f413f6ca47757de986203a6'),
    'table_stock': ('partition-table-stock.bin', '7f00b6c042a89b15b0cac534f82ed988caf29278ff5700b0c511eb1b5bb7c820'),
    'fpga_gb': ('halcyon-gb-gbc.fs', 'e4f138052de164c44369e6186314ae44d78dbb22f549734ec1f7fcc2620d239c'),
    'fpga_gg': ('halcyon-game-gear.fs', '6449e08b0eb07d8062e35ec391d2739ab4ebf7052219dd52548d29550614ba32'),
    'fpga_nes': ('halcyon-nes.fs', '003e0cfc7b08bd232d61258374d7b9e648edbb1fffcee055ac2e249308c4ff27'),
    'fpga_lynx': ('halcyon-lynx.fs', 'c657cdc953fc0b112445a4477234a1c18cd20643254806f8768f5209d603a1e2'),
    'fpga_chromagic': ('chromagic-1.0.1-fpga.fs', '79791d915060a9898c9be6adc7ab22f298cbea9619c6bb765b8667db62c337a2'),
}
# Images the installer can use only when the download bundles them. 'fpga_gb_next' is the opt-in
# Halcyon GB/GBC core (fpga/cores/gb-gbc-next), written to slot 0 in place of 'fpga_gb'. A digest
# of None means no Gowin build of it is bundled, and it is never offered.
OPTIONAL_IMAGES = {
    'fpga_gb_next': ('halcyon-gb-gbc-next.fs', '1c6dc3ca0d5e44c06ce1220979ed087ade9f3416a093eb61f5557c87568f9d00'),
}
# Game Boy cores earlier releases wrote to slot 0 (the fpga_gb and fpga_gb_next digests in this file at each
# release, from git history), so a unit on an older core still reads as Standard or Experimental: an old
# Experimental core is rebuilt as Experimental, never silently put on Standard.
PAST_GB_CORES = {
    '6adccae0e5286b185d6a5f72381d45a78e1996b530a59a0705d5b2f51599aaad': 'opt-in',   # gb-gbc-next, 1.3.0
    '6799e1b8c0d80da5eaecf677b42872507fc59531e9069f305fae8af3e0cdfa83': 'stock',    # 1.3.0
    '7c1c028b19ea2413b6e2ed0ec8d22bda76123f3fb919dbfe81ee314d59a872de': 'opt-in',   # gb-gbc-next, 1.2.0
    '957cc70290cc92db99d5b43713e51691d63aed2b5521a9dafa0b88c8dffedb4b': 'stock',    # 1.2.0
    'c5326635e6aa65dc4915c9b133f4afe31be6ba8a78544aadb05212e1ff1310f9': 'stock',    # 0.3.0, 1.0.0
    '5750b2333752a37062ea6aab04f11d8848cf4ec86ee80955d0f6230d65004919': 'stock',    # 0.2.0, 0.2.1
    '65f12f8006faca7d3db691e0f8219c0060089308e910d20616a6a6a36a5d2503': 'stock',    # 0.1.0, Magic Trick beta.27
    '6d3bf3dabc947fc4865ce8e749426afea3888d18040bc772ff284a4b62ff33bc': 'stock',    # Magic Trick installer beta.12
    '4d9c4da100d480c947ed4742bd79eab810c6019559e3fc01370b717d65fe81f2': 'stock',    # Magic Trick installer beta.10
    'cf69fbcd12999ac389572c5db231f047102dfb8596f0de672ce6db468913e121': 'stock',    # Magic Trick installer beta.9
    '5210fb75d41977324339b88c7fd5ecd665049a4921d145cd670cf574b66ca7e0': 'stock',    # Magic Trick installer beta.8
    'cc4de5b69bf5afe6e06566ea7fde32bd2cc09b4c16e7845a066eae08fd1f6a11': 'stock',    # Magic Trick installer beta.6
    '9ac2459b9fd62d9f7be8e6f0a4b514db8a582334ff7418db657abea14f10f795': 'stock',    # Magic Trick installer beta
}
TABLE_OFFSET = 0x8000
STOCK_APP = (0x10000, 0x100000)
THREE_SYSTEMS_APP = (0x260000, 0x1A0000)
DATA_PARTITIONS = [(1, 2, 0x9000, 0x6000), (1, 1, 0xF000, 0x1000)]   # nvs, phy_init
SLOT_GB, SLOT_GG, SLOT_LYNX, SLOT_NES = 0x000000, 0x100000, 0x200000, 0x300000
# Each core boots the next one on a reload: GB -> GG -> NES -> Lynx -> GB (static
# multiboot addresses); a power-on always starts the GB/GBC core in slot 0. The NES
# slot used to be left alone (on some units it held a ChroMagic copy, never booted).
# The Game Gear core boots the NES slot next, so both are always installed together.
# Which bundled core each FPGA slot holds, as written and verified by this installer. Reading
# the FPGA flash back isn't repeatable while a core runs, so the installer keeps its own record
# in an MCU flash sector that no partition uses (0x110000-0x260000 is free in both layouts).
# A core is skipped only if this record, the three-systems layout and the running FPGA version
# all agree; anything else rewrites both cores as before.
CORE_RECORD_OFFSET, CORE_RECORD_SIZE = 0x25F000, 0x1000
CORE_RECORD_MAGIC = b'MTCORES1'
# Progress events for the installer window: emit('plan', steps=[...]) and emit('step', key=...).
EVENT_HOOK = None


def emit(kind, **data):
    if EVENT_HOOK is not None:
        try:
            EVENT_HOOK(kind, data)
        except Exception:
            pass


# The 'chromatic' value the firmware reports (CONFIG_CHROMATIC_FW_ID_STR) follows RELEASE, so a
# test or feature release never needs this line edited: halcyon-1.5.0-test.1 reports
# 'Halcyon 1.5.0-test.1 (ChroMagic)'. ChroMagician needs 'ChroMagic' in it and at most 32 characters.
TARGET = {'mcu': 'v' + RELEASE, 'fpga': '50.1',
          'chromatic': 'Halcyon ' + RELEASE.removeprefix('halcyon-') + ' (ChroMagic)'}
assert len(TARGET['chromatic']) <= 32, TARGET['chromatic']
# A JTAG reset boots the slot the running core points to next, so after installation
# any core may be running (50.1 GB, 50.2 GG, 50.3 Lynx, 50.4 NES); a real power-on always starts the Game Boy core.
INSTALLED = dict(TARGET, fpga=('50.1', '50.2', '50.3', '50.4'))

# Online firmware (online.py): a newer release's images, downloaded and checked, replace the bundled ones.
# A release whose firmware.json asks for a newer installer than MIN_INSTALLER allows is never used: raise
# MIN_INSTALLER to the release's INSTALLER_VERSION when it changes what the installer must know (an image
# key, the partition layout, the flashing steps, FPGA version numbers, the MCU version pattern).
MIN_INSTALLER = '1.3.0'
IMAGE_PATHS = {}               # key -> a downloaded image's path, in place of FIRMWARE_DIR / name
FIRMWARE_SOURCE = 'bundled'    # or 'downloaded'
_BUNDLED = dict(RELEASE=RELEASE, IMAGES=dict(IMAGES), OPTIONAL_IMAGES=dict(OPTIONAL_IMAGES),
                PAST_GB_CORES=dict(PAST_GB_CORES))


def _targets(release):
    target = {'mcu': 'v' + release, 'fpga': '50.1',
              'chromatic': 'Halcyon ' + release.removeprefix('halcyon-') + ' (ChroMagic)'}
    if len(target['chromatic']) > 32:
        raise ValueError(f'{release} is too long a release name for the Chromatic.')
    return target, dict(target, fpga=('50.1', '50.2', '50.3', '50.4'))


def use_firmware(release, images, optional, paths, past_gb_cores=None):
    """Install from a downloaded release: images/optional are {key: (name, sha256)} like IMAGES, paths
    {key: Path} for the files not bundled. The bundled Game Boy cores become past cores, so a unit on
    them still reads as Standard or Experimental."""
    global RELEASE, TARGET, INSTALLED, IMAGES, OPTIONAL_IMAGES, PAST_GB_CORES, IMAGE_PATHS, FIRMWARE_SOURCE
    if set(images) != set(_BUNDLED['IMAGES']) or set(optional) != set(_BUNDLED['OPTIONAL_IMAGES']):
        raise ValueError('That firmware has other images than this installer knows.')
    target, installed = _targets(release)
    past = dict(_BUNDLED['PAST_GB_CORES'])
    past.update(past_gb_cores or {})
    past[_BUNDLED['IMAGES']['fpga_gb'][1]] = 'stock'
    if _BUNDLED['OPTIONAL_IMAGES']['fpga_gb_next'][1]:
        past[_BUNDLED['OPTIONAL_IMAGES']['fpga_gb_next'][1]] = 'opt-in'
    RELEASE, TARGET, INSTALLED = release, target, installed
    IMAGES, OPTIONAL_IMAGES, PAST_GB_CORES = dict(images), dict(optional), past
    IMAGE_PATHS, FIRMWARE_SOURCE = {k: Path(v) for k, v in paths.items()}, 'downloaded'


def use_bundled():
    """Back to the firmware in this download."""
    global RELEASE, TARGET, INSTALLED, IMAGES, OPTIONAL_IMAGES, PAST_GB_CORES, IMAGE_PATHS, FIRMWARE_SOURCE
    if FIRMWARE_SOURCE == 'bundled':
        return   # already: keep the tables as they are (tests patch them in place)
    RELEASE = _BUNDLED['RELEASE']
    TARGET, INSTALLED = _targets(RELEASE)
    IMAGES, OPTIONAL_IMAGES = dict(_BUNDLED['IMAGES']), dict(_BUNDLED['OPTIONAL_IMAGES'])
    PAST_GB_CORES, IMAGE_PATHS, FIRMWARE_SOURCE = dict(_BUNDLED['PAST_GB_CORES']), {}, 'bundled'


def bundled_release():
    return _BUNDLED['RELEASE']

# Applications this installer recognises in a backup. Anything else is refused.
KNOWN_APP = re.compile(r'0\.13\.[0-8](?:-art\d+(?:-wifi\d+)?)?|three-systems-mb\d+|1\.0\.0-beta(?:\.\d+)?|'
                       r'halcyon-\d+\.\d+\.\d+(?:-[0-9a-z.]+)?')   # Project Halcyon builds
KNOWN_RUNNING_MCU = re.compile(r'v(?:' + KNOWN_APP.pattern + r')')
KNOWN_RUNNING_FPGA = re.compile(r'18\.\d+|50\.[1234]')
# ModRetro's release name in 'chromatic' ('v4.6'). The releases this installer knows are 4.x: a 5 or later (their
# beta is called v5.13) is not known, even if its MCU and FPGA numbers are ones listed above.
NEWER_MODRETRO = re.compile(r'v?(?:[5-9]|[1-9]\d+)\.\d')

UNKNOWN_TITLE = "This Chromatic runs firmware this installer doesn't know"
MAYBE_BETA = "It may be ModRetro's beta or a newer ModRetro release."
FPGA_UNREAD = ("The FPGA didn't give its version. Turn the Chromatic off and on, wait for its menu, then try again. "
               'Nothing was written.')


class Unsupported(ValueError):
    """An intact partition table or MCU application that isn't one this installer knows (a file's or a unit's)."""
    def __init__(self, message, what):
        super().__init__(message)
        self.what = what


class UnknownFirmware(ValueError):
    """The connected Chromatic runs firmware that isn't Halcyon, Magic Trick, ChroMagic or a stock version this
    installer knows. what: the evidence, in words. running: its fwversion reply, or None. body: the message
    without its title (the window shows the two apart)."""
    def __init__(self, what, running=None):
        self.what, self.running = what, running
        if (running or {}).get('fpga', '').startswith('50.'):   # ModRetro's updater was run over Halcyon
            back = ("Its FPGA still has a Halcyon or Magic Trick core, which ModRetro's updater is not expected to "
                    'replace. The way back is Restore, with the backup from your first install. ')
        else:
            back = ("To install Halcyon, first use ModRetro's updater on the normal (not beta) channel to put its "
                    'normal firmware back. ')
        self.body = f"{what}. {MAYBE_BETA} Nothing was written. {back}The beta's save states may be lost when you do."
        super().__init__(f'{UNKNOWN_TITLE}: {self.body}')

    @classmethod
    def versions(cls, running):
        what = f"MCU {_shown(running.get('mcu'))}, FPGA {_shown(running.get('fpga'))}"
        if NEWER_MODRETRO.match(running.get('chromatic', '')):
            what += f", release {_shown(running['chromatic'])}"
        return cls(what, running)

    @classmethod
    def app(cls, version, running=None):
        return cls(f'MCU application {_shown(version)}', running)


def _shown(text):
    """A version string from the device, safe to show: printable and short."""
    return ''.join(c for c in str(text) if c.isprintable())[:40] or 'unknown'


def image(key):
    """Return the path of an image (bundled, or downloaded by online.py) after checking its SHA-256."""
    name, digest = IMAGES[key] if key in IMAGES else OPTIONAL_IMAGES[key]
    if name is None or digest is None:
        raise ValueError(f'This download has no {key} image. Nothing was written.')
    path = IMAGE_PATHS[key] if key in IMAGE_PATHS else FIRMWARE_DIR / name
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        if key in IMAGE_PATHS:
            raise ValueError(f'Downloaded firmware {name} is missing or damaged. Turn off "Check GitHub for new '
                             'firmware" in More, or delete the folder ' + str(path.parent) + '. Nothing was written.')
        raise ValueError(f'Bundled firmware {name} is missing or damaged. Extract the complete download. Nothing was written.')
    return path


def check_images(keys=None):
    return {k: image(k) for k in (IMAGES if keys is None else keys)}


def bundled(key):
    """True if an optional image is in this download and intact."""
    try:
        image(key)
        return True
    except (ValueError, OSError):
        return False


def gb_core_key(gb_next=False):
    """The image written to the Game Boy slot (0): the stock core, or the opt-in next core."""
    if not gb_next:
        return 'fpga_gb'
    if not bundled('fpga_gb_next'):
        raise ValueError('This download has no Halcyon Game Boy core. Nothing was written.')
    return 'fpga_gb_next'


def digest(key):
    return (IMAGES[key] if key in IMAGES else OPTIONAL_IMAGES[key])[1]


def is_chromatic(vid, pid):
    """The FPGA's USB descriptor puts the player number (set by the MCU) in the low byte of the
    product ID: 0x0101 for player 1, and 0x0100 until a working MCU has set it, for example while
    the MCU can't boot. Accept any player number."""
    return vid == 0x374e and pid is not None and pid & 0xFF00 == 0x0100


def device_ports():
    from serial.tools.list_ports import comports
    return [p.device for p in comports() if is_chromatic(p.vid, p.pid)]


def version(port, timeout=20, trace=None):
    """Ask the running firmware for its versions. Opening the port can restart the MCU.
    trace, if given, receives raw console text and any errors (used by --status).

    The stock console only takes commands for a few seconds after its first prompt, then
    ignores input until the next reset. Windows often opens the port too late for that,
    so if a plain read gets no answer, restart the MCU with the port open and ask right away."""
    for baud, reset, listen in ((115200, False, timeout), (115200, True, RESET_LISTEN), (2000000, False, timeout)):
        try:
            found = _ask_version(port, baud, reset, listen, trace)
        except DownloadMode:
            raise
        except (OSError, ValueError) as exc:
            if trace: trace(f'[{baud}] open failed: {exc}')
            continue
        if found is not None:
            return found
    raise ValueError('No firmware version response.')


RESET_LISTEN = 10   # seconds to listen after restarting the MCU


class DownloadMode(ValueError):
    """The MCU restarted into its ROM loader instead of the application. Seen on Windows right
    after an FPGA write; only a power cycle brings the application back."""


def _set_rts(p, state):
    p.rts = state
    p.dtr = p.dtr   # Windows usbser.sys only sends the new RTS state along with a DTR update (as esptool does)


def _ask_version(port, baud, reset, listen, trace):
    import serial
    if trace:   # tracing is diagnostics only; it must never end an attempt
        raw_trace = trace
        def trace(text):
            try:
                raw_trace(text)
            except Exception:
                pass
    tag = f'[{baud}{" after restart" if reset else ""}] '
    p = serial.Serial(port=None, baudrate=baud, timeout=.1, write_timeout=2)
    p.dtr = False; p.rts = False; p.port = port   # stock firmware's console is silent with DTR on
    p.open()
    try:
        if reset:   # esptool's hard reset: RTS pulls the MCU's EN low
            if trace: trace(tag + 'restarting the MCU')
            _set_rts(p, True); time.sleep(.1); _set_rts(p, False)
        every = .3 if reset else 1
        data = b''; last = 0; deadline = time.monotonic() + listen
        early = None
        while time.monotonic() < deadline:
            try:
                chunk = p.read(4096)
            except (OSError, ValueError) as exc:
                if trace: trace(tag + f'read failed: {exc}')
                return None
            if chunk and trace:
                trace(tag + chunk.decode('ascii', errors='replace'))
            data = (data + chunk)[-65536:]
            if reset and b'waiting for download' in data:
                # The MCU came up in its ROM loader instead of the app; only a power cycle helps.
                if trace: trace(tag + 'the MCU started in download mode; power-cycle the Chromatic')
                raise DownloadMode('The Chromatic needs to be turned off and on.')
            for match in re.findall(rb'\{[^{}]+\}', data):
                try:
                    obj = json.loads(match)
                    if all(isinstance(obj.get(k), str) for k in ('mcu', 'fpga', 'chromatic')):
                        if obj['fpga'] != '0.0':
                            return obj
                        # Just after the MCU starts (on macOS, opening the port restarts it), the
                        # console can answer before the FPGA has reported its version. Ask again.
                        early, data = obj, b''
                        break
                except (ValueError, UnicodeDecodeError):
                    pass
            if time.monotonic() - last > every:
                last = time.monotonic()
                try:
                    # Ctrl-U clears a half-typed line; works on Magic Trick and stock consoles.
                    p.write(b'\x15\rfwversion\r'); p.flush()
                except (OSError, ValueError) as exc:   # a write timeout must not end the attempt
                    if trace: trace(tag + f'write failed: {exc}')
        return early
    finally:
        try:
            p.close()
        except (OSError, ValueError):
            pass


def known_running(v):
    return (KNOWN_RUNNING_MCU.fullmatch(v.get('mcu', '')) is not None and
            KNOWN_RUNNING_FPGA.fullmatch(v.get('fpga', '')) is not None and
            NEWER_MODRETRO.match(v.get('chromatic', '')) is None)


def check_running(running):
    """Refuse a unit whose versions this installer doesn't know. None (no reply) passes: old stock firmware has
    no fwversion command."""
    if running is None or known_running(running):
        return
    if running.get('fpga') == '0.0' and known_running(dict(running, fpga='50.1')):
        raise ValueError(FPGA_UNREAD)   # the MCU answered before the FPGA did: a failed read, not other firmware
    raise UnknownFirmware.versions(running)


def parse_table(table):
    """Parse an ESP-IDF partition table, requiring its MD5 record."""
    entries = []
    for i in range(0, 0xC00, 32):
        record = table[i:i + 32]
        if record[:2] == b'\xeb\xeb':
            if hashlib.md5(table[:i]).digest() != record[16:32]:
                raise ValueError('Partition table checksum mismatch. Nothing was written.')
            return entries
        if record[:2] == b'\xff\xff':
            raise ValueError('Partition table checksum missing. Nothing was written.')
        magic, typ, subtype, offset, size = struct.unpack('<HBBII', record[:12])
        if magic != 0x50AA:
            raise ValueError('Unrecognized partition table. Nothing was written.')
        entries.append((typ, subtype, offset, size))
    raise ValueError('Invalid partition table. Nothing was written.')


def classify(entries):
    apps = [e[2:] for e in entries if e[0] == 0]
    data = [e for e in entries if e[0] != 0]
    if data != DATA_PARTITIONS:
        raise Unsupported('Unsupported data partitions. Nothing was written.', 'a different partition layout')
    if apps == [STOCK_APP]:
        return 'stock'
    if apps == [THREE_SYSTEMS_APP]:
        return 'three-systems'
    raise Unsupported('Unsupported application layout. Nothing was written.', 'a different partition layout')


def core_record(slots):
    """One flash sector recording {slot offset: SHA-256 of the bundled .fs written there}."""
    body = json.dumps({f'0x{slot:06x}': digest for slot, digest in sorted(slots.items())}).encode()
    blob = CORE_RECORD_MAGIC + len(body).to_bytes(2, 'little') + body + hashlib.sha256(body).digest()
    return blob + b'\xff' * (CORE_RECORD_SIZE - len(blob))


def parse_core_record(flash):
    """Read the record from a full MCU flash image. Anything unexpected reads as 'nothing known'."""
    return parse_core_sector(flash[CORE_RECORD_OFFSET:CORE_RECORD_OFFSET + CORE_RECORD_SIZE])


def parse_core_sector(sector):
    """Read the record from its own flash sector (see parse_core_record)."""
    if not sector.startswith(CORE_RECORD_MAGIC):
        return {}
    size = int.from_bytes(sector[8:10], 'little')
    body, digest = sector[10:10 + size], sector[10 + size:10 + size + 32]
    if len(body) != size or 10 + size + 32 > CORE_RECORD_SIZE or hashlib.sha256(body).digest() != digest:
        return {}
    try:
        items = json.loads(body)
    except ValueError:
        return {}
    if not isinstance(items, dict):
        return {}
    return {int(k, 16): v for k, v in items.items()
            if re.fullmatch(r'0x[0-9a-f]{6}', k) and isinstance(v, str) and re.fullmatch(r'[0-9a-f]{64}', v)}


def gb_core(record, running=None):
    """Which Game Boy / Game Boy Color core slot 0 holds, from the core record: 'stock', 'opt-in'
    or 'unknown'. Both report FPGA 50.1 (the minor number is the slot, which core switching relies
    on), so the record is the only way to tell. A core written by another tool reads as 'unknown'
    only if that tool also cleared the record; the installer's own writes always update it."""
    if running is not None and not running.get('fpga', '').startswith('50.'):
        return 'unknown'
    written = record.get(SLOT_GB)
    if written == IMAGES['fpga_gb'][1]:
        return 'stock'
    if written is not None and written == OPTIONAL_IMAGES['fpga_gb_next'][1]:
        return 'opt-in'
    return PAST_GB_CORES.get(written, 'unknown')   # a core an earlier release wrote


def read_installed_cores(port, folder, log=print):
    """Read only the core record sector (4 KiB) and return {'gb': gb_core(...), 'record': {...}}.
    Nothing is written. The read briefly resets the MCU, as the backup does."""
    path = Path(folder) / 'core-record.bin'
    running = version(port)
    read_flash(port, CORE_RECORD_OFFSET, CORE_RECORD_SIZE, path, log)
    record = parse_core_sector(path.read_bytes())
    return {'gb': gb_core(record, running), 'record': record}


def fpga_plan(layout, running, record, gb_key='fpga_gb'):
    """Which FPGA writes an install needs:
    (write ChroMagic first, write Game Gear, write NES, write Lynx, write Game Boy).
    A wrapper over plan.make_plan, which decides it, and written_steps."""
    device = plan.Device(layout, running, record, None, None)
    p = plan.make_plan(device, plan.Choice(gb='experimental' if gb_key == 'fpga_gb_next' else 'standard'))
    steps = written_steps(device, p)
    return (p.temporary, 'fpga_gg' in steps, 'fpga_nes' in steps, 'fpga_lynx' in steps, 'fpga_gb' in steps)


def written_steps(device, p):
    """The plan's steps as run writes them (plan.Plan.run_steps, decided by make_plan): Game Gear + NES ticked
    by default because it differs writes only the slot whose record differs; a user tick writes both."""
    return list(p.run_steps)


def plan_images(p, steps=None):
    """The bundled images the plan's writes use."""
    names = {'mcu': 'mcu', 'table': 'table_three_systems', 'fpga_gb': p.gb_key}
    return [names.get(step, step) for step in (p.steps if steps is None else steps) if step not in plan.NOT_WRITES]


def app_info(data, offset):
    """Return (project, version) from the ESP-IDF app descriptor at offset, or None."""
    if data[offset] != 0xE9:
        return None
    desc = data[offset + 0x20:offset + 0x120]
    if len(desc) != 256 or struct.unpack('<I', desc[:4])[0] != 0xABCD5432:
        return None
    ver = desc[16:48].split(b'\0', 1)[0].decode('ascii', errors='replace')
    project = desc[48:80].split(b'\0', 1)[0].decode('ascii', errors='replace')
    return project, ver


def known_app(info):
    return info is not None and info[0] == 'mcu_fw' and KNOWN_APP.fullmatch(info[1]) is not None


def validate_backup(data):
    """Check a full 4 MiB MCU backup. Returns (layout, running app version)."""
    if len(data) != 0x400000:
        raise ValueError('Backup is incomplete. Nothing was written.')
    if data[0x1000] != 0xE9:
        raise ValueError('No valid bootloader in the backup. Nothing was written.')
    layout = classify(parse_table(data[TABLE_OFFSET:TABLE_OFFSET + 0xC00]))
    offset = STOCK_APP[0] if layout == 'stock' else THREE_SYSTEMS_APP[0]
    info = app_info(data, offset)
    if not known_app(info):
        raise Unsupported('Unsupported MCU application ' + (info[1] if info else 'image') + '. Nothing was written.',
                          'MCU application ' + _shown(info[1] if info else 'unknown'))
    return layout, info[1]


def of_unit(check, data, running=None):
    """check(data) for data just read from the connected Chromatic: what isn't known there is its firmware."""
    try:
        return check(data)
    except Unsupported as exc:
        raise UnknownFirmware(exc.what, running) from exc


def unit_layout(table, running=None):
    """The layout from a connected Chromatic's partition table. A damaged table stays a plain ValueError."""
    return of_unit(lambda data: classify(parse_table(data)), table, running)


# esptool runs in its own process so a stuck serial port can never hang the installer: if it prints
# nothing for this long it is stopped. Its progress output arrives at least every few seconds.
ESPTOOL_IDLE_TIMEOUT = 120
FATAL_EXIT_GRACE = 15
ESPTOOL_STUCK = ('The MCU tool stopped responding. Unplug the USB cable, wait 5 seconds, plug it back in '
                 '(keep the Chromatic switched on), then run the same operation again.')


def esptool_command():
    """The bundled esptool, run as a child process (app.py handles --esptool in the packaged app)."""
    if getattr(sys, 'frozen', False):
        return [sys.executable, '--esptool']
    return [sys.executable, '-m', 'esptool']


def reader_command():
    """Our resilient flash reader (read_flash_session), run as a child process."""
    if getattr(sys, 'frozen', False):
        return [sys.executable, '--read-flash']
    return [sys.executable, str(Path(__file__).with_name('app.py')), '--read-flash']


def run_tool(port, args, idle_timeout=None):
    """Run esptool; returns the end of its output."""
    return run_child(esptool_command() + ['--chip', 'esp32', '--port', port, '--baud', '115200'] + list(args), idle_timeout)


def run_child(cmd, idle_timeout=None):
    idle_timeout = ESPTOOL_IDLE_TIMEOUT if idle_timeout is None else idle_timeout
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0) if sys.platform == 'win32' else 0)
    last_output, tail, fatal = [time.monotonic()], [], []

    def pump():
        while True:
            chunk = proc.stdout.read1(4096)
            if not chunk:
                return
            last_output[0] = time.monotonic()
            text = chunk.decode('utf-8', errors='replace')
            tail.append(text); del tail[:-40]
            if 'A fatal error occurred' in text or 'FatalError' in text or 'Traceback' in text:
                fatal.append(text)
            sys.stdout.write(text); sys.stdout.flush()

    reader = threading.Thread(target=pump, daemon=True)
    reader.start()
    def last_line():
        lines = [l for l in ''.join(tail).replace('\r', '\n').splitlines() if l.strip()]
        fatal_lines = [l for l in lines if 'A fatal error occurred' in l]   # more useful than a trailing help link
        return (fatal_lines or lines)[-1] if lines else f'exit code {proc.returncode}'

    while proc.poll() is None:
        quiet = time.monotonic() - last_output[0]
        if fatal and quiet > FATAL_EXIT_GRACE:
            # Seen on Windows: after an error the tool can hang while closing the serial port.
            proc.kill(); proc.wait(); reader.join(5)
            raise ValueError('The MCU tool failed: ' + last_line())
        if quiet > idle_timeout:
            proc.kill(); proc.wait()
            raise ValueError(ESPTOOL_STUCK)
        time.sleep(0.2)
    reader.join(5)
    if proc.returncode:
        raise ValueError('The MCU tool failed: ' + last_line())
    return ''.join(tail)


TOOL_ATTEMPTS = 3
READ_CHUNK = 0x10000      # 64 KiB per read; a failed chunk is re-read on a fresh connection
READ_ATTEMPTS = 6


def read_flash(port, offset, size, path, log):
    """Read flash into path through the resilient reader child. Over Windows USB serial the
    Chromatic's link drops the odd byte during long reads, so a single esptool read_flash of
    4 MiB fails at a random point; reading in chunks and retrying a failed one fixes that."""
    path = Path(path)
    if path.exists():
        path.unlink()
    run_child(reader_command() + [port, hex(offset), hex(size), str(path)])
    if not path.is_file() or path.stat().st_size != size:
        raise ValueError('Reading the MCU flash did not complete. Nothing was written.')


def read_flash_session(port, offset, size, out, chunk=READ_CHUNK, attempts=READ_ATTEMPTS, baud=115200):
    """Runs in the child process: connect once, read chunk by chunk, reconnect and re-read a chunk
    that fails. Writes out only when every byte has been read."""
    import serial
    from esptool.cmds import detect_chip
    from esptool.util import FatalError
    esp, data, pos, end = None, bytearray(), offset, offset + size

    def connect():
        e = detect_chip(port, baud, 'default_reset').run_stub()
        e.flash_spi_attach(0)
        e.flash_set_parameters(0x400000)
        return e

    def drop(e):
        try:
            e._port.close()
        except Exception:
            pass

    try:
        while pos < end:
            n = min(chunk, end - pos)
            for attempt in range(1, attempts + 1):
                try:
                    if esp is None:
                        esp = connect()
                    block = esp.read_flash(pos, n)
                    if len(block) != n:
                        raise FatalError(f'short read ({len(block)} of {n} bytes)')
                    break
                except (FatalError, OSError, serial.SerialException, struct.error) as exc:
                    print(f'Read at 0x{pos:06x} failed ({exc}); reconnecting and retrying '
                          f'(attempt {attempt} of {attempts}).', flush=True)
                    if esp is not None:
                        drop(esp)
                    esp = None
                    if attempt == attempts:
                        raise
                    time.sleep(1)
            data += block
            pos += n
            print(f'Read {round(100 * (pos - offset) / size)}% of the MCU flash.', flush=True)
        Path(out).write_bytes(bytes(data))
    finally:
        if esp is not None:
            try:
                esp.hard_reset()
            except Exception:
                pass
            drop(esp)


PORT_GONE = ("doesn't exist", 'No such file or directory', 'could not open port')


def write_and_verify(port, offset, path, log=print, sleep=time.sleep, programmer=True):
    """Write and verify one image. A failed attempt is retried: rewriting the same data is safe.
    If the port disappeared (seen right after the FPGA restart: the Chromatic's USB went away again
    about 11 s later), wait for the Chromatic to come back, maybe under a new name, before retrying.
    Returns the port that worked. Without the programmer (an MCU-only run) the FPGA is never restarted."""
    for attempt in range(1, TOOL_ATTEMPTS + 1):
        try:
            run_tool(port, ['--before', 'default_reset', '--after', 'hard_reset', 'write_flash',
                            '--flash_mode', 'dio', '--flash_freq', '40m', '--flash_size', '4MB', hex(offset), str(path)])
            run_tool(port, ['verify_flash', hex(offset), str(path)])
            return port
        except ValueError as exc:
            if attempt == TOOL_ATTEMPTS:
                raise
            log(f'MCU write at 0x{offset:06x} failed ({exc}); retrying.')
            if any(text in str(exc) for text in PORT_GONE):
                sleep(5)   # let the port finish going away before looking for it again
                port = wait_for_device(log, sleep, programmer=programmer)


def write_record(port, folder, slots, log):
    """Write the core record (see CORE_RECORD_OFFSET) through esptool, which verifies it."""
    path = Path(folder) / 'core-record.bin'
    path.write_bytes(core_record(slots))
    return write_and_verify(port, CORE_RECORD_OFFSET, path, log)


NOT_BACK = ('The Chromatic did not come back over USB. Nothing more was written. Turn it off and on, wait for '
            'its menu, then run the same operation again.')


def wait_for_device(log, sleep, timeout=45, programmer=True):
    """After an FPGA write the USB serial port (provided by the FPGA) disappears while the
    FPGA reboots, and can come back under a new name. Wait for exactly one Chromatic.
    Without the programmer (an MCU-only run) the FPGA is never restarted: if the Chromatic
    doesn't come back, it fails with NOT_BACK instead."""
    for round_ in range(2 if programmer else 1):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            ports = device_ports()
            if len(ports) == 1:
                sleep(3)   # let the MCU finish starting before esptool resets it
                return ports[0]
            sleep(1)
        if not programmer:
            raise ValueError(NOT_BACK)
        if round_ == 0:
            log('The Chromatic has not reconnected yet; restarting its FPGA from flash.')
            fpga.reset(log)
    raise ValueError('The Chromatic did not reconnect over USB after the FPGA write. Unplug and reconnect it, '
                     'then run the installer again.')


def reconnect_after_fpga(log, sleep):
    """Restart the FPGA from flash (this also restarts the MCU), then find the Chromatic again.
    Issue #11: on one Chromatic every esptool attempt after the FPGA writes failed with "Serial
    data stream stopped" until the FPGA was restarted. The cause isn't known: our own
    installs from stock 4.6 (FPGA 18.14) never needed the restart."""
    log('Restarting the FPGA before writing to the MCU again.')
    try:
        fpga.reset(log)
    except (fpga.ProgrammerError, subprocess.TimeoutExpired) as exc:
        log(f'The FPGA restart did not complete ({exc}); waiting for the Chromatic anyway.')
    sleep(8)   # let the old USB port go away before looking for the new one
    return wait_for_device(log, sleep)


BACKUP_ROUNDS = 3
# Issue #19 (Magic Trick): reading the full 4 MiB backup takes about 6 minutes at every install.
# On a Chromatic that already runs Project Halcyon or Magic Trick (the three-systems layout) a full
# backup can't be restored anyway (Restore needs the one made on the standard layout), so when a
# full, intact backup of the same unit (matched by its MAC address) is already in the folder next
# to the new one, only the parts the installer needs are read. A unit on the standard layout is
# always backed up in full.
QUICK_REGIONS = [(0x0, 0x10000), (CORE_RECORD_OFFSET, 0x2000)]   # bootloader, table, NVS; core record, app header
MAC_PATTERN = re.compile(r'MAC:\s*((?:[0-9a-f]{2}:){5}[0-9a-f]{2})', re.I)


def read_mac(port):
    """The MCU's MAC address (identifies the unit), or None if it can't be read."""
    try:
        output = run_tool(port, ['read_mac'])
    except Exception:   # optional: any failure only means a full backup
        return None
    match = MAC_PATTERN.search(output) if isinstance(output, str) else None
    return match.group(1).lower() if match else None


class DeviceLock:
    """One owner at a time for the device; try_take never blocks."""
    def __init__(self):
        self._mutex = threading.Lock()   # guards _owner: held means _owner is not None
        self._owner = None

    def try_take(self, owner):
        if owner is None:
            raise ValueError('A device lock owner needs a name.')
        with self._mutex:
            if self._owner is not None:
                return False
            self._owner = owner
            return True

    def release(self, owner):
        """Only the owner releases; anyone else is ignored."""
        with self._mutex:
            if self._owner is not None and self._owner == owner:
                self._owner = None

    def owner(self):
        with self._mutex:
            return self._owner


DEVICE_LOCK = DeviceLock()

# One installer or halcyon.py at a time on the Chromatic, across processes: a lock on a file in the home folder.
# The OS lets go of it when the process ends, however it ends, so a crash never leaves it held.
LOCK_FILE = Path.home() / '.halcyon-installer.lock'
DEVICE_IN_USE = ('Another Project Halcyon installer or halcyon.py is using the Chromatic. Wait until it finishes, '
                 'then try again. Nothing was written.')


class DeviceInUse(ValueError):
    """Another process holds PROCESS_LOCK."""


def _lock_handle(handle):
    """Lock an open file without waiting (msvcrt on Windows, flock elsewhere). True if it is now held."""
    try:
        if sys.platform == 'win32':
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except OSError:
        return False


def _unlock_handle(handle):
    try:
        if sys.platform == 'win32':
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_UN)
    except OSError:
        pass   # closing the file lets go of it anyway


class ProcessLock:
    """The cross-process lock on LOCK_FILE. Re-entrant within a process (install calls run; halcyon.py holds it
    for a whole command); DEVICE_LOCK still orders the window's own threads. If the file can't be opened (an
    unwritable home folder), only DEVICE_LOCK guards."""
    def __init__(self):
        self._mutex = threading.Lock()
        self._handle = None
        self._depth = 0

    def try_take(self):
        with self._mutex:
            if self._depth:
                self._depth += 1
                return True
            try:
                handle = open(LOCK_FILE, 'a+b')
            except OSError:
                handle = None
            if handle is not None and not _lock_handle(handle):
                handle.close()
                return False
            self._handle, self._depth = handle, 1
            return True

    def release(self):
        with self._mutex:
            if not self._depth:
                return
            self._depth -= 1
            if not self._depth and self._handle is not None:
                _unlock_handle(self._handle)
                self._handle.close()
                self._handle = None

    def busy(self):
        """True if another process holds it now (a probe: taken and let go at once)."""
        if not self.try_take():
            return True
        self.release()
        return False

    def __enter__(self):
        if not self.try_take():
            raise DeviceInUse(DEVICE_IN_USE)
        return self

    def __exit__(self, *exc):
        self.release()


PROCESS_LOCK = ProcessLock()


def exclusive(work):
    """Run work holding PROCESS_LOCK; refuse with DEVICE_IN_USE, before anything is touched, if another
    process holds it."""
    @functools.wraps(work)
    def held(*args, **kwargs):
        with PROCESS_LOCK:
            return work(*args, **kwargs)
    return held


def earlier_backup(folder, mac, roots=None):
    """The newest intact full backup of this unit in folder's parent (and in each of roots): (folder, backup.json),
    or None. One made on the standard layout (the one Restore needs) is preferred."""
    if not mac:
        return None
    found = []
    searched = [Path(folder).parent]
    for root in roots or ():
        if Path(root) not in searched:
            searched.append(Path(root))
    for meta_path in (m for root in searched for m in root.glob('*/backup.json')):
        try:
            meta = json.loads(meta_path.read_text())
            if meta.get('mac') != mac or meta.get('reused_from'):
                continue
            data = (meta_path.parent / 'mcu-backup.bin').read_bytes()
            if hashlib.sha256(data).hexdigest() != meta.get('sha256'):
                continue
            validate_backup(data)
        except (OSError, ValueError, AttributeError):
            continue
        found.append((meta.get('layout') == 'stock', meta_path.parent.name, meta_path.parent, meta))
    if not found:
        return None
    best = max(found, key=lambda f: (f[0], f[1]))
    return best[2], best[3]


def restore_backup(mac, roots):
    """For Restore: this unit's newest full backup (one made on the standard layout preferred) in any of roots,
    as its mcu-backup.bin path, or None."""
    roots = [Path(r) for r in roots]
    found = earlier_backup(roots[0] / 'Halcyon-restore', mac, roots) if mac and roots else None
    return found[0] / 'mcu-backup.bin' if found else None


BACKUP_SETTLE = 60   # seconds
NOT_PROGRAMMABLE = ('The Chromatic did not enter its programming mode, so the backup could not be read. Nothing was '
                    'written. Turn the Chromatic off and on, stay in its menu without starting a game, wait a minute, '
                    'then run the installer again.')


class Session:
    """Backup folder, checkpoints and the backup itself, shared by install and uninstall."""
    def __init__(self, port, backup_dir, log, operation, sleep=time.sleep, programmer=True):
        """programmer=False (an MCU-only run): waiting for the Chromatic never restarts its FPGA."""
        self.port, self.log, self.sleep, self.programmer = port, log, sleep, programmer
        self.folder = Path(backup_dir)
        self.state = {'operation': operation, 'release': RELEASE, 'installer': INSTALLER_VERSION, 'stage': 'starting'}

    def checkpoint(self, stage, **extra):
        self.state.update(stage=stage, **extra)
        (self.folder / 'installation.json').write_text(json.dumps(self.state, indent=2))

    def read(self, offset, size, path):
        """read_flash, retried while the MCU won't enter its programming mode."""
        for round_ in range(1, BACKUP_ROUNDS + 1):
            try:
                read_flash(self.port, offset, size, path, self.log)
                return
            except ValueError as exc:
                text = str(exc).lower()
                if 'connect' not in text and 'boot mode' not in text:
                    raise
                if round_ == BACKUP_ROUNDS:
                    raise ValueError(NOT_PROGRAMMABLE) from exc
                # Seen for about a minute after Magic Trick resumed a game on the other core at
                # power-on: every reset left the MCU outside its programming mode. It passes on its own.
                self.log('The MCU did not enter its programming mode (the Chromatic may still be starting a game). '
                         f'Waiting {BACKUP_SETTLE} seconds and trying again. Nothing has been written.')
                self.sleep(BACKUP_SETTLE)
                self.port = wait_for_device(self.log, self.sleep, programmer=self.programmer)

    def quick_read(self):
        """The parts of the flash the installer uses, in an otherwise blank 4 MiB image."""
        data = bytearray(b'\xff' * 0x400000)
        for offset, size in QUICK_REGIONS:
            part = self.folder / f'part-{offset:06x}.bin'
            self.read(offset, size, part)
            data[offset:offset + size] = part.read_bytes()
            part.unlink()
        return bytes(data)

    def backup(self, reuse=False, roots=None):
        """roots: more backups folders to look in for an earlier full backup (settings.known_roots())."""
        emit('step', key='backup')
        self.folder.mkdir(parents=True, exist_ok=False)
        mac = read_mac(self.port)
        earlier = earlier_backup(self.folder, mac, roots) if reuse else None
        if earlier:
            data = self.quick_read()
            if unit_layout(data[TABLE_OFFSET:TABLE_OFFSET + 0xC00]) != 'stock':
                layout, app = of_unit(validate_backup, data)
                where, meta = earlier
                (self.folder / 'backup.json').write_text(json.dumps(
                    {'mac': mac, 'layout': layout, 'app': app, 'reused_from': str(where),
                     'reused_sha256': meta['sha256']}, indent=2))
                self.checkpoint('backup_reused', layout=layout, previous_app=app, reused_from=str(where))
                self.log(f'A full backup of this Chromatic is already in {where}, so only the parts the installer '
                         f'needs were read ({layout} layout, MCU {app}).')
                return data, layout, app
            self.log('This Chromatic is on the standard layout, so it gets a full backup.')
        path = self.folder / 'mcu-backup.bin'
        self.log('Backing up the 4 MiB MCU flash. Keep USB and power connected.')
        self.read(0, 0x400000, path)
        data = path.read_bytes()
        layout, app = of_unit(validate_backup, data)
        run_tool(self.port, ['verify_flash', '0x0', str(path)])
        (self.folder / 'backup.json').write_text(json.dumps(
            {'sha256': hashlib.sha256(data).hexdigest(), 'layout': layout, 'app': app, 'mac': mac}, indent=2))
        self.checkpoint('backup_verified', layout=layout, previous_app=app)
        self.log(f'Backup verified ({layout} layout, MCU {app}).')
        return data, layout, app


LINUX_ACCESS_HELP = ('On Linux, allow access to the Chromatic once: see "Linux: USB permissions" in the installer guide, '
                     'then unplug and replug the Chromatic. Nothing was written.')


def check_port_access(port, platform=sys.platform):
    """Linux: a serial port the user can't open would otherwise look like old firmware that doesn't answer."""
    if platform.startswith('linux') and os.path.exists(port) and not os.access(port, os.R_OK | os.W_OK):
        raise ValueError(f'This user can\'t open the Chromatic\'s serial port ({port}). ' + LINUX_ACCESS_HELP)


def preconditions(port, log, keys, programmer=True):
    emit('step', key='check')
    files = check_images(keys)
    if device_ports() != [port]:
        raise ValueError('Connect exactly one Chromatic and select its USB port. Nothing was written.')
    check_port_access(port)
    try:
        running = version(port)
    except ValueError:
        running = None   # older stock firmware has no fwversion command
    check_running(running)
    log('Device versions: ' + json.dumps(running))
    if programmer:
        fpga.preflight(log)
    return files, running


CONFIRM_WINDOW = 180   # seconds; Windows may install drivers for a new USB layout first


def matches(after, expected):
    # Lists too: installation.json stores the accepted FPGA versions as a JSON list.
    return after is not None and all(after.get(k) in (tuple(v) if isinstance(v, (tuple, list)) else (v,))
                                     for k, v in expected.items())


def recheck(folder):
    """After ALMOST DONE: the user power-cycled; ask the Chromatic again. Returns (confirmed, versions).
    On success the run's installation.json is marked complete."""
    path = Path(folder) / 'installation.json'
    state = json.loads(path.read_text())
    expected = state.get('expected')
    ports = device_ports()
    if not expected or len(ports) != 1:
        return False, None
    after = version(ports[0])
    if not matches(after, expected):
        return False, after
    state.update(stage='complete', confirmed_later=after)
    path.write_text(json.dumps(state, indent=2))
    return True, after


def wait_for_version(log, sleep=time.sleep, window=120):
    """The write ends with a hard reset. Ask the Chromatic for its versions without the FPGA programmer."""
    sleep(8)
    waited, after = 8, None
    while waited < window:
        ports = device_ports()
        if len(ports) == 1:
            try:
                after = version(ports[0])
            except (OSError, ValueError):
                after = None
            if after is not None:
                return after
        sleep(3)
        waited += 3
    return after


class NoVersionAnswer(ValueError):
    """Everything was written and verified, but the Chromatic never answered the version
    question after the restart (Windows driver setup, or download mode until a power cycle)."""


def not_confirmed(after):
    """The failure message of confirm (and confirm_without_programmer)."""
    return 'Flash verified, but the running version was not confirmed: ' + json.dumps(after) + '. Power-cycle and check Status.'


def confirm(expected, log, sleep, window=CONFIRM_WINDOW, programmer=True):
    """Restart and wait for the expected versions. The serial port is looked up again each time:
    its name can change (Windows gives the stock firmware's USB layout a new COM number).
    programmer=False skips the FPGA restart (see confirm_without_programmer)."""
    emit('step', key='confirm')
    if programmer:
        fpga.reset(log)
    sleep(8)
    after, waited, said, asked = None, 8, False, False
    while waited < window:
        try:
            ports = device_ports()
            if len(ports) == 1:
                if asked:
                    log('The Chromatic hasn\'t confirmed its version yet; asking again (up to 3 minutes).')
                asked = True
                waited += 50   # version() listens for up to about 50 s
                after = version(ports[0])
            elif not said:
                log('Waiting for the Chromatic to reconnect. The first time, Windows may set up drivers; '
                    'this can take a minute or two.')
                said = True
        except DownloadMode:
            log('The Chromatic restarted into its download mode, so it can\'t answer until it is turned off and on.')
            break
        except (OSError, ValueError):
            pass
        if matches(after, expected):
            return after
        sleep(3)
        waited += 3
    message = not_confirmed(after)
    raise NoVersionAnswer(message) if after is None else ValueError(message)


DEVICE_CHANGED = "Your Chromatic changed since it was read. Check again. Nothing was written."
NOTHING_TICKED = 'Nothing is ticked, so nothing was written.'
NO_EXPERIMENTAL = 'This download has no Halcyon Game Boy core. Nothing was written.'
INSTALL_IMAGES = ['mcu', 'table_three_systems', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_chromagic']


def earlier_label(folder, year=False):
    """The date of an earlier backup folder (Halcyon-backup-20261201-120000 gives '1 Dec', or '1 Dec 2026' with
    year), else its name."""
    import datetime
    name = Path(folder).name
    match = re.search(r'(\d{8})-\d{6}$', name)
    if not match:
        return name
    try:
        day = datetime.datetime.strptime(match.group(1), '%Y%m%d')
    except ValueError:
        return name
    return f'{day.day} {day:%b}' + (f' {day.year}' if year else '')


@exclusive
def inspect(port, folder, log=print, roots=None):
    """What the Chromatic has, for the pick list: versions, layout, core record, MAC and an earlier backup.
    About 8 KiB is read (the partition table and the core record sector); nothing is written.
    folder is the run's backup folder; it is not created. Earlier backups are looked for next to it and in roots.
    Firmware this installer doesn't know raises UnknownFirmware, by its versions before anything else is read. A
    unit that gives no versions is judged by its application's header (4 KiB more)."""
    import tempfile
    try:
        running = version(port)
    except DownloadMode:
        raise
    except ValueError:
        running = None   # older stock firmware has no fwversion command
    check_running(running)
    with tempfile.TemporaryDirectory() as tmp:
        table, sector = Path(tmp) / 'partition-table.bin', Path(tmp) / 'core-record.bin'
        read_flash(port, TABLE_OFFSET, 0xC00, table, log)
        layout = unit_layout(table.read_bytes(), running)
        if running is None:
            header = Path(tmp) / 'app-header.bin'
            read_flash(port, (STOCK_APP if layout == 'stock' else THREE_SYSTEMS_APP)[0], 0x1000, header, log)
            info = app_info(header.read_bytes(), 0)
            if not known_app(info):
                raise UnknownFirmware.app(info[1] if info else 'unknown')
        read_flash(port, CORE_RECORD_OFFSET, CORE_RECORD_SIZE, sector, log)
        record = parse_core_sector(sector.read_bytes()) if layout == 'three-systems' else {}
    mac = read_mac(port)
    earlier = earlier_backup(folder, mac, roots)
    return plan.Device(layout, running, record, mac, earlier_label(earlier[0]) if earlier else None)


def _check_gb_choice(p, images):
    if p.gb_key == 'fpga_gb_next' and 'fpga_gb' in p.steps and 'fpga_gb' not in images and not bundled('fpga_gb_next'):
        raise ValueError(NO_EXPERIMENTAL)


NO_BACKUP_CORES = ('Skipping the backup (--no-backup) is only for an update that writes nothing but the MCU firmware. '
                   'Nothing was written.')
LOCAL_STEPS = ('mcu', 'fpga_gb')   # the steps whose image a local build can replace (run's images=)


MAGIC_TRICK_RELEASE = '1.0.0-beta.17'   # installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin, the way back


def check_mcu_image(path):
    """A local MCU build: an ESP-IDF mcu_fw app that fits the slot and is a Halcyon build or Magic Trick
    1.0.0-beta.17. Returns (project, version). (halcyon_mcu.check_image.)"""
    data = Path(path).read_bytes()
    if len(data) > THREE_SYSTEMS_APP[1]:
        raise ValueError(f'{path} is {len(data)} bytes; the MCU app slot holds {THREE_SYSTEMS_APP[1]}.')
    info = app_info(data, 0) if data else None
    if not known_app(info):
        raise ValueError(f'{path} is not an mcu_fw app with a version the installer recognises ({info}).')
    if not info[1].startswith('halcyon-') and info[1] != MAGIC_TRICK_RELEASE:
        raise ValueError(f'{path} reports version {info[1]}: not a Halcyon build or Magic Trick {MAGIC_TRICK_RELEASE}.')
    return info


def fs_size(data):
    """The bytes a Gowin .fs bitstream writes: its lines of 0s and 1s are the bits ('//' lines are comments).
    None if it has other lines, or no bits."""
    bits = 0
    for line in data.splitlines():
        line = line.strip()
        if not line or line.startswith(b'//'):
            continue
        if line.strip(b'01'):
            return None
        bits += len(line)
    return bits // 8 or None


def check_core_image(path):
    """A Gowin .fs core whose bitstream fits one FPGA slot. Returns the bitstream's size in bytes."""
    path, slot = Path(path), SLOT_GG - SLOT_GB
    if path.suffix.lower() != '.fs' or not path.is_file():
        raise ValueError(f'{path} is not a Gowin .fs file.')
    size = fs_size(path.read_bytes())
    if size is None:
        raise ValueError(f'{path} is not a Gowin .fs file.')
    if size > slot:
        raise ValueError(f'{path} is a {size}-byte bitstream; a core slot holds {slot} (0x{slot:x}).')
    return size


def check_local_images(images):
    """Checks the local builds given to run. Returns {step: Path}."""
    images = {step: Path(path) for step, path in (images or {}).items()}
    for step, path in images.items():
        if step not in LOCAL_STEPS:
            raise ValueError(f'Only the MCU firmware and the Game Boy core can come from a local build, not {step}. '
                             'Nothing was written.')
        (check_mcu_image if step == 'mcu' else check_core_image)(path)
    return images


def _bundled_keys(keys, gb_key, images):
    """The bundled images still needed once images replaces some steps' files."""
    replaced = {key for step, key in (('mcu', 'mcu'), ('fpga_gb', gb_key)) if step in images}
    return [key for key in keys if key not in replaced]


def confirm_without_programmer(expected, log, sleep, window=CONFIRM_WINDOW):
    """confirm() for a plan that wrote only the MCU: the esptool write already restarted it, so the FPGA
    is not restarted. It keeps asking until the expected versions answer or the window ends, as confirm does."""
    return confirm(expected, log, sleep, window, programmer=False)


@exclusive
def run(port, backup_dir, log, choice=plan.Choice(), sleep=time.sleep, expect=None, *, images=None, backup=True,
        roots=None, _install=False):
    """Write the ticked items of a pick list plan (plan.make_plan), with the install's own write calls.
    expect is the Device the plan was shown for: if the Chromatic answers differently now, or its plan
    changed, nothing is written. A plan writing only the MCU never runs the FPGA programmer.
    images replaces the bundled file of a step with a local build: {'mcu': app.bin, 'fpga_gb': core.fs}.
    backup=False reads only the partition table instead of backing up, and only for an MCU-only plan.
    roots: more backups folders where an earlier full backup of this unit may be reused from.
    _install is install(): the MCU app is always written and the final check restarts the FPGA, as before."""
    if expect is not None and plan.versions_unread(expect):
        raise ValueError(plan.VERSIONS_UNREAD)   # a failed read, never a plan (the window and halcyon.py say so)
    images = check_local_images(images)
    shown = plan.make_plan(expect, choice) if expect is not None else None
    if shown is not None:
        _check_gb_choice(shown, images)
        if not shown.writes:
            raise ValueError(NOTHING_TICKED)
        if not backup and shown.writes != ['mcu']:
            raise ValueError(NO_BACKUP_CORES)
        keys = _bundled_keys(plan_images(shown), shown.gb_key, images)
        programmer = any(step.startswith('fpga_') for step in shown.writes) or shown.table
    elif choice.ticks is not None and set(choice.ticks) <= {'mcu'}:
        # Unless the device's locks add cores (checked after the backup), which only then needs the programmer.
        keys, programmer = _bundled_keys(['mcu'], None, images), False
    else:
        if not backup:
            raise ValueError(NO_BACKUP_CORES)
        gb_key = 'fpga_gb_next' if choice.gb == 'experimental' else 'fpga_gb'
        if gb_key == 'fpga_gb_next' and 'fpga_gb' not in images and not bundled(gb_key):
            raise ValueError(NO_EXPERIMENTAL)   # every core is written here, slot 0 included
        keys = _bundled_keys(INSTALL_IMAGES + [gb_key], gb_key, images)
        programmer = True
    programmer = programmer or _install
    files, running = preconditions(port, log, keys, programmer=programmer)
    if expect is not None and running != expect.running:
        raise ValueError(DEVICE_CHANGED)
    s = Session(port, backup_dir, log, 'install' if _install else 'update', sleep, programmer=programmer)
    if backup:
        data, layout, app = s.backup(reuse=not choice.fresh_backup, roots=roots)
        port = s.port   # can change if the backup had to restart the FPGA
        record = parse_core_record(data) if layout == 'three-systems' else {}
    else:
        # The old halcyon_mcu.py --no-backup: the layout comes from the partition table alone. The core
        # record only shapes core writes, which this refuses, so the one read for the shown plan is used.
        s.folder.mkdir(parents=True, exist_ok=False)
        table = s.folder / 'partition-table.bin'
        s.read(TABLE_OFFSET, 0xC00, table)
        port = s.port
        layout = unit_layout(table.read_bytes(), running)
        record = dict(expect.record) if expect is not None and layout == 'three-systems' else {}
        s.checkpoint('no_backup', layout=layout)
        log('No backup made (--no-backup).')
    device = plan.Device(layout, running, record, *((expect.mac, expect.earlier) if expect else (None, None)))
    p = plan.make_plan(device, choice)
    if _install and not p.row('mcu').ticked:
        ticked = frozenset(r.key for r in p.rows if r.ticked and r.key != 'backup') | {'mcu'}
        defaults = p
        p = plan.make_plan(device, plan.Choice(ticked, choice.gb, choice.fresh_backup))
        # install() adds the MCU to the defaults: Game Gear + NES stays a default tick, written per slot.
        dropped = {'fpga_gg', 'fpga_nes'} - set(defaults.run_steps)
        p = dataclasses.replace(p, run_steps=[step for step in p.run_steps if step not in dropped])
    if shown is not None and p.steps != shown.steps:
        s.checkpoint('device_changed')
        raise ValueError(DEVICE_CHANGED)
    _check_gb_choice(p, images)
    if not p.writes:
        s.checkpoint('nothing_ticked')
        raise ValueError(NOTHING_TICKED)
    if not backup and p.writes != ['mcu']:
        s.checkpoint('no_backup_refused')
        raise ValueError(NO_BACKUP_CORES)
    steps = written_steps(device, p)
    files.update(check_images([k for k in _bundled_keys(plan_images(p, steps), p.gb_key, images) if k not in files]))
    files['fpga_gb'] = files.get(p.gb_key)   # the window's progress step stays 'fpga_gb' for either core
    files.update(images)
    fpga_steps = [step for step in steps if step.startswith('fpga_')]
    if not programmer and (fpga_steps or p.table):
        programmer = s.programmer = True
        fpga.preflight(log)
    # A multiboot core in slot 0 points the FPGA's configuration engine at slot 1. Once
    # slot 1 is partly erased the engine keeps reading it and blocks further flash access,
    # so slot 1 must only be written while a non-multiboot image is in slot 0 (plan.temporary).
    temporary = p.temporary
    write_gg, write_nes, write_lynx, write_gb = (key in steps for key in ('fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb'))
    s.checkpoint('fpga_planned', core_record=record, write_chromagic=temporary, write_gg=write_gg, write_nes=write_nes,
                 write_lynx=write_lynx, write_gb=write_gb, gb_core=p.gb_key, steps=steps,
                 local_images={step: str(path) for step, path in images.items()})
    emit('plan', steps=steps)

    # 1. MCU application at 0x260000. On the stock layout this region is unused and
    #    the old table still boots the old app, so nothing changes yet.
    if 'mcu' in steps:
        emit('step', key='mcu')
        s.checkpoint('mcu_write_started')
        log(f'Writing the local MCU build {files["mcu"]}.' if 'mcu' in images
            else 'Writing the Project Halcyon MCU application.')
        write_and_verify(port, THREE_SYSTEMS_APP[0], files['mcu'], log, programmer=programmer)
        s.checkpoint('mcu_verified')
    else:
        log('The MCU application on your Chromatic is not ticked. Keeping it.')

    gb_label = 'Game Boy / Game Boy Color' + (' (Halcyon core)' if p.gb_key == 'fpga_gb_next' else '')
    # 2. FPGA: Game Gear, NES and Lynx slots first (never booted at power-on), Game Boy slot 0 last.
    labels = {'fpga_chromagic': (SLOT_GB, 'temporary ChroMagic'), 'fpga_gg': (SLOT_GG, 'Game Gear'),
              'fpga_nes': (SLOT_NES, 'NES'), 'fpga_lynx': (SLOT_LYNX, 'Atari Lynx'), 'fpga_gb': (SLOT_GB, gb_label)}
    writes = [(key, *labels[key]) for key in fpga_steps]
    for key in ('fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb'):
        if key not in steps:
            log(f'The {labels[key][1]} FPGA core on your Chromatic is already this version or not ticked. Skipping it.')
    def written_digest(key):
        # A local core is recorded as itself, so it never reads as the bundled one.
        if key in images:
            return hashlib.sha256(images[key].read_bytes()).hexdigest()
        return digest(p.gb_key if key == 'fpga_gb' else key)
    written = {slot: written_digest(key) for key, slot, _ in writes if key != 'fpga_chromagic'}
    keep = {slot: d for slot, d in record.items() if slot not in written and not (slot == SLOT_GB and temporary)}
    if writes and keep != record:
        # Forget the slots about to be written first, so an interrupted write is never skipped later.
        s.checkpoint('core_record_cleared')
        write_record(port, s.folder, keep, log)
    try:
        for key, offset, label in writes:
            emit('step', key=key)
            s.checkpoint(f'fpga_{key}_started')
            log(f'Writing the {label} FPGA core. This can take several attempts; keep USB and power connected.')
            attempts = fpga.flash(files[key], offset, log, sleep=sleep)
            s.checkpoint(f'fpga_{key}_verified', **{f'{key}_attempts': attempts})
    except Exception as exc:
        s.checkpoint('partial_install_fpga_failed')
        raise ValueError('The FPGA write did not finish. The device can still be reached over USB: run the installer again. ' + str(exc)) from exc

    if writes:
        port = reconnect_after_fpga(log, sleep)
        port = write_record(port, s.folder, {**keep, **written}, log)
        s.checkpoint('core_record_written')
    # 3. Partition table last: this switches the MCU to the new application.
    if p.table:
        emit('step', key='table')
        s.checkpoint('table_write_started')
        log('Switching the MCU to the new partition layout.')
        write_and_verify(port, TABLE_OFFSET, files['table_three_systems'], log)
    s.checkpoint('all_images_verified')
    log('All images verified. Restarting and checking versions…')
    expected = dict(INSTALLED)
    if 'mcu' not in steps:   # the MCU keeps the version it had
        for key in ('mcu', 'chromatic'):
            if running is not None:
                expected[key] = running[key]
            else:
                del expected[key]
    elif 'mcu' in images:   # a local build reports its own version; its 'chromatic' value isn't known here
        expected['mcu'] = 'v' + app_info(images['mcu'].read_bytes(), 0)[1]
        del expected['chromatic']
    try:
        confirm(expected, log, sleep, programmer=programmer)
    except NoVersionAnswer:
        # No answer is not a failed install: everything is written and verified. The finish
        # screen asks for a power cycle and CHECK AGAIN. Other versions answering still stop.
        s.checkpoint('complete_unconfirmed', expected=expected)
        log('Update written and verified, but the Chromatic didn\'t answer after restarting. Turn it off and on, '
            'wait for its menu, then press CHECK AGAIN (or check Status). Backup: ' + str(s.folder))
        return
    s.checkpoint('complete')
    if 'mcu' in images and 'mcu' in steps:
        log('MCU ' + expected['mcu'] + ' is installed. Turn the Chromatic off and on once. Backup: ' + str(s.folder))
    elif 'mcu' in steps:
        log('Project Halcyon ' + RELEASE.removeprefix('halcyon-') + ' is installed. Turn the Chromatic off and on once. '
            'Backup: ' + str(s.folder))
    else:
        log('Update written and verified. Turn the Chromatic off and on once. Backup: ' + str(s.folder))


def install(port, backup_dir, log, sleep=time.sleep, gb_next=None):
    """Install or upgrade Project Halcyon: everything that differs, and the MCU app always.
    gb_next: None (the default) keeps the Game Boy core the Chromatic has (Standard when it can't be told),
    True writes the Experimental core to slot 0 (bundled builds only), False the Standard one."""
    if gb_next:
        gb_core_key(True)   # refuses an unbundled next core before the device is touched
    gb = None if gb_next is None else ('experimental' if gb_next else 'standard')
    run(port, backup_dir, log, plan.Choice(gb=gb), sleep, _install=True)


@exclusive
def backup_only(port, backup_dir, log, sleep=time.sleep, programmer=None):
    """A full, verified MCU backup into backup_dir, and nothing written. Returns the backup file.
    programmer=False (the default when no FPGA programmer is bundled): if the Chromatic doesn't come back
    during the read, the backup fails with NOT_BACK instead of restarting the FPGA."""
    if programmer is None:
        programmer = fpga.tool().is_file()
    emit('step', key='check')
    if device_ports() != [port]:
        raise ValueError('Connect exactly one Chromatic and select its USB port. Nothing was written.')
    check_port_access(port)
    emit('plan', steps=['check', 'backup'])
    s = Session(port, backup_dir, log, 'backup', sleep, programmer=programmer)
    s.backup()
    s.checkpoint('complete')
    path = s.folder / 'mcu-backup.bin'
    log('Backup complete: ' + str(path))
    return path


@exclusive
def uninstall(port, backup_dir, log, sleep=time.sleep):
    """Restore the ChroMagic 1.0.1 FPGA and the application kept at 0x10000."""
    files, running = preconditions(port, log, ['fpga_chromagic', 'table_stock'])
    s = Session(port, backup_dir, log, 'uninstall', sleep)
    data, layout, _ = s.backup()
    port = s.port   # can change if the backup had to restart the FPGA
    if layout != 'three-systems':
        s.checkpoint('nothing_to_uninstall')
        raise ValueError('Project Halcyon is not installed (standard layout found). Nothing was written.')
    previous = app_info(data, STOCK_APP[0])
    if not known_app(previous) or previous[1].startswith(('three-systems', '1.0.0', 'halcyon-')):
        s.checkpoint('no_previous_app')
        raise ValueError('No earlier application was found at 0x10000 to restore. Nothing was written. '
                         'Open a GitHub issue with installation.json.')
    emit('plan', steps=['check', 'backup', 'fpga_chromagic', 'table', 'confirm'])
    emit('step', key='fpga_chromagic')
    s.checkpoint('fpga_started', restoring_app=previous[1])
    log('Writing the ChroMagic 1.0.1 FPGA to slot 0. This can take several attempts.')
    try:
        attempts = fpga.flash(files['fpga_chromagic'], SLOT_GB, log, sleep=sleep)
    except Exception as exc:
        s.checkpoint('partial_uninstall_fpga_failed')
        raise ValueError('The FPGA write did not finish. Run the uninstaller again. ' + str(exc)) from exc
    s.checkpoint('fpga_verified', fpga_attempts=attempts)
    port = reconnect_after_fpga(log, sleep)
    emit('step', key='table')
    log('Restoring the standard partition layout (application ' + previous[1] + ').')
    write_and_verify(port, TABLE_OFFSET, files['table_stock'], log)
    s.checkpoint('table_restored')
    try:
        expected = {'fpga': '18.38', 'mcu': 'v' + previous[1]}
        confirm(expected, log, sleep)
    except ValueError:
        # Everything was written and verified; only the read-back failed (seen on Windows while it
        # set up drivers for the stock firmware's USB layout). Not a reason to alarm the user.
        s.checkpoint('complete_unconfirmed', expected=expected)
        log('Uninstall written and verified. The running version could not be read back. Turn the Chromatic '
            'off and on and check that it starts. To return fully to stock, now use ModRetro\'s official updater.')
        return
    s.checkpoint('complete')
    log('Uninstall complete: ChroMagic FPGA 18.38 with MCU ' + previous[1] + '. '
        'To return fully to stock, now use ModRetro\'s official updater.')


CLOUD_FOLDERS = {'onedrive': 'OneDrive', 'dropbox': 'Dropbox', 'icloud': 'iCloud Drive',
                 'mobile documents': 'iCloud Drive', 'google drive': 'Google Drive', 'googledrive': 'Google Drive',
                 'cloudstorage': 'a cloud service', 'box sync': 'Box', 'pcloud': 'pCloud', 'mega': 'MEGA'}


def cloud_service(path):
    """Name of the cloud service a folder probably syncs to, or None."""
    for part in Path(path).expanduser().parts:
        name = part.lower()
        for key, service in CLOUD_FOLDERS.items():
            if name == key or name.startswith(key + ' ') or name.startswith(key + '-') or (key in ('onedrive', 'dropbox', 'icloud', 'cloudstorage', 'mobile documents') and key in name):
                return service
    return None


def restore_risk(device, error=None):
    """What to say, and have confirmed, before Restore on this unit: '' if it runs firmware this installer knows.
    device: the plan.Device just read, or None; error: why there is none (UnknownFirmware or another). Restore is the
    way back for a unit that doesn't start or has no serial port, so this never refuses."""
    if device is not None and device.running is not None and known_running(device.running):
        return ''
    if isinstance(error, UnknownFirmware):
        why = f'{UNKNOWN_TITLE}: {error.what}. {MAYBE_BETA}'
    else:
        why = ("The installer can't tell what this Chromatic runs. That is normal if it doesn't start, but it could be "
               "ModRetro's beta.")
    return why + (" Restore overwrites the MCU flash from 0x8000 to the end and FPGA slot 0. If ModRetro's beta is on "
                  'the Chromatic, its save states can be lost, and they are not in the backup.')


def connected_restore_risk(root):
    """restore_risk for the connected Chromatic, read now (the command line; the window has read it already). A
    failed read, or no serial port, is an answer here, never an error."""
    import contextlib
    ports, device, error = device_ports(), None, None
    if len(ports) == 1:
        print('Reading what this Chromatic runs. This can take a minute.', file=sys.stderr)
        try:
            with contextlib.redirect_stdout(sys.stderr):
                device = inspect(ports[0], Path(root) / 'Halcyon-restore', log=lambda *_: None)
        except (Exception, SystemExit) as exc:
            error = exc
    return restore_risk(device, error)


def check_restore_backup(path):
    """Validate a backup chosen for Restore. Only a standard-layout backup (the one made before
    Magic Trick 1.0 was first installed) can be restored. Returns (data, app version)."""
    path = Path(path)
    data = path.read_bytes()
    layout, app = validate_backup(data)
    if layout != 'stock':
        raise ValueError('This backup was made while Project Halcyon or Magic Trick was installed. Choose the mcu-backup.bin '
                         'from your first install (its backup.json says "layout": "stock"). Nothing was written.')
    meta = path.with_name('backup.json')
    if meta.is_file():
        try:
            expected = json.loads(meta.read_text()).get('sha256')
        except ValueError:
            expected = None
        if expected and expected != hashlib.sha256(data).hexdigest():
            raise ValueError('mcu-backup.bin does not match its backup.json; the file was changed or damaged. '
                             'Nothing was written.')
    return data, app



@exclusive
def restore(backup_file, backup_dir, log, sleep=time.sleep):
    """Return a device to the state saved before Magic Trick 1.0 was installed, whatever state it
    is in now: ChroMagic 1.0.1 FPGA in slot 0, then the saved MCU flash from 0x8000 on.

    Unlike install and uninstall this does not require the device's current flash to be valid,
    so it also recovers an interrupted partition-table write. The USB serial port comes from the
    FPGA, so the FPGA is written first (over JTAG, which works whatever the FPGA flash holds)."""
    emit('step', key='check')
    data, app = check_restore_backup(backup_file)
    files = check_images(['fpga_chromagic'])
    fpga.preflight(log)
    folder = Path(backup_dir)
    folder.mkdir(parents=True, exist_ok=False)
    state = {'operation': 'restore', 'release': RELEASE, 'installer': INSTALLER_VERSION, 'backup_file': str(backup_file), 'restoring_app': app}

    def checkpoint(stage, **extra):
        state.update(stage=stage, **extra)
        (folder / 'installation.json').write_text(json.dumps(state, indent=2))

    checkpoint('starting')
    ports = device_ports()
    if len(ports) > 1:
        raise ValueError('Connect exactly one Chromatic. Nothing was written.')
    emit('plan', steps=['check'] + (['precopy'] if ports else []) + ['fpga_chromagic', 'mcu_restore', 'confirm'])
    if ports:
        emit('step', key='precopy')
        # Keep a raw copy of the flash as it is now, valid or not, before overwriting it.
        log('Saving the current 4 MiB MCU flash (it may be damaged; it is kept only as a precaution).')
        try:
            read_flash(ports[0], 0, 0x400000, folder / 'pre-restore-flash.bin', log)
            checkpoint('pre_restore_saved')
        except (Exception, SystemExit) as exc:
            checkpoint('pre_restore_unreadable', error=str(exc))
            log('The current flash could not be read; continuing with the restore.')
    else:
        # No serial port means the FPGA isn't running a working core; JTAG still works.
        checkpoint('no_serial_port')
        log('No USB serial port yet (the FPGA is not running). Repairing the FPGA first.')

    emit('step', key='fpga_chromagic')
    checkpoint('fpga_started')
    log('Writing the ChroMagic 1.0.1 FPGA to slot 0. This can take several attempts.')
    try:
        attempts = fpga.flash(files['fpga_chromagic'], SLOT_GB, log, sleep=sleep)
    except Exception as exc:
        checkpoint('fpga_failed')
        raise ValueError('The FPGA write did not finish. Run Restore again. ' + str(exc)) from exc
    checkpoint('fpga_verified', fpga_attempts=attempts)
    port = reconnect_after_fpga(log, sleep)

    # The bootloader (below 0x8000) is never changed by this installer, so leave it alone.
    image_path = folder / 'restore-0x8000.bin'
    image_path.write_bytes(data[TABLE_OFFSET:])
    emit('step', key='mcu_restore')
    checkpoint('mcu_write_started')
    log('Writing the saved MCU flash (partition table, settings and application ' + app + '). '
        'This takes a few minutes; keep USB and power connected.')
    write_and_verify(port, TABLE_OFFSET, image_path, log)
    image_path.unlink()
    checkpoint('mcu_verified')
    try:
        expected = {'fpga': '18.38', 'mcu': 'v' + app}
        confirm(expected, log, sleep)
    except ValueError:
        # Some stock firmware has no version command, so a missing answer is not a failure here.
        checkpoint('complete_unconfirmed', expected=expected)
        log('Restore written and verified. The running version could not be read back (older stock firmware '
            'does not report it). Turn the Chromatic off and on and check that it starts.')
        return
    checkpoint('complete')
    log('Restore complete: ChroMagic FPGA 18.38 with MCU ' + app + '. '
        'To return fully to stock, now use ModRetro\'s official updater.')
