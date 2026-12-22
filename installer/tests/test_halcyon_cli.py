"""halcyon.py: the update engine from the command line, and the old scripts as aliases of it."""
import contextlib, io, json, os, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core, fpga, halcyon, halcyon_mcu, halcyon_versions, plan, settings
from plan import Device
import test_safety as ts

from test_online import CUR, NEXT  # noqa: E402
OLD_RELEASE = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1', 'chromatic': 'Halcyon 1.2.0 (ChroMagic)'}
CURRENT = ts.BOTH_CORES
TEST_BUILD = 'halcyon-1.3.1-test.1'
SILENT = 'silent'   # Chromatic(after=SILENT): no version answer after the write


_home = None


def setUpModule():
    """Keep the tests out of the real backups folders and settings file."""
    global _home
    _home = tempfile.TemporaryDirectory()
    root = Path(_home.name) / 'backups'
    root.mkdir()
    for name, value in (('backups_root', root), ('known_roots', [root]), ('check_firmware', False)):
        patcher = patch.object(settings, name, return_value=value)
        patcher.start()
        unittest.addModuleCleanup(patcher.stop)
    patcher = patch.object(core, 'LOCK_FILE', Path(_home.name) / 'halcyon-installer.lock')
    patcher.start()
    unittest.addModuleCleanup(patcher.stop)
    unittest.addModuleCleanup(_home.cleanup)


def local_image(path, version=TEST_BUILD):
    data = bytearray(b'\xff' * 0x1000)
    ts.put_app(data, 0, version)
    Path(path).write_bytes(bytes(data))
    return str(path)


def cli(*argv, answer=None):
    """Run halcyon.main; returns (exit code, everything printed)."""
    def ask(prompt=''):
        print(prompt)
        if answer is None:
            raise AssertionError('asked')
        return answer
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out), patch('builtins.input', side_effect=ask):
        code = halcyon.main(list(argv))
    return code, out.getvalue()


def one_device():
    return patch.object(core, 'device_ports', return_value=['test'])


class Chromatic:
    """A simulated Chromatic for whole-command tests: reads return its flash, writes are recorded, and the
    FPGA programmer must never be used."""
    def __init__(self, layout='three-systems', app='halcyon-1.2.0', running=OLD_RELEASE, record=CURRENT, after=None,
                 mac=None):
        self.mac = mac
        flash = ts.backup(layout, app)
        if record is not None:
            flash[core.CORE_RECORD_OFFSET:core.CORE_RECORD_OFFSET + core.CORE_RECORD_SIZE] = core.core_record(record)
        self.flash, self.running, self.after = bytes(flash), running, after
        self.events, self.reads = [], []

    def tool(self, port, args, idle_timeout=None):
        if args[:1] == ['read_mac']:
            if self.mac:
                return 'MAC: ' + self.mac + '\n'
            raise ValueError('The MCU tool failed: no answer')
        if args[0] == 'verify_flash':
            self.events.append(('verify', int(args[1], 16))); return ''
        offset = int(args[args.index('write_flash') + 7], 16)
        self.events.append(('write', offset, Path(args[-1]).name))
        return ''

    def read_flash(self, port, offset, size, path, log):
        self.reads.append((offset, size))
        Path(path).write_bytes(self.flash[offset:offset + size])

    def version(self, port, timeout=20):
        written = any(e[0] == 'write' for e in self.events)
        if written and self.after == SILENT:
            raise ValueError('No firmware version response.')
        return self.after if written and self.after else self.running

    @contextlib.contextmanager
    def connected(self):
        def programmer(*args, **kwargs):
            raise AssertionError('FPGA programmer used')
        with one_device(), patch.object(halcyon, 'sleep', lambda s: None), \
                patch.object(core, 'version', side_effect=self.version), \
                patch.object(core, 'run_tool', side_effect=self.tool), \
                patch.object(core, 'read_flash', side_effect=self.read_flash), \
                patch.object(fpga, 'preflight', side_effect=programmer), patch.object(fpga, 'flash', side_effect=programmer), \
                patch.object(fpga, 'reset', side_effect=programmer), patch.object(fpga, 'run', side_effect=programmer):
            yield self

    def writes(self):
        return [e for e in self.events if e[0] == 'write']


class Status(unittest.TestCase):
    def test_status_prints_rows(self):
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, '1 Dec')
        with one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'):
            code, out = cli('status')
        self.assertEqual(code, 0)
        self.assertIn(f'[x] MCU firmware  1.2.0 -> {CUR}', out)
        self.assertIn('[ ] Atari Lynx  current', out)
        self.assertIn('[ ] Game Boy core  current', out)
        self.assertIn('"gb_core": "stock"', out)
        self.assertIn('"mcu": "vhalcyon-1.2.0"', out)

    def test_status_json(self):
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, None)
        with one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'):
            code, out = cli('status', '--json')
        self.assertEqual(code, 0)
        data = json.loads(out)
        self.assertEqual(data['versions'], OLD_RELEASE)
        self.assertEqual(data['gb_core'], 'stock')
        self.assertEqual([r['key'] for r in data['rows'] if r['ticked'] and r['key'] != 'backup'], ['mcu'])

    def test_online_uses_newer_firmware_from_github(self):
        import online
        from test_online import Server, release
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, None)
        doc, files = release()
        self.addCleanup(core.use_bundled)
        with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'), patch.object(online, 'fetch', Server(doc, files)), \
                patch.object(online, 'cache_root', return_value=Path(tmp)):
            code, out = cli('status', '--online')
            core.use_bundled()
        self.assertEqual(code, 0)
        self.assertIn(f'Using Halcyon {NEXT} firmware downloaded from GitHub.', out)
        self.assertIn(f'[x] MCU firmware  1.2.0 -> {NEXT}', out)

    def test_release_needing_a_new_installer_is_named_not_used(self):
        import online
        from test_online import Server, release
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, None)
        doc, files = release(min_installer='9.0.0')
        with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'), patch.object(online, 'fetch', Server(doc, files)), \
                patch.object(online, 'cache_root', return_value=Path(tmp)):
            code, out = cli('status', '--online')
        self.assertIn(f'Halcyon {NEXT} is out, but it needs the new installer', out)
        self.assertIn(f'[x] MCU firmware  1.2.0 -> {CUR}', out)

    def test_offline_never_fetches(self):
        import online
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, None)
        with one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'), patch.object(settings, 'check_firmware', return_value=True), \
                patch.object(online, 'fetch', side_effect=AssertionError('fetched')):
            code, out = cli('status', '--json', '--offline')
        self.assertEqual(json.loads(out)['firmware'], {'release': core.RELEASE, 'source': 'bundled'})
        self.assertIsNone(json.loads(out)['needs_installer'])

    def test_locked_rows_show_their_reason(self):
        device = Device('three-systems', {**OLD_RELEASE, 'fpga': '18.38'}, {}, None, None)
        with one_device(), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'check_port_access'):
            code, out = cli('status')
        self.assertIn('[#] Atari Lynx  unknown (' + plan.UNTRUSTED + ')', out)

    def test_needs_exactly_one_chromatic(self):
        with patch.object(core, 'device_ports', return_value=[]), \
                patch.object(core, 'inspect', side_effect=AssertionError('read')):
            code, out = cli('status')
        self.assertEqual(code, 1)
        self.assertIn('Connect exactly one Chromatic', out)


class Update(unittest.TestCase):
    def test_update_only_mcu_with_local_image_never_runs_programmer(self):
        chromatic = Chromatic(after={**OLD_RELEASE, 'mcu': 'v' + TEST_BUILD, 'chromatic': 'Halcyon 1.3.1-test.1 (ChroMagic)'})
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            image = local_image(Path(tmp) / 'local.bin')
            code, out = cli('update', '--only', 'mcu', '--mcu', image, '--yes', '--backup-dir', tmp)
            folders = list(Path(tmp).glob('Halcyon-backup-*'))
            stage = json.loads((folders[0] / 'installation.json').read_text())['stage']
        self.assertEqual(code, 0, out)
        self.assertEqual(chromatic.writes(), [('write', core.THREE_SYSTEMS_APP[0], 'local.bin')])
        self.assertIn((0, 0x400000), chromatic.reads)   # a full backup first
        self.assertEqual(stage, 'complete')

    def test_local_build_is_written_even_when_the_bundled_one_is_installed(self):
        chromatic = Chromatic(running=core.TARGET, app=core.RELEASE,
                              after={**core.TARGET, 'mcu': 'v' + TEST_BUILD})
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            image = local_image(Path(tmp) / 'local.bin')
            code, out = cli('update', '--mcu', image, '--yes', '--backup-dir', tmp)
        self.assertEqual(code, 0, out)
        self.assertEqual(chromatic.writes(), [('write', core.THREE_SYSTEMS_APP[0], 'local.bin')])

    def test_local_build_must_pass_the_image_check(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(core, 'inspect', side_effect=AssertionError('read')):
            image = local_image(Path(tmp) / 'other.bin', version='9.9.9')
            code, out = cli('update', '--mcu', image, '--yes')
        self.assertEqual(code, 2)
        self.assertIn('9.9.9', out)

    def test_gb_image_must_be_a_gowin_fs_that_fits_the_slot(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(core, 'inspect', side_effect=AssertionError('read')):
            wrong = Path(tmp) / 'core.bin'; wrong.write_bytes(b'x')
            big = Path(tmp) / 'core.fs'; big.write_bytes(b'//comment\n' + b'1' * (8 * core.SLOT_GG + 8))
            text = Path(tmp) / 'text.fs'; text.write_bytes(b'not a bitstream')
            for path in (wrong, big, text):
                code, out = cli('update', '--gb-image', str(path), '--yes')
                self.assertEqual(code, 2, out)

    def test_real_cores_fit_a_slot(self):
        # The .fs text is about 7.4 MB; its bitstream (the lines of 0s and 1s, 8 to a byte) about 0.9 MB.
        for key in ('fpga_gb', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb_next'):
            self.assertLessEqual(core.check_core_image(core.image(key)), core.SLOT_GG - core.SLOT_GB)

    def test_gb_image_refused_when_the_gb_core_is_kept(self):
        name = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
        device = Device('three-systems', OLD_RELEASE, {**CURRENT, core.SLOT_GB: 'c' * 64}, None, '1 Dec')
        with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'check_port_access'), \
                patch.object(core, 'inspect', return_value=device), patch.object(core, 'run', side_effect=AssertionError('ran')), \
                patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (name, 'c' * 64)}):
            image = Path(tmp) / 'core.fs'; image.write_bytes(b'//Gowin\n' + b'01' * 64)
            code, out = cli('update', '--gb-image', str(image), '--yes')
        self.assertEqual(code, 1)
        self.assertIn('--gb-image', out)
        self.assertIn(plan.KEPT, out)

    def test_update_refuses_unknown_only_key(self):
        with patch.object(core, 'inspect', side_effect=AssertionError('read')), \
                patch.object(core, 'run', side_effect=AssertionError('ran')):
            code, out = cli('update', '--only', 'mcu,snes', '--yes')
        self.assertEqual(code, 2)
        self.assertIn("'snes'", out)
        self.assertIn('mcu, gb, ggnes, lynx', out)

    def test_locked_addition_is_announced(self):
        record = {**CURRENT, core.SLOT_LYNX: 'a' * 64}
        device = Device('three-systems', OLD_RELEASE, record, None, '1 Dec')
        with one_device(), patch.object(core, 'check_port_access'), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'run', side_effect=AssertionError('ran')):
            code, out = cli('update', '--only', 'lynx', answer='n')
        self.assertEqual(code, 1)
        self.assertIn('+ Game Boy core: ' + plan.AFTER_OTHERS, out)
        self.assertNotIn('+ Atari Lynx', out)
        self.assertIn('Write this? [y/N]', out)
        self.assertIn('Nothing was written.', out)

    def test_yes_runs_the_plan_that_was_shown(self):
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, '1 Dec')
        with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'check_port_access'), \
                patch.object(core, 'inspect', return_value=device), patch.object(core, 'run') as run:
            code, out = cli('update', '--gb', 'standard', '--fresh-backup', '--yes', '--backup-dir', tmp)
        self.assertEqual(code, 0, out)
        kwargs = run.call_args.kwargs
        self.assertEqual(kwargs['choice'], plan.Choice(None, 'standard', True))
        self.assertIs(kwargs['expect'], device)
        self.assertTrue(kwargs['backup'])
        self.assertIsNone(kwargs['images'])

    def test_gb_halcyon_picks_the_halcyon_core(self):
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, '1 Dec')
        for name in ('halcyon', 'experimental'):   # experimental: the name before 1.5.0, still accepted
            with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'check_port_access'), \
                    patch.object(core, 'inspect', return_value=device), patch.object(core, 'run') as run, \
                    patch.object(core, 'bundled', return_value=True):
                code, out = cli('update', '--gb', name, '--fresh-backup', '--yes', '--backup-dir', tmp)
            self.assertEqual(code, 0, out)
            self.assertEqual(run.call_args.kwargs['choice'].gb, 'experimental')

    def test_no_backup_refused_for_core_writes(self):
        device = Device('three-systems', OLD_RELEASE, dict(CURRENT), None, '1 Dec')
        with one_device(), patch.object(core, 'check_port_access'), patch.object(core, 'inspect', return_value=device), \
                patch.object(core, 'run', side_effect=AssertionError('ran')):
            code, out = cli('update', '--only', 'mcu,gb', '--no-backup', '--yes')
        self.assertEqual(code, 1)
        self.assertIn('--no-backup', out)
        self.assertIn('Nothing was written.', out)

    def test_no_backup_refused_by_the_engine_too(self):
        chromatic = Chromatic()
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            with self.assertRaises(ValueError) as caught:
                core.run('test', Path(tmp) / 'b', lambda s: None, plan.Choice(frozenset({'gb'})), sleep=lambda s: None,
                         backup=False)
        self.assertIn('--no-backup', str(caught.exception))
        self.assertEqual(chromatic.writes(), [])

    def test_no_backup_mcu_only_reads_only_the_table(self):
        chromatic = Chromatic(after={**OLD_RELEASE, 'mcu': 'v' + TEST_BUILD})
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            image = local_image(Path(tmp) / 'local.bin')
            code, out = cli('update', '--only', 'mcu', '--mcu', image, '--no-backup', '--yes', '--backup-dir', tmp)
        self.assertEqual(code, 0, out)
        inspect_reads = [(core.TABLE_OFFSET, 0xC00), (core.CORE_RECORD_OFFSET, core.CORE_RECORD_SIZE)]
        self.assertEqual(chromatic.reads, inspect_reads + [(core.TABLE_OFFSET, 0xC00)])
        self.assertEqual(chromatic.writes(), [('write', core.THREE_SYSTEMS_APP[0], 'local.bin')])



class ReadErrorAndLock(unittest.TestCase):
    def test_versions_unread_is_a_read_error_not_a_plan(self):
        # A three-systems Chromatic that gave no versions: its Experimental core must not be planned as Standard.
        name = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
        device = Device('three-systems', None, {**CURRENT, core.SLOT_GB: 'c' * 64}, None, '1 Dec')
        for argv in (('status',), ('status', '--json'), ('update', '--yes'), ('update', '--all', '--yes')):
            with one_device(), patch.object(core, 'check_port_access'), patch.object(core, 'inspect', return_value=device), \
                    patch.object(core, 'run', side_effect=AssertionError('ran')), \
                    patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (name, 'c' * 64)}):
                code, out = cli(*argv)
            self.assertEqual(code, 1, argv)
            self.assertIn(plan.VERSIONS_UNREAD.rstrip('.'), out, argv)
            self.assertNotIn('[', out, argv)   # no rows

    def test_another_process_holding_the_chromatic_stops_it(self):
        other = core.ProcessLock()
        self.assertTrue(other.try_take())
        try:
            with one_device(), patch.object(core, 'check_port_access'), \
                    patch.object(core, 'inspect', side_effect=AssertionError('read')), \
                    patch.object(core, 'run', side_effect=AssertionError('ran')):
                for argv in (('status',), ('update', '--yes'), ('backup',)):
                    code, out = cli(*argv)
                    self.assertEqual(code, 1, argv)
                    self.assertIn(core.DEVICE_IN_USE, out, argv)
        finally:
            other.release()
        self.assertFalse(core.PROCESS_LOCK.busy())

    def test_estimate_rounds_up(self):
        device = Device('three-systems', OLD_RELEASE, {**CURRENT, core.SLOT_GB: 'a' * 64}, None, '1 Dec')
        with one_device(), patch.object(core, 'inspect', return_value=device), patch.object(core, 'check_port_access'):
            code, out = cli('status')
        self.assertEqual(plan.make_plan(device).estimate_s, 250)
        self.assertIn('About 5 min.', out)

    def test_alias_with_nothing_to_write_says_so(self):
        device = Device('three-systems', dict(core.TARGET), dict(CURRENT), None, '1 Dec')
        real = plan.make_plan
        with one_device(), patch.object(core, 'check_port_access'), patch.object(core, 'inspect', return_value=device), \
                patch.object(plan, 'make_plan', side_effect=lambda d, c=plan.Choice(): real(d, plan.Choice(frozenset()))), \
                patch.object(core, 'run', side_effect=AssertionError('ran')):
            code, out = cli('update', '--only', 'mcu', '--mcu-alias', '--yes')
        self.assertEqual(code, 0, out)
        self.assertIn('Nothing to write', out)
        self.assertNotIn('needs more than the MCU firmware', out)


class EarlierBackups(unittest.TestCase):
    """status, update and the backup reuse all look in every backups folder the installer has used."""
    def roots(self, tmp):
        mine, other = Path(tmp) / 'mine', Path(tmp) / 'other'
        mine.mkdir(); other.mkdir()
        ts.earlier_backup(app='halcyon-1.2.0')(other)
        return mine, other

    def test_status_finds_a_backup_in_another_root(self):
        chromatic = Chromatic(mac=ts.MAC)
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            mine, other = self.roots(tmp)
            with patch.object(settings, 'backups_root', return_value=mine), \
                    patch.object(settings, 'known_roots', return_value=[mine, other]):
                code, out = cli('status')
        self.assertEqual(code, 0, out)
        self.assertIn('[x] Backup  reuse 1 Dec', out)

    def test_update_reuses_a_backup_in_another_root(self):
        chromatic = Chromatic(mac=ts.MAC, after={**OLD_RELEASE, 'mcu': 'v' + TEST_BUILD})
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            mine, other = self.roots(tmp)
            image = local_image(Path(tmp) / 'local.bin')
            with patch.object(settings, 'known_roots', return_value=[mine, other]):
                code, out = cli('update', '--only', 'mcu', '--mcu', image, '--yes', '--backup-dir', str(mine))
        self.assertEqual(code, 0, out)
        self.assertNotIn((0, 0x400000), chromatic.reads)
        self.assertEqual(chromatic.reads[-len(core.QUICK_REGIONS):], core.QUICK_REGIONS)

    def test_inspect_takes_roots(self):
        chromatic = Chromatic(mac=ts.MAC)
        with tempfile.TemporaryDirectory() as tmp, chromatic.connected():
            mine, other = self.roots(tmp)
            self.assertIsNone(core.inspect('test', mine / 'new', lambda s: None).earlier)
            self.assertEqual(core.inspect('test', mine / 'new', lambda s: None, roots=[other]).earlier, '1 Dec')


class Backup(unittest.TestCase):
    def test_backup_goes_into_a_new_folder(self):
        with tempfile.TemporaryDirectory() as tmp, one_device(), patch.object(core, 'backup_only') as backup_only:
            code, out = cli('backup', '--backup-dir', tmp)
        self.assertEqual(code, 0, out)
        port, folder, _ = backup_only.call_args.args
        self.assertEqual(port, 'test')
        self.assertIs(backup_only.call_args.kwargs['programmer'], False)
        self.assertEqual(Path(folder).parent, Path(tmp))
        self.assertTrue(Path(folder).name.startswith('Halcyon-backup-'))


class Restore(unittest.TestCase):
    def test_restore_without_backup_picks_newest_for_this_mac(self):
        with tempfile.TemporaryDirectory() as tmp:
            roots = [Path(tmp) / 'a', Path(tmp) / 'b']
            for root in roots:
                root.mkdir()
            ts.earlier_backup(layout='stock', app='0.13.4-art31', name='Halcyon-backup-20261101-120000')(roots[0])
            ts.earlier_backup(layout='stock', app='0.13.4-art31', name='Halcyon-backup-20261201-120000')(roots[1])
            ts.earlier_backup(layout='stock', app='0.13.4-art31', mac='24:0a:c4:00:00:00',
                              name='Halcyon-backup-20261215-120000')(roots[1])
            known = Device('three-systems', OLD_RELEASE, dict(CURRENT), ts.MAC, None)
            with one_device(), patch.object(core, 'read_mac', return_value=ts.MAC), \
                    patch.object(core, 'inspect', return_value=known), \
                    patch('settings.known_roots', return_value=roots), \
                    patch('settings.backups_root', return_value=roots[0]), \
                    patch.object(core, 'restore') as restore:
                code, out = cli('restore', '--yes')
            self.assertEqual(code, 0, out)
            chosen = restore.call_args.args[0]
            self.assertEqual(Path(chosen), roots[1] / 'Halcyon-backup-20261201-120000' / 'mcu-backup.bin')

    def test_missing_backup_file_is_reported_plainly(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(core, 'restore', side_effect=AssertionError('ran')):
            code, out = cli('restore', str(Path(tmp) / 'nothing.bin'), '--yes')
        self.assertEqual(code, 1)
        self.assertIn('STOPPED: ', out)
        self.assertNotIn('Traceback', out)

    def test_restore_named_backup_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            ts.earlier_backup(layout='stock', app='0.13.4-art31')(Path(tmp))
            folder = Path(tmp) / 'Halcyon-backup-20261201-120000'
            with patch.object(core, 'restore') as restore, patch.object(core, 'device_ports', return_value=[]):
                code, out = cli('restore', str(folder), '--yes', '--allow-unknown')   # no serial port to read
        self.assertEqual(code, 0, out)
        self.assertEqual(Path(restore.call_args.args[0]), folder / 'mcu-backup.bin')


class OldScripts(unittest.TestCase):
    def test_old_scripts_print_pointer_and_still_work(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), patch.object(halcyon, 'main', return_value=0) as main:
            self.assertEqual(halcyon_mcu.main(['halcyon_mcu.py', 'build.bin', '--yes', '--backup-dir', 'D']), 0)
            main.assert_called_with(['update', '--only', 'mcu', '--mcu', 'build.bin', '--mcu-alias', '--offline',
                                     '--backup-dir', 'D', '--yes'])
            self.assertEqual(halcyon_mcu.main(['halcyon_mcu.py', 'build.bin', '--no-backup']), 0)
            main.assert_called_with(['update', '--only', 'mcu', '--mcu', 'build.bin', '--mcu-alias', '--offline',
                                     '--no-backup'])
            self.assertEqual(halcyon_versions.main(['halcyon_versions.py']), 0)
            main.assert_called_with(['status'])
        self.assertIn('halcyon_mcu.py is now: python halcyon.py update --only mcu --mcu IMAGE', out.getvalue())
        self.assertIn('halcyon_versions.py is now: python halcyon.py status', out.getvalue())

    def test_read_flash_child_still_works(self):
        for module, argv in ((halcyon_mcu, ['halcyon_mcu.py']), (halcyon_versions, ['halcyon_versions.py']),
                             (halcyon, [])):
            with patch.object(core, 'read_flash_session') as session, \
                    patch.object(os, '_exit', side_effect=SystemExit) as exit_:
                args = ['--read-flash', 'COM3', '0x8000', '0xc00', 'out.bin']
                with self.assertRaises(SystemExit):
                    module.main(argv + args)
            session.assert_called_once_with('COM3', 0x8000, 0xC00, 'out.bin')
            exit_.assert_called_once_with(0)

    def test_cli_reads_flash_through_itself(self):
        command = halcyon.reader_command()
        self.assertEqual(command[1:], [str(Path(halcyon.__file__).resolve()), '--read-flash'])


if __name__ == '__main__':
    unittest.main()
