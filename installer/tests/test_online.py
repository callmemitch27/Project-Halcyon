"""online.py: the latest release's firmware.json, the download into a cache, and switching core to it."""
import hashlib, json, sys, tempfile, unittest, urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import core, online, plan  # noqa: E402

NEW_MCU = core.image('mcu').read_bytes() + b'\0new'
NEW_GB = core.image('fpga_gb').read_bytes() + b'\nnew'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def release(version='halcyon-1.4.0', tag='v1.4.0', min_installer='1.3.0', mcu=NEW_MCU, gb=NEW_GB, **changes):
    """A fake release: (manifest dict, {asset name: bytes}) with a new MCU build and Game Boy core."""
    files = {}
    images = {}
    for key in core.IMAGES:
        name = core.IMAGES[key][0]
        data = core.image(key).read_bytes()
        if key == 'mcu':
            name, data = version + '-mcu.bin', mcu
        elif key == 'fpga_gb':
            data = gb
        files[name] = data
        images[key] = {'name': name, 'sha256': sha(data), 'size': len(data)}
    optional = {}
    for key in core.OPTIONAL_IMAGES:
        name = core.OPTIONAL_IMAGES[key][0]
        data = core.image(key).read_bytes()
        files[name] = data
        optional[key] = {'name': name, 'sha256': sha(data), 'size': len(data)}
    doc = {'format': 1, 'release': version, 'tag': tag, 'min_installer': min_installer, 'images': images,
           'optional': optional, 'past_gb_cores': {}}
    doc.update(changes)
    return doc, files


class Server:
    """A fetch() stand-in: serves firmware.json and the assets of one tag, and counts downloads."""

    def __init__(self, doc, files, broken=()):
        self.doc, self.files, self.broken, self.got = doc, files, set(broken), []

    def __call__(self, url, limit):
        if url == online.MANIFEST_URL:
            if self.doc is None:
                raise urllib.error.HTTPError(url, 404, 'Not Found', {}, None)
            return json.dumps(self.doc).encode()
        prefix = online.ASSET_URL % (online.REPO, self.doc['tag'], '')
        name = url[len(prefix):]
        self.got.append(name)
        data = self.files[name]
        return data + b'x' if name in self.broken else data


class OnlineTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(core.use_bundled)

    def test_versions_sort_and_a_suffix_comes_first(self):
        self.assertLess(online.version('halcyon-1.3.0'), online.version('v1.4.0'))
        self.assertLess(online.version('1.4.0-test.1'), online.version('1.4.0'))
        self.assertLess(online.version('1.9.0'), online.version('1.10.0'))
        with self.assertRaises(ValueError):
            online.version('latest')

    def test_newer_compatible_release_is_downloaded_checked_and_used(self):
        doc, files = release()
        server = Server(doc, files)
        result = online.prepare(get=server, root=self.root)
        self.assertEqual(result.status, 'ready')
        self.assertEqual(sorted(server.got), sorted(['halcyon-1.4.0-mcu.bin', core.IMAGES['fpga_gb'][0]]))
        self.assertEqual(core.RELEASE, 'halcyon-1.4.0')
        self.assertEqual(core.FIRMWARE_SOURCE, 'downloaded')
        self.assertEqual(core.TARGET['mcu'], 'vhalcyon-1.4.0')
        self.assertEqual(core.TARGET['chromatic'], 'Halcyon 1.4.0 (ChroMagic)')
        self.assertEqual(core.image('mcu').read_bytes(), NEW_MCU)
        self.assertEqual(core.image('fpga_gb').read_bytes(), NEW_GB)
        self.assertEqual(core.image('fpga_gg'), core.FIRMWARE_DIR / core.IMAGES['fpga_gg'][0])   # unchanged: bundled
        self.assertIn('1.4.0', plan.link_warning())

    def test_bundled_game_boy_cores_still_read_as_installed(self):
        bundled_gb, bundled_next = core.digest('fpga_gb'), core.digest('fpga_gb_next')
        doc, files = release()
        online.prepare(get=Server(doc, files), root=self.root)
        self.assertEqual(core.gb_core({core.SLOT_GB: bundled_gb}), 'stock')
        self.assertEqual(core.gb_core({core.SLOT_GB: bundled_next}), 'opt-in')
        self.assertEqual(core.gb_core({core.SLOT_GB: sha(NEW_GB)}), 'stock')

    def test_release_that_needs_a_newer_installer_is_not_used(self):
        doc, files = release(min_installer='9.0.0')
        server = Server(doc, files)
        result = online.prepare(get=server, root=self.root)
        self.assertEqual(result.status, 'needs_installer')
        self.assertEqual(server.got, [])
        self.assertEqual(core.RELEASE, core.bundled_release())

    def test_other_image_keys_need_a_newer_installer(self):
        doc, files = release()
        doc['images']['fpga_extra'] = dict(doc['images']['fpga_gg'])
        self.assertEqual(online.check(Server(doc, files)).status, 'needs_installer')

    def test_same_or_older_release_changes_nothing(self):
        for version in (core.bundled_release(), 'halcyon-1.2.0'):
            doc, files = release(version=version)
            server = Server(doc, files)
            self.assertEqual(online.prepare(get=server, root=self.root).status, 'current')
            self.assertEqual(server.got, [])
            self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')

    def test_checksum_mismatch_is_deleted_and_bundled_firmware_used(self):
        doc, files = release()
        result = online.prepare(get=Server(doc, files, broken={'halcyon-1.4.0-mcu.bin'}), root=self.root)
        self.assertEqual(result.status, 'offline')
        self.assertIn('checksum', result.error)
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')
        self.assertFalse((self.root / 'halcyon-1.4.0' / 'halcyon-1.4.0-mcu.bin').exists())
        self.assertFalse((self.root / 'halcyon-1.4.0' / 'firmware.json').exists())

    def test_offline_uses_the_cached_set_after_checking_it_again(self):
        doc, files = release()
        online.prepare(get=Server(doc, files), root=self.root)
        core.use_bundled()

        def no_network(url, limit):
            raise urllib.error.URLError('offline')
        result = online.prepare(get=no_network, root=self.root)
        self.assertEqual(result.status, 'offline')
        self.assertEqual(core.RELEASE, 'halcyon-1.4.0')
        (self.root / 'halcyon-1.4.0' / 'halcyon-1.4.0-mcu.bin').write_bytes(b'tampered')
        online.prepare(get=no_network, root=self.root)
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')   # a damaged cache is never used

    def test_cached_file_already_right_is_not_downloaded_again(self):
        doc, files = release()
        online.download(online.parse(json.dumps(doc).encode()), Server(doc, files), self.root)
        server = Server(doc, files)
        online.prepare(get=server, root=self.root)
        self.assertEqual(server.got, [])

    def test_no_manifest_and_offline_flag_use_the_bundled_firmware(self):
        self.assertEqual(online.prepare(get=Server(None, {}), root=self.root).status, 'offline')
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')
        doc, files = release()
        server = Server(doc, files)
        online.prepare(online=False, get=server, root=self.root)
        self.assertEqual(server.got, [])
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')

    def test_unsafe_or_malformed_manifests_are_refused(self):
        doc, _ = release()
        bad = [dict(doc, format=2), dict(doc, release='1.4.0'), dict(doc, tag='latest'),
               dict(doc, min_installer='soon'),
               dict(doc, images=dict(doc['images'], mcu=dict(doc['images']['mcu'], name='../evil.bin'))),
               dict(doc, images=dict(doc['images'], mcu=dict(doc['images']['mcu'], sha256='00'))),
               dict(doc, images=dict(doc['images'], mcu=dict(doc['images']['mcu'], size=10 ** 9))),
               dict(doc, past_gb_cores={'a' * 64: 'maybe'})]
        for d in bad:
            with self.assertRaises(ValueError):
                online.parse(json.dumps(d).encode())
        with self.assertRaises(ValueError):
            online.parse(b'\xff not json')

    def test_check_never_raises(self):
        def boom(url, limit):
            raise RuntimeError('anything')
        self.assertEqual(online.check(boom).status, 'offline')

    def test_old_cached_sets_are_pruned(self):
        (self.root / 'halcyon-1.3.5').mkdir(parents=True)
        doc, files = release()
        online.prepare(get=Server(doc, files), root=self.root)
        self.assertEqual([p.name for p in self.root.iterdir()], ['halcyon-1.4.0'])

    def test_long_release_name_is_refused_before_switching(self):
        with self.assertRaises(ValueError):
            core.use_firmware('halcyon-1.4.0-a-very-long-suffix.1', dict(core.IMAGES), dict(core.OPTIONAL_IMAGES), {})
        self.assertEqual(core.FIRMWARE_SOURCE, 'bundled')

    def test_manifest_round_trips(self):
        doc, _ = release()
        m = online.parse(json.dumps(doc).encode())
        self.assertEqual(online.parse(online.manifest_json(m)), m)


class ManifestScriptTest(unittest.TestCase):
    def test_script_writes_the_bundled_release(self):
        import make_firmware_manifest
        out = Path(tempfile.mkdtemp())
        with mock.patch('builtins.print'):
            make_firmware_manifest.main(['--tag', 'v1.3.0', '--out', str(out)])
        m = online.parse((out / 'firmware.json').read_bytes())
        self.assertEqual(m.release, core.RELEASE)
        self.assertTrue(online.compatible(m))
        self.assertEqual(online.to_download(m), {})
        for name, digest, size in m.images.values():
            self.assertEqual(sha((out / name).read_bytes()), digest)


if __name__ == '__main__':
    unittest.main()
