import json, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core, settings
from test_safety import MAC, earlier_backup


class Home(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.home = Path(self.tmp.name)
        patcher = patch.object(Path, 'home', return_value=self.home)
        patcher.start()
        self.addCleanup(patcher.stop)
        docs = patch.object(settings, 'documents_folder', return_value=self.home / 'Documents')
        docs.start()
        self.addCleanup(docs.stop)


class Settings(Home):
    def test_missing_or_bad_file_is_empty(self):
        self.assertEqual(settings.load(), {})
        path = self.home / '.halcyon-installer.json'
        for text in ('{not json', '[1, 2]', ''):
            path.write_text(text)
            self.assertEqual(settings.load(), {})
        path.unlink(); path.mkdir()
        self.assertEqual(settings.load(), {})

    def test_save_is_atomic_and_round_trips(self):
        settings.save({'a': 1})
        self.assertEqual(settings.load(), {'a': 1})
        self.assertEqual([p.name for p in self.home.iterdir() if p.name.startswith('.halcyon')], ['.halcyon-installer.json'])

    def test_consent_survives_minor_and_resets_on_major(self):
        self.assertFalse(settings.consented('1.3.0'))
        settings.accept('1.3.0')
        self.assertTrue(settings.consented('1.3.0'))
        self.assertTrue(settings.consented('1.4.0'))
        self.assertFalse(settings.consented('2.0.0'))

    def test_default_root_under_documents(self):
        root = settings.backups_root()
        self.assertEqual(root, self.home / 'Documents' / 'Project Halcyon' / 'backups')
        self.assertTrue(root.is_dir())
        self.assertEqual(settings.known_roots(), [root])

    def test_changed_root_remembered_and_known(self):
        other = self.home / 'elsewhere'
        settings.set_backups_root(other)
        self.assertEqual(settings.backups_root(), other)
        self.assertTrue(other.is_dir())
        default = self.home / 'Documents' / 'Project Halcyon' / 'backups'
        self.assertEqual(settings.known_roots(), [default, other])
        settings.set_backups_root(default)
        settings.set_backups_root(other)
        self.assertEqual(settings.known_roots(), [default, other])



class AppAlias(unittest.TestCase):
    def test_app_keeps_documents_folder_alias(self):
        import app
        self.assertIs(app.documents_folder, settings.documents_folder)


class EarlierBackup(Home):
    def test_earlier_backup_found_in_other_root(self):
        mine, other = self.home / 'a', self.home / 'b'
        mine.mkdir(); other.mkdir()
        earlier_backup()(other)
        folder = mine / 'Halcyon-backup-20261214-120000'
        self.assertIsNone(core.earlier_backup(folder, MAC))
        self.assertIsNone(core.earlier_backup(folder, MAC, roots=[mine]))
        found = core.earlier_backup(folder, MAC, roots=[mine, other])
        self.assertEqual(found[0], other / 'Halcyon-backup-20261201-120000')


class Lock(unittest.TestCase):
    def test_lock_refuses_second_owner(self):
        lock = core.DeviceLock()
        self.assertIsNone(lock.owner())
        self.assertTrue(lock.try_take('update'))
        self.assertFalse(lock.try_take('library'))
        self.assertEqual(lock.owner(), 'update')
        lock.release('library')
        self.assertEqual(lock.owner(), 'update')
        lock.release('update')
        self.assertIsNone(lock.owner())
        self.assertTrue(lock.try_take('library'))

    def test_owner_is_set_with_the_lock(self):
        # Taking the lock and naming its owner happen under one mutex, so owner() never reads None while held.
        import threading
        lock, taken = core.DeviceLock(), []
        with lock._mutex:
            t = threading.Thread(target=lambda: taken.append(lock.try_take('a')))
            t.start()
            t.join(0.2)
            self.assertTrue(t.is_alive())
            self.assertEqual(taken, [])
        t.join()
        self.assertEqual((taken, lock.owner()), ([True], 'a'))

    def test_module_level_instance(self):
        self.assertIsInstance(core.DEVICE_LOCK, core.DeviceLock)


if __name__ == '__main__':
    unittest.main()
