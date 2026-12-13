"""Cheat packs for the games on an SD card, made on this computer from the libretro cheat database.

The CHEATS screen on the Chromatic reads one pack per game, mirroring the game's path:
    CHROMAGIC/BACKUPS/GB/S-Z/Tetris (World).gb  ->  CHROMAGIC/CHEATS/GB/S-Z/Tetris (World).gb.cmc

A pack is bound to the exact ROM (size and CRC32) and holds only descriptions and sparse patches, so it
has to be made from the user's own ROM: that's mcu/tools/prepare_cheats.py, the same converter as the
manual route in docs/cheats.md. The installer ships only the list of cheat file names at a pinned
database revision (assets/cheat_files.json, `python cheat_packs.py --make-index` rebuilds it), matches
games to it by exact title, region and revision, and downloads just the cht files it needs from GitHub.
Nothing is hosted by us.
"""
import json, os, sys, urllib.error, urllib.parse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import library

try:
    import prepare_cheats
except ImportError:   # running from the repository: the converter lives with the firmware tools
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'mcu' / 'tools'))
    import prepare_cheats

REPO = 'libretro/libretro-database'
REVISION = '6099988fec4c52a4a7294a619795f4b983cf6bb1'   # docs/cheats.md "Database source"
RAW = 'https://raw.githubusercontent.com/%s/%s/' % (REPO, REVISION)
CHEATS = 'CHROMAGIC/CHEATS'
SYSTEMS = tuple(prepare_cheats.DIRECTORIES)   # GB, GBC, GG, NES
CREDIT = 'Cheats: libretro-database (CC BY-SA 4.0), made into packs for your own ROMs.'


def assets():
    base = Path(getattr(sys, '_MEIPASS', Path(__file__).resolve().parent))
    return base / 'assets'


def load_index(path=None):
    """The bundled list of cheat files: a Matcher whose refs are database paths like 'cht/<dir>/<name>'."""
    data = json.loads(Path(path or assets() / 'cheat_files.json').read_text(encoding='utf-8'))
    if data.get('revision') != REVISION:
        raise ValueError('The cheat list is for another database revision.')
    return prepare_cheats.Matcher(
        (system, name, 'cht/%s/%s' % (prepare_cheats.DIRECTORIES[system], name))
        for system, names in data['files'].items() for name in names)


def url(ref):
    return RAW + urllib.parse.quote(ref)


def pack_path(game_path):
    return library.mirror(game_path, CHEATS, '.cmc')


def cheat_system(game_path, system):
    """The cheat database a game uses, or None (Master System and Lynx games have no cheat engine)."""
    ext = os.path.splitext(game_path)[1].lower()
    return system if system in SYSTEMS and prepare_cheats.ROM_EXTENSIONS[system] == ext else None


class Packer:
    """Downloads cht files once each and turns (game path, system, ROM) into pack bytes."""

    def __init__(self, matcher=None, download=None, log=print):
        self.matcher = matcher or load_index()
        self.download = download or library.fetch
        self.log = log
        self.texts = {}

    def sources(self, game_path, system):
        system = cheat_system(game_path, system)
        if not system:
            return []
        return self.matcher.sources(system, os.path.splitext(game_path.rsplit('/', 1)[-1])[0])

    def prefetch(self, refs):
        refs = sorted(set(refs) - set(self.texts))
        with ThreadPoolExecutor(6) as pool:
            for ref, text in zip(refs, pool.map(self._get, refs)):
                self.texts[ref] = text

    def _get(self, ref):
        try:
            return self.download(url(ref)).decode('utf-8-sig', errors='replace')
        except (OSError, urllib.error.URLError) as exc:
            self.log('Couldn\'t download %s: %s' % (ref.rsplit('/', 1)[-1], exc))
            return None

    def pack(self, game_path, system, rom):
        """(pack bytes or None, cheat count, why there's none)"""
        refs = self.sources(game_path, system)
        self.prefetch(refs)
        texts = [self.texts[r] for r in refs]
        if not refs:
            return None, 0, 'no cheats listed'
        if any(t is None for t in texts):
            return None, 0, 'download failed'
        try:
            data, count, _ = prepare_cheats.build_pack(cheat_system(game_path, system), rom, texts)
        except ValueError as exc:
            return None, 0, str(exc)
        return data, count, None if data else 'no usable codes for this version'


def write_credits(target, download):
    """The database license and attribution go with the packs (CC BY-SA)."""
    have = {p.lower() for p, _ in target.walk(CHEATS)}
    if (CHEATS + '/ATTRIBUTION.txt').lower() not in have:
        target.write(CHEATS + '/ATTRIBUTION.txt', prepare_cheats.ATTRIBUTION.encode())
    if (CHEATS + '/LICENSE.txt').lower() not in have:
        target.write(CHEATS + '/LICENSE.txt', download(url('LICENSE')))


def get_cheats(target, replace=False, log=print, packer=None):
    """Make a cheat pack for every Game Boy, Game Boy Color, Game Gear and NES game on the card that has
    cheats in the database and no pack yet. Only matched games are read from the card."""
    library.emit('step', key='lib_scan')
    games = [(p, s, sys_) for p, s, sys_ in library.card_games(target) if cheat_system(p, sys_)]
    if not games:
        raise ValueError('There are no Game Boy, Game Boy Color, Game Gear or NES games on this card yet. '
                         'Add some games first.')
    have = library.existing(target, CHEATS)
    replace = replace and target.can_replace
    packer = packer or Packer(log=log)
    todo, unlisted, kept = [], 0, 0
    for path, size, system in games:
        if not packer.sources(path, system):
            unlisted += 1
        elif not replace and pack_path(path).lower() in have:
            kept += 1
        else:
            todo.append((path, size, system))
    log('%d games on the card can use cheats; %d have cheats in the database, %d of them already have a pack.'
        % (len(games), len(todo) + kept, kept))
    if not todo:
        if kept:
            return 'Every game with cheats already has them. Nothing to add.'
        return 'None of the games on this card have cheats in the database.'

    library.emit('step', key='cheat_fetch')
    log('Downloading the cheat lists for %s…' % library.plural(len(todo), 'game'))
    packer.prefetch(r for path, _, system in todo for r in packer.sources(path, system))
    reading = sum(size for _, size, _ in todo)
    if target.speed:
        log('Each pack is made from the game itself, so %s are read from the card: %.1f MB, about %d min over %s.'
            % (library.plural(len(todo), 'game'), reading / 1e6, library.minutes(reading, target.speed), target.name))

    library.emit('step', key='cheat_write')
    written, empty, failed, total = 0, [], [], 0
    write_credits(target, packer.download)
    for i, (path, size, system) in enumerate(todo):
        try:
            data, count, why = packer.pack(path, system, target.read(path))
            if data:
                target.write(pack_path(path), data, replace)
                written += 1; total += count
                log('Cheats for %s: %d' % (path[len(library.GAMES) + 1:], count))
            elif why == 'download failed':
                failed.append(path)
            else:
                empty.append(path); log('No cheats for %s: %s' % (path[len(library.GAMES) + 1:], why))
        except FileExistsError:
            pass
        except (OSError, ValueError, TimeoutError, urllib.error.URLError) as exc:
            failed.append(path); log('Couldn\'t add cheats for %s: %s' % (path, exc))
        library.progress(i + 1, len(todo), 'games')
    if written:
        summary = 'Added cheats for %s (%s in all). On the Chromatic, press Select on a game to pick them.' % (
            library.plural(written, 'game'), library.plural(total, 'cheat'))
    else:
        summary = 'No cheats were added.'
    if empty:
        summary += (' 1 game has cheats listed, but none work with your version of it.' if len(empty) == 1 else
                    ' %d games have cheats listed, but none work with your versions of them.' % len(empty))
    if failed:
        summary += ' %s couldn\'t be done; try again.' % library.plural(len(failed), 'game')
    return summary


def cheats_for_added(target, added, log=print, packer=None):
    """After ADD GAMES: packs for the new games, from the bytes just copied (nothing is read back).
    added: [(card path, system, ROM bytes)]. Never stops the copy: problems are only logged."""
    try:
        packer = packer or Packer(log=log)
        todo = [(p, s, d) for p, s, d in added if packer.sources(p, s)]
        if not todo:
            return 0
        library.emit('step', key='cheat_write')
        packer.prefetch(r for p, s, _ in todo for r in packer.sources(p, s))
        have = library.existing(target, CHEATS)
        written = 0
        for path, system, data in todo:
            if pack_path(path).lower() in have:
                continue
            pack, count, why = packer.pack(path, system, data)
            if pack:
                if not written:
                    write_credits(target, packer.download)
                target.write(pack_path(path), pack)
                written += 1
                log('Cheats for %s: %d' % (path[len(library.GAMES) + 1:], count))
        return written
    except Exception as exc:   # cheats are a bonus; the games are already on the card
        log('Couldn\'t add cheats: %s' % exc)
        return 0


def make_index(out=None):
    """Rebuild assets/cheat_files.json from GitHub (maintainers, when REVISION changes)."""
    api = 'https://api.github.com/repos/%s/git/' % REPO

    def get(route):
        return json.loads(library.fetch(api + route))
    tree = get('commits/' + REVISION)['tree']['sha']
    cht = next(t['sha'] for t in get('trees/' + tree)['tree'] if t['path'] == 'cht')
    folders = {t['path']: t['sha'] for t in get('trees/' + cht)['tree']}
    files = {}
    for system, directory in prepare_cheats.DIRECTORIES.items():
        listing = get('trees/' + folders[directory])
        if listing.get('truncated'):
            raise ValueError('GitHub truncated the listing of ' + directory)
        files[system] = sorted(t['path'] for t in listing['tree']
                               if t['type'] == 'blob' and prepare_cheats.usable_file(system, t['path']))
    path = Path(out or Path(__file__).resolve().parent / 'assets' / 'cheat_files.json')
    path.write_text(json.dumps({'repository': REPO, 'revision': REVISION, 'files': files},
                               indent=0, ensure_ascii=False) + '\n', encoding='utf-8')
    return {s: len(n) for s, n in files.items()}


if __name__ == '__main__':
    if sys.argv[1:] == ['--make-index']:
        print(make_index())
    else:
        print(__doc__)
