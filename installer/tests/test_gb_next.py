"""The opt-in next GB/GBC core: written to slot 0 instead of the stock core, only when bundled."""
import functools, hashlib, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
import core
import test_safety as ts

NEXT_BYTES = b'halcyon gb-gbc-next test image'
NEXT_DIGEST = hashlib.sha256(NEXT_BYTES).hexdigest()
NEXT_NAME = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
GB, GG, NES, LYNX = ts.GB, ts.GG, ts.NES, ts.LYNX
OTHERS = {core.SLOT_GG: GG, core.SLOT_NES: NES, core.SLOT_LYNX: LYNX}
UPDATE = dict(layout='three-systems', app='1.0.0-beta', running=core.TARGET)


class Bundling(unittest.TestCase):
    def test_bundled_in_this_release(self):
        self.assertIsNotNone(core.OPTIONAL_IMAGES['fpga_gb_next'][1])
        self.assertTrue(core.bundled('fpga_gb_next'))
        self.assertEqual(core.gb_core_key(True), 'fpga_gb_next')

    def test_without_a_digest_it_is_never_offered(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, None)}):
            self.assertFalse(core.bundled('fpga_gb_next'))
            self.assertEqual(core.gb_core_key(False), 'fpga_gb')
            with self.assertRaises(ValueError):
                core.gb_core_key(True)

    def test_optional_images_are_not_required(self):
        self.assertNotIn('fpga_gb_next', core.IMAGES)
        self.assertEqual(set(core.check_images()), set(core.IMAGES))

    def test_bundled_image_is_checked_like_the_others(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / NEXT_NAME
            path.write_bytes(NEXT_BYTES)
            with patch.object(core, 'FIRMWARE_DIR', Path(tmp)), \
                    patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT_DIGEST)}):
                self.assertTrue(core.bundled('fpga_gb_next'))
                self.assertEqual(core.gb_core_key(True), 'fpga_gb_next')
                path.write_bytes(NEXT_BYTES + b'!')   # damaged
                self.assertFalse(core.bundled('fpga_gb_next'))
                with self.assertRaises(ValueError):
                    core.gb_core_key(True)

    def test_plan_compares_slot0_with_the_chosen_core(self):
        stock = {**OTHERS, core.SLOT_GB: GB}
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT_DIGEST)}):
            nxt = {**OTHERS, core.SLOT_GB: NEXT_DIGEST}
            plan = functools.partial(core.fpga_plan, 'three-systems', core.TARGET)
            self.assertEqual(plan(stock), (False, False, False, False, False))
            self.assertEqual(plan(stock, 'fpga_gb_next'), (False, False, False, False, True))
            self.assertEqual(plan(nxt, 'fpga_gb_next'), (False, False, False, False, False))
            self.assertEqual(plan(nxt), (False, False, False, False, True))


class Flows(unittest.TestCase):
    perform = ts.Flows.perform
    fpga_writes = ts.Flows.fpga_writes

    def run_install(self, gb_next, **kwargs):
        """Flows.perform with the next image bundled (in a temporary folder) and the chosen core."""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / NEXT_NAME
            path.write_bytes(NEXT_BYTES)
            real_image = core.image
            install = functools.partial(core.install, gb_next=gb_next)
            with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT_DIGEST)}), \
                    patch.object(core, 'image', side_effect=lambda k: path if k == 'fpga_gb_next' else real_image(k)), \
                    patch.object(core, 'install', install):
                return self.perform(**kwargs)

    def test_fresh_install_writes_next_to_slot0_and_records_it(self):
        _, writes, error, stage = self.run_install(True)
        self.assertIsNone(error); self.assertEqual(stage, 'complete')
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GG, core.IMAGES['fpga_gg'][0]),
                                                    (core.SLOT_NES, core.IMAGES['fpga_nes'][0]),
                                                    (core.SLOT_LYNX, core.IMAGES['fpga_lynx'][0]),
                                                    (core.SLOT_GB, NEXT_NAME)])
        self.assertEqual(self.records, [{**OTHERS, core.SLOT_GB: NEXT_DIGEST}])

    def test_switch_from_stock_to_next_rewrites_only_slot0(self):
        _, writes, error, _ = self.run_install(True, **UPDATE, record={**OTHERS, core.SLOT_GB: GB})
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GB, NEXT_NAME)])
        self.assertEqual(self.records, [OTHERS, {**OTHERS, core.SLOT_GB: NEXT_DIGEST}])

    def test_next_already_installed_is_skipped(self):
        _, writes, error, _ = self.run_install(True, **UPDATE, record={**OTHERS, core.SLOT_GB: NEXT_DIGEST})
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [])
        self.assertEqual(self.records, [])

    def test_switch_back_to_stock_rewrites_slot0(self):
        _, writes, error, _ = self.run_install(False, **UPDATE, record={**OTHERS, core.SLOT_GB: NEXT_DIGEST})
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [(core.SLOT_GB, core.IMAGES['fpga_gb'][0])])
        self.assertEqual(self.records, [OTHERS, ts.BOTH_CORES])

    def test_install_keeps_the_installed_core_by_default(self):
        # gb_next=None (the default) keeps the core the Chromatic has: an Experimental unit stays Experimental.
        _, writes, error, _ = self.run_install(None, **UPDATE, record={**OTHERS, core.SLOT_GB: NEXT_DIGEST})
        self.assertIsNone(error)
        self.assertEqual(self.fpga_writes(writes), [])
        import inspect
        self.assertIsNone(inspect.signature(core.install).parameters['gb_next'].default)

    def test_unbundled_next_writes_nothing(self):
        with patch.object(core, 'install', functools.partial(core.install, gb_next=True)), \
                patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, None)}):
            events, writes, error, stage = self.perform(**UPDATE)
        self.assertIsInstance(error, ValueError)
        self.assertEqual(writes, [])
        self.assertNotIn('read_flash', events)


if __name__ == '__main__':
    unittest.main()


class AppButton(unittest.TestCase):
    """The Update tab's Update runs core.run with the pick list's choice: the Game Boy core switch reaches it,
    and an Experimental unit is never put back on Standard (the old Install did gb_next=False)."""
    def begin(self, device, choice):
        import app, plan, types
        works = []
        fake = types.SimpleNamespace(busy=False, consent=True, device=device, choice=choice, demo=None,
                                     log=lambda *a: None, update_plan=None)
        fake.current_plan = lambda: plan.make_plan(device, choice)
        fake.one_port = lambda: 'COM9'
        fake.take_device = lambda owner: True
        fake.new_backup_folder = lambda: Path(tempfile.gettempdir()) / 'Halcyon-backup-test'
        fake.run = lambda operation, work, folder, **kw: works.append((operation, work))
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT_DIGEST)}), \
                patch.object(app.settings, 'known_roots', return_value=[]), \
                patch.object(app.core, 'install', side_effect=AssertionError('the Update tab never calls install')), \
                patch.object(app.core, 'run') as run:
            fake.drawn = (core.RELEASE, fake.current_plan())   # what the Update tab showed
            app.App.begin_update(fake)
            operation, work = works[0]
            work()
            kwargs = run.call_args.kwargs
            gb_key = plan.make_plan(kwargs['expect'], kwargs['choice']).gb_key
        self.assertEqual(operation, 'update')
        return kwargs['choice'], gb_key

    def device(self, gb_digest):
        import plan
        return plan.Device('three-systems', dict(core.TARGET), {**OTHERS, core.SLOT_GB: gb_digest}, 'aa:bb', '14 Dec')

    def test_experimental_installed_is_kept(self):
        import plan
        with patch.object(core, 'bundled', return_value=True):
            choice, gb_key = self.begin(self.device(NEXT_DIGEST), plan.Choice(frozenset({'mcu'})))
        self.assertIsNone(choice.gb)
        self.assertEqual(gb_key, 'fpga_gb_next')

    def test_switch_to_experimental(self):
        import plan
        with patch.object(core, 'bundled', return_value=True):
            choice, gb_key = self.begin(self.device(GB), plan.Choice(gb='experimental'))
        self.assertEqual((choice.gb, gb_key), ('experimental', 'fpga_gb_next'))

    def test_switch_back_to_standard(self):
        import plan
        choice, gb_key = self.begin(self.device(NEXT_DIGEST), plan.Choice(gb='standard'))
        self.assertEqual((choice.gb, gb_key), ('standard', 'fpga_gb'))
