"""What the installer remembers between runs: the risk-notice consent, where backups are kept and whether to check GitHub for firmware."""
import json, os, sys, tempfile
from pathlib import Path


def documents_folder():
    """The Documents folder the file manager shows (on Windows it may be moved, e.g. into OneDrive)."""
    if sys.platform == 'win32':
        try:
            import ctypes
            from ctypes import wintypes

            class GUID(ctypes.Structure):
                _fields_ = [('Data1', wintypes.DWORD), ('Data2', wintypes.WORD), ('Data3', wintypes.WORD),
                            ('Data4', ctypes.c_ubyte * 8)]
            # FOLDERID_Documents {FDD39AD0-238F-46AF-ADB4-6C85480369C7}
            folder = GUID(0xFDD39AD0, 0x238F, 0x46AF, (ctypes.c_ubyte * 8)(0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7))
            path = ctypes.c_wchar_p()
            if ctypes.windll.shell32.SHGetKnownFolderPath(ctypes.byref(folder), 0, None, ctypes.byref(path)) == 0:
                try:
                    return Path(path.value)
                finally:
                    ctypes.windll.ole32.CoTaskMemFree(path)
        except Exception:
            pass
    return Path.home() / 'Documents'


def _path():
    return Path.home() / '.halcyon-installer.json'


def load():
    """The stored settings; {} when the file is missing, unreadable or not a JSON object."""
    try:
        data = json.loads(_path().read_text(encoding='utf-8'))
    except Exception:
        return {}
    return data if isinstance(data, dict) else {}


def save(data):
    """Write atomically: a temp file next to the settings file, then replace."""
    path = _path()
    fd, tmp = tempfile.mkstemp(prefix='.halcyon-installer-', suffix='.tmp', dir=str(path.parent))
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            json.dump(data, f, indent=2)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def _major(version):
    try:
        return int(str(version).strip().lstrip('v').split('.')[0])
    except ValueError:
        return None


def consented(installer_version):
    """True when the risk notice was accepted on the same major version."""
    stored = _major(load().get('consent_version'))
    return stored is not None and stored == _major(installer_version)


def accept(installer_version):
    data = load()
    data['consent_version'] = str(installer_version)
    save(data)


def default_root():
    return documents_folder() / 'Project Halcyon' / 'backups'


def backups_root():
    """The chosen backups folder, or the default; created on demand."""
    chosen = load().get('backups_root')
    root = Path(chosen) if isinstance(chosen, str) and chosen else default_root()
    root.mkdir(parents=True, exist_ok=True)
    return root


def set_backups_root(path):
    path = Path(path)
    data = load()
    known = [k for k in data.get('known_roots', []) if isinstance(k, str)]
    if str(path) not in known:
        known.append(str(path))
    data['backups_root'] = str(path)
    data['known_roots'] = known
    save(data)
    path.mkdir(parents=True, exist_ok=True)


def known_roots():
    """The default root plus every root ever chosen, without duplicates."""
    roots = [default_root()]
    for k in load().get('known_roots', []):
        if isinstance(k, str) and Path(k) not in roots:
            roots.append(Path(k))
    return roots


def check_firmware():
    """Whether to look on GitHub for newer firmware (on unless turned off)."""
    return load().get('check_firmware', True) is not False


def set_check_firmware(on):
    data = load()
    data['check_firmware'] = bool(on)
    save(data)
