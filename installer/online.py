"""Newer firmware from GitHub, without a new installer download.

Each release carries firmware.json (make_firmware_manifest.py) and its images. check() reads the latest
release's manifest; download() fetches the images that differ from this installer's bundled ones into
~/.halcyon-installer-firmware/<release>/, checking each one's size and SHA-256 and writing the manifest
last; use() hands the set to core.use_firmware. A release that needs a newer installer (min_installer) is
never used: the caller says to download the new installer instead. No network, a bad answer or a bad file:
the newest complete cached set, or the bundled firmware, exactly as before. Hashes come from the same
release, so they catch corruption, not a changed release.
"""
import dataclasses, hashlib, json, os, re, tempfile, urllib.error, urllib.request
from pathlib import Path

import core

REPO = 'callmemitch27/Project-Halcyon'
MANIFEST_URL = 'https://github.com/%s/releases/latest/download/firmware.json' % REPO
ASSET_URL = 'https://github.com/%s/releases/download/%s/%s'
RELEASES_URL = 'https://github.com/%s/releases/latest' % REPO
FORMAT = 1
TIMEOUT = 10
MAX_MANIFEST = 256 * 1024
MAX_IMAGE = 32 * 1024 * 1024
SAFE_NAME = re.compile(r'[A-Za-z0-9][A-Za-z0-9._-]{0,99}')
RELEASE_NAME = re.compile(r'halcyon-\d+\.\d+\.\d+(?:-[0-9a-z]+(?:\.[0-9a-z]+)*)?')   # no trailing dot (Windows drops it)
TAG = re.compile(r'v?\d+\.\d+\.\d+(?:-[0-9a-z.]+)?')
HEX64 = re.compile(r'[0-9a-f]{64}')
RESERVED = re.compile(r'(?i)(con|prn|aux|nul|com\d|lpt\d)(\..*)?')   # names Windows can't create
# Images a release may not change without a new installer: the partition tables (written with this
# installer's offsets) and the ChroMagic core that Uninstall and Restore write. Only the MCU app and the
# four Halcyon cores come from GitHub.
FIXED = ('table_three_systems', 'table_stock', 'fpga_chromagic')
MAX_SIZE = {'mcu': core.THREE_SYSTEMS_APP[1]}   # FPGA cores: one slot each (core.check_core_image)


@dataclasses.dataclass(frozen=True)
class Manifest:
    release: str
    tag: str
    min_installer: str
    images: dict           # key -> (name, sha256, size)
    optional: dict         # key -> (name, sha256, size), or (None, None, None) when the release has none
    past_gb_cores: dict    # sha256 -> 'stock' or 'opt-in'

    @property
    def label(self):
        return 'Halcyon ' + self.release.removeprefix('halcyon-')


@dataclasses.dataclass(frozen=True)
class Check:
    status: str            # 'current', 'ready', 'needs_installer' or 'offline'
    manifest: Manifest | None = None
    error: str = ''


def version(text):
    """'halcyon-1.4.0', 'v1.4.0' or '1.4.0' as a sortable tuple; a suffix (-test.1) sorts before the plain
    one, and suffixes compare part by part (test.2 before test.10)."""
    m = re.fullmatch(r'(?:halcyon-|v)?(\d+)\.(\d+)\.(\d+)(?:-([0-9a-z.]+))?', str(text).strip())
    if not m:
        raise ValueError('Not a version: %r' % (text,))
    suffix = tuple((0, int(x), '') if x.isdigit() else (1, 0, x) for x in m[4].split('.')) if m[4] else ()
    return int(m[1]), int(m[2]), int(m[3]), 0 if m[4] else 1, suffix


def _entry(key, value, optional=False):
    if value is None and optional:
        return None, None, None
    if not isinstance(value, dict):
        raise ValueError('firmware.json: %s is not an object' % key)
    name, sha, size = value.get('name'), value.get('sha256'), value.get('size')
    if (not isinstance(name, str) or not SAFE_NAME.fullmatch(name) or '..' in name or RESERVED.fullmatch(name)
            or name.lower() == 'firmware.json'):
        raise ValueError('firmware.json: %s has an unsafe file name' % key)
    if not isinstance(sha, str) or not HEX64.fullmatch(sha):
        raise ValueError('firmware.json: %s has no SHA-256' % key)
    if not isinstance(size, int) or isinstance(size, bool) or not 0 < size <= MAX_IMAGE:
        raise ValueError('firmware.json: %s has a bad size' % key)
    return name, sha, size


def parse(data):
    """A Manifest from firmware.json bytes, or ValueError. Image keys are checked by compatible(), not here."""
    try:
        doc = json.loads(data.decode('utf-8'))
    except (UnicodeDecodeError, ValueError) as exc:
        raise ValueError('firmware.json is not JSON: %s' % exc)
    if not isinstance(doc, dict) or doc.get('format') != FORMAT:
        raise ValueError('firmware.json has another format')
    release, tag, min_installer = doc.get('release'), doc.get('tag'), doc.get('min_installer')
    if not isinstance(release, str) or not RELEASE_NAME.fullmatch(release):
        raise ValueError('firmware.json has no release')
    if not isinstance(tag, str) or not TAG.fullmatch(tag):
        raise ValueError('firmware.json has no tag')
    version(min_installer)
    images, optional, past = doc.get('images'), doc.get('optional', {}), doc.get('past_gb_cores', {})
    if not isinstance(images, dict) or not isinstance(optional, dict) or not isinstance(past, dict):
        raise ValueError('firmware.json lists no images')
    if any(not HEX64.fullmatch(str(k)) or v not in ('stock', 'opt-in') for k, v in past.items()):
        raise ValueError('firmware.json has a bad past core')
    m = Manifest(release, tag, min_installer, {k: _entry(k, v) for k, v in images.items()},
                 {k: _entry(k, v, optional=True) for k, v in optional.items()}, dict(past))
    names = {}
    for name, sha, _size in [*m.images.values(), *m.optional.values()]:
        if name is not None and names.setdefault(name.lower(), sha) != sha:
            raise ValueError('firmware.json names two different images %s' % name)
    return m


def compatible(m):
    """True if this installer can write the release: same image keys, the tables and ChroMagic unchanged,
    a release name the Chromatic can show, and min_installer not newer than us."""
    if set(m.images) != set(core._BUNDLED['IMAGES']) or set(m.optional) != set(core._BUNDLED['OPTIONAL_IMAGES']):
        return False
    if any(m.images[k][1] != core._BUNDLED['IMAGES'][k][1] for k in FIXED):
        return False
    try:
        core._targets(m.release)
    except ValueError:
        return False
    return version(m.min_installer) <= version(core.INSTALLER_VERSION)


def newer(m):
    return version(m.release) > version(core.bundled_release())


def _bundled_digest(key):
    table = core._BUNDLED['IMAGES'] if key in core._BUNDLED['IMAGES'] else core._BUNDLED['OPTIONAL_IMAGES']
    return table[key][1]


def to_download(m):
    """{key: (name, sha256, size)}: the images this installer doesn't already bundle."""
    every = dict(m.images)
    every.update({k: v for k, v in m.optional.items() if v[0] is not None})
    return {k: v for k, v in every.items() if v[1] != _bundled_digest(k)}


def cache_root():
    return Path.home() / '.halcyon-installer-firmware'


def fetch(url, limit):
    """The body of url, at most limit bytes (more is an error)."""
    import library   # certifi's certificates in the packaged app
    req = urllib.request.Request(url, headers={'User-Agent': 'ProjectHalcyonInstaller'})
    with urllib.request.urlopen(req, timeout=TIMEOUT, context=library._ssl_context()) as r:
        data = r.read(limit + 1)
    if len(data) > limit:
        raise ValueError('%s is larger than expected' % url.rsplit('/', 1)[-1])
    return data


def check(get=None):
    """What the latest release offers. Never raises: a failure is status 'offline' with the reason."""
    get = get or fetch
    try:
        m = parse(get(MANIFEST_URL, MAX_MANIFEST))
    except urllib.error.HTTPError as exc:
        return Check('offline', error='no firmware.json in the latest release' if exc.code == 404 else str(exc))
    except Exception as exc:
        return Check('offline', error=str(exc) or exc.__class__.__name__)
    if not newer(m):
        return Check('current', m)
    if not compatible(m):
        return Check('needs_installer', m)
    return Check('ready', m)


def _write(path, data):
    fd, tmp = tempfile.mkstemp(prefix='.part-', dir=str(path.parent))
    try:
        with os.fdopen(fd, 'wb') as f:
            f.write(data)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def _verified(path, sha, size):
    try:
        data = path.read_bytes()
    except OSError:
        return False
    return len(data) == size and hashlib.sha256(data).hexdigest() == sha


def check_image(m, key, path):
    """More than the checksum: the MCU app must report this release and fit its slot, a core must fit a slot."""
    if key == 'mcu':
        info = core.check_mcu_image(path)
        if info[1] != m.release:
            raise ValueError('%s reports %s, not %s. Nothing was written.' % (path.name, info[1], m.release))
    elif key.startswith('fpga_'):
        core.check_core_image(path)


def manifest_json(m):
    entry = lambda v: None if v[0] is None else {'name': v[0], 'sha256': v[1], 'size': v[2]}
    return json.dumps({'format': FORMAT, 'release': m.release, 'tag': m.tag, 'min_installer': m.min_installer,
                       'images': {k: entry(v) for k, v in m.images.items()},
                       'optional': {k: entry(v) for k, v in m.optional.items()},
                       'past_gb_cores': m.past_gb_cores}, indent=2).encode('utf-8')


def download(m, get=None, root=None, log=lambda line: None):
    """Fetch the images m needs into root/<release>/ and check each; the manifest is written last.
    Returns the folder. A file that fails its check is deleted, and ValueError says which."""
    get = get or fetch
    folder = (root or cache_root()) / m.release
    folder.mkdir(parents=True, exist_ok=True)
    for key, (name, sha, size) in sorted(to_download(m).items()):
        path = folder / name
        if size > MAX_SIZE.get(key, MAX_IMAGE):   # a core's slot is checked on its bitstream (check_image)
            raise ValueError('%s is too large for its slot. Nothing was written.' % name)
        if _verified(path, sha, size):
            check_image(m, key, path)
            continue
        log('Downloading %s' % name)
        data = get(ASSET_URL % (REPO, m.tag, name), size)
        if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
            try:
                path.unlink()
            except OSError:
                pass
            raise ValueError('%s from GitHub did not match its checksum. Nothing was written.' % name)
        _write(path, data)
        try:
            check_image(m, key, path)
        except ValueError:
            path.unlink()
            raise
    _write(folder / 'firmware.json', manifest_json(m))
    return folder


def cached(root=None):
    """The newest complete, compatible set in the cache that is newer than the bundled firmware, with every
    file checked again: (Manifest, folder), or None."""
    root = root or cache_root()
    found = []
    try:
        folders = [p for p in root.iterdir() if p.is_dir()]
    except OSError:
        return None
    for folder in folders:
        try:
            m = parse((folder / 'firmware.json').read_bytes())
            if m.release == folder.name and newer(m) and compatible(m):
                found.append((version(m.release), m, folder))
        except (OSError, ValueError):
            continue
    for _, m, folder in sorted(found, key=lambda f: f[0], reverse=True):
        try:
            for key, (name, sha, size) in to_download(m).items():
                if not _verified(folder / name, sha, size):
                    raise ValueError(name)
                check_image(m, key, folder / name)
        except (OSError, ValueError):
            continue
        return m, folder
    return None


def use(m, folder):
    """Make core write this set: downloaded files from folder, the rest from the bundle (by its own names)."""
    fresh = to_download(m)
    bundled = {**core._BUNDLED['IMAGES'], **core._BUNDLED['OPTIONAL_IMAGES']}

    def table(entries):
        out = {}
        for k, (name, sha, _size) in entries.items():
            out[k] = (name, sha) if k in fresh else (bundled[k][0], bundled[k][1] if sha is not None else None)
        return out
    core.use_firmware(m.release, table(m.images), table(m.optional),
                      {k: folder / v[0] for k, v in fresh.items()}, m.past_gb_cores)


def prune(keep, root=None):
    """Delete cached sets other than keep (a release name, or None for all), quietly. Callers hold
    core.PROCESS_LOCK, so no other installer is writing from the cache."""
    import shutil
    try:
        for folder in (root or cache_root()).iterdir():
            if folder.is_dir() and folder.name != keep:
                shutil.rmtree(folder, ignore_errors=True)
    except OSError:
        pass


def prepare(online=True, get=None, root=None, log=lambda line: None):
    """Pick the firmware to use (the CLI's and the window's startup path) and switch core to it.
    online=False: the bundled firmware only. Returns the Check (status 'needs_installer' means a release
    exists that this installer can't write; the best set it can write is still in use)."""
    core.use_bundled()
    if not online:
        return Check('offline', error='offline')
    result = check(get)
    if result.status == 'current':
        prune(None, root)   # the latest release is the bundled one (or a newer one was pulled): never use the cache
        return result
    if result.status == 'ready':
        try:
            use(result.manifest, download(result.manifest, get, root, log))
            prune(result.manifest.release, root)
            return result
        except Exception as exc:
            core.use_bundled()
            result = Check('offline', result.manifest, str(exc) or exc.__class__.__name__)
    use_cached(root)
    return result


def use_cached(root=None):
    """Switch to the newest usable cached set, if any. Never raises: a set core refuses is skipped."""
    found = cached(root)
    if found:
        try:
            use(*found)
            return found
        except Exception:
            core.use_bundled()
    return None
