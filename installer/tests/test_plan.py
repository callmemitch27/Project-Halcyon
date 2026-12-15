"""The planner: defaults, locks, warnings, step order and estimate."""
import unittest
from unittest.mock import patch
import core, plan
from plan import Choice, Device
import test_safety as ts

GB, GG, NES, LYNX = ts.GB, ts.GG, ts.NES, ts.LYNX
OLD_GB = 'a' * 64
PAST_NEXT = '7c1c028b19ea2413b6e2ed0ec8d22bda76123f3fb919dbfe81ee314d59a872de'      # 1.2.0 gb-gbc-next
PAST_STANDARD = '957cc70290cc92db99d5b43713e51691d63aed2b5521a9dafa0b88c8dffedb4b'  # 1.2.0 standard
NEXT = 'b' * 64
NEXT_NAME = core.OPTIONAL_IMAGES['fpga_gb_next'][0]
CURRENT = {core.SLOT_GB: GB, core.SLOT_GG: GG, core.SLOT_NES: NES, core.SLOT_LYNX: LYNX}
OLD_RELEASE = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1', 'chromatic': 'Halcyon 1.2.0 (ChroMagic)'}
DAY = '14 Dec'


def device(layout='three-systems', running=core.TARGET, record=CURRENT, earlier=DAY):
    return Device(layout, running, dict(record), 'aa:bb:cc:dd:ee:ff', earlier)


def ticks(*keys):
    return Choice(ticks=frozenset(keys))


class Defaults(unittest.TestCase):
    def test_update_from_previous_release_ticks_mcu_and_gb(self):
        p = plan.make_plan(device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: OLD_GB}))
        self.assertEqual({r.key: r.ticked for r in p.rows},
                         {'backup': True, 'mcu': True, 'gb': True, 'ggnes': False, 'lynx': False})
        self.assertEqual((p.row('ggnes').status, p.row('lynx').status), ('current', 'current'))
        self.assertEqual(p.row('gb').status, 'rebuilt')
        self.assertEqual(p.row('mcu').status, '1.2.0 \u2192 ' + core.RELEASE.removeprefix('halcyon-'))
        self.assertEqual(p.row('backup').status, f'reuse {DAY}')
        self.assertEqual(p.steps, ['check', 'backup', 'mcu', 'fpga_gb', 'confirm'])
        self.assertFalse(p.temporary)
        self.assertFalse(any(r.locked for r in p.rows))

    def test_current_unit_ticks_nothing_but_the_backup(self):
        p = plan.make_plan(device())
        self.assertEqual([r.key for r in p.rows if r.ticked], ['backup'])
        self.assertEqual(p.row('mcu').status, 'current')
        self.assertEqual(p.writes, [])

    def test_stock_layout_locks_everything(self):
        p = plan.make_plan(device(layout='stock', running=ts.STOCK, record={}))
        self.assertTrue(all(r.locked and r.ticked for r in p.rows))
        self.assertEqual(p.row('mcu').reason, 'Needed for the first install')
        self.assertEqual(p.steps, ['check', 'backup', 'mcu', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb',
                                   'table', 'confirm'])
        self.assertTrue(p.table)

    def test_untrusted_record_locks_all_cores(self):
        for running in (ts.MB1 | {'fpga': '18.38'}, None):
            p = plan.make_plan(device(running=running))
            for key in ('gb', 'ggnes', 'lynx'):
                self.assertEqual((p.row(key).ticked, p.row(key).locked, p.row(key).reason),
                                 (True, True, "Your Chromatic's cores can't be checked, so all are written"))
            self.assertFalse(p.row('mcu').locked)

    def test_multiboot_without_record_writes_through_chromagic(self):
        p = plan.make_plan(device(running=ts.MB1, record={}))
        self.assertEqual(p.steps, ['check', 'backup', 'mcu', 'fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_lynx',
                                   'fpga_gb', 'confirm'])
        self.assertTrue(p.temporary)

    def test_unknown_record_defaults_standard_visible(self):
        d = device(record={})
        self.assertEqual(plan.installed_gb(d), 'unknown')
        p = plan.make_plan(d)
        self.assertEqual(p.row('gb').status, 'unknown')
        self.assertEqual(p.gb_key, 'fpga_gb')
        self.assertTrue(p.row('gb').ticked)

    def test_cleared_record_slots_pre_ticked(self):
        p = plan.make_plan(device(record={core.SLOT_GG: GG, core.SLOT_NES: NES}))
        self.assertTrue(p.row('gb').ticked and p.row('lynx').ticked)
        self.assertFalse(p.row('ggnes').ticked)
        self.assertEqual(p.row('lynx').status, 'unknown')
        self.assertEqual(p.steps, ['check', 'backup', 'fpga_chromagic', 'fpga_lynx', 'fpga_gb', 'confirm'])

    def test_first_backup_locked_fresh(self):
        p = plan.make_plan(device(earlier=None))
        row = p.row('backup')
        self.assertEqual((row.locked, row.reason), (True, 'First backup of this Chromatic'))
        self.assertEqual(p.estimate_s, 180 + 30)

    def test_fresh_backup_choice_is_not_locked(self):
        p = plan.make_plan(device(), Choice(fresh_backup=True))
        self.assertFalse(p.row('backup').locked)
        self.assertEqual(p.estimate_s, 180 + 30)


class Locks(unittest.TestCase):
    def test_ggnes_forces_gb_and_temporary(self):
        p = plan.make_plan(device(running=OLD_RELEASE), ticks('mcu', 'ggnes'))
        self.assertEqual((p.row('gb').ticked, p.row('gb').locked, p.row('gb').reason),
                         (True, True, 'Needed after writing other cores'))
        self.assertTrue(p.temporary)
        self.assertEqual(p.steps, ['check', 'backup', 'mcu', 'fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_gb',
                                   'confirm'])
        self.assertLess(p.steps.index('fpga_chromagic'), p.steps.index('fpga_gg'))

    def test_lynx_forces_gb_too(self):
        p = plan.make_plan(device(), ticks('lynx'))
        self.assertEqual(p.steps, ['check', 'backup', 'fpga_chromagic', 'fpga_lynx', 'fpga_gb', 'confirm'])

    def test_gb_switch_locks_gb(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}):
            p = plan.make_plan(device(), Choice(gb='experimental'))
        self.assertEqual((p.row('gb').ticked, p.row('gb').locked, p.row('gb').reason),
                         (True, True, 'Switching the Game Boy core'))
        self.assertEqual(p.gb_key, 'fpga_gb_next')
        self.assertEqual(p.steps, ['check', 'backup', 'fpga_gb', 'confirm'])

    def test_installed_experimental_stays_chosen_by_default(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}), \
                patch.object(core, 'bundled', return_value=True):
            d = device(record={**CURRENT, core.SLOT_GB: NEXT})
            self.assertEqual(plan.installed_gb(d), 'experimental')
            p = plan.make_plan(d)
        self.assertEqual(p.gb_key, 'fpga_gb_next')
        self.assertFalse(p.row('gb').locked)

    def test_experimental_not_bundled_is_kept(self):
        reason = "Your Experimental core is kept: this download doesn't include it"
        d = device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: NEXT})
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}), \
                patch.object(core, 'bundled', return_value=False):
            p = plan.make_plan(d, ticks('gb', 'ggnes', 'lynx'))
        for key in ('gb', 'ggnes', 'lynx'):
            self.assertEqual((p.row(key).ticked, p.row(key).locked, p.row(key).reason), (False, True, reason))
        self.assertFalse([s for s in p.steps if s.startswith('fpga_')])
        self.assertEqual(p.row('gb').status, 'current')

    def test_untrusted_lock_wins_over_keep(self):
        record = {**CURRENT, core.SLOT_GB: NEXT}
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}), \
                patch.object(core, 'bundled', return_value=False):
            for d in (device(running=None, record=record), device(running=ts.MB1 | {'fpga': '18.38'}, record=record),
                      device(layout='stock', running=ts.ART31, record=record)):
                self.assertEqual(plan.installed_gb(d), 'unknown')
                p = plan.make_plan(d)
                for key in ('gb', 'ggnes', 'lynx'):
                    self.assertEqual((p.row(key).ticked, p.row(key).locked), (True, True), (d, key))
                    self.assertNotIn('kept', p.row(key).reason)
                self.assertEqual(p.gb_key, 'fpga_gb')   # unknown installed core: Standard, shown in the switch

    def test_installed_gb_is_core_gb_core(self):
        for answer, expected in (('stock', 'standard'), ('opt-in', 'experimental'), ('unknown', 'unknown')):
            with patch.object(core, 'gb_core', return_value=answer) as gb_core:
                self.assertEqual(plan.installed_gb(device()), expected)
            gb_core.assert_called_once_with(CURRENT, core.TARGET)

    def test_past_experimental_core_stays_experimental(self):
        # Halcyon 1.2.0's gb-gbc-next: rebuilt as the current Experimental core, never put on Standard.
        d = device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: PAST_NEXT})
        with patch.object(core, 'bundled', return_value=True):
            self.assertEqual(plan.installed_gb(d), 'experimental')
            p = plan.make_plan(d)
        self.assertEqual(p.gb_key, 'fpga_gb_next')
        self.assertEqual((p.row('gb').ticked, p.row('gb').locked, p.row('gb').status), (True, False, 'rebuilt'))
        self.assertIn('fpga_gb', p.steps)

    def test_past_experimental_core_kept_when_not_bundled(self):
        d = device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: PAST_NEXT})
        with patch.object(core, 'bundled', return_value=False):
            p = plan.make_plan(d)
        self.assertEqual(p.gb_key, 'fpga_gb_next')
        self.assertEqual((p.row('gb').ticked, p.row('gb').locked, p.row('gb').reason), (False, True, plan.KEPT))
        self.assertFalse([s for s in p.steps if s.startswith('fpga_')])

    def test_past_standard_core_reads_standard(self):
        d = device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: PAST_STANDARD})
        self.assertEqual(plan.installed_gb(d), 'standard')
        p = plan.make_plan(d)
        self.assertEqual((p.gb_key, p.row('gb').ticked, p.row('gb').status), ('fpga_gb', True, 'rebuilt'))

    def test_unknown_core_defaults_to_standard(self):
        d = device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: OLD_GB})
        self.assertEqual(plan.installed_gb(d), 'unknown')
        self.assertEqual(plan.make_plan(d).gb_key, 'fpga_gb')

    def test_choosing_standard_overrides_keep(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}), \
                patch.object(core, 'bundled', return_value=False):
            p = plan.make_plan(device(record={**CURRENT, core.SLOT_GB: NEXT}), Choice(gb='standard'))
        self.assertEqual(p.steps, ['check', 'backup', 'fpga_gb', 'confirm'])

    def test_nothing_ticked_has_no_steps(self):
        p = plan.make_plan(device(), Choice(ticks=frozenset()))
        self.assertEqual(p.steps, ['check', 'backup', 'confirm'])
        self.assertEqual(p.writes, [])

    def test_locked_rows_survive_empty_ticks(self):
        p = plan.make_plan(device(layout='stock', running=ts.STOCK, record={}), Choice(ticks=frozenset()))
        self.assertEqual(len(p.writes), 6)


class Warnings(unittest.TestCase):
    def test_untick_mcu_only_gb(self):
        p = plan.make_plan(device(running=OLD_RELEASE), ticks('gb'))
        self.assertEqual(p.steps, ['check', 'backup', 'fpga_gb', 'confirm'])
        self.assertEqual(p.row('mcu').warning, 'Mixing releases is untested')

    def test_mcu_only_warns_about_link(self):
        p = plan.make_plan(device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: OLD_GB}), ticks('mcu'))
        self.assertEqual(p.steps, ['check', 'backup', 'mcu', 'confirm'])
        self.assertEqual(p.row('gb').warning, f"The link cable needs the {core.RELEASE.removeprefix('halcyon-')} Game Boy core")

    def test_mcu_only_with_current_gb_has_no_warning(self):
        p = plan.make_plan(device(running=OLD_RELEASE), ticks('mcu'))
        self.assertEqual(p.row('gb').warning, '')

    def test_current_item_ticked_warns(self):
        p = plan.make_plan(device(), ticks('mcu'))
        self.assertEqual(p.row('mcu').warning, 'Already current, rewriting anyway')

    def test_no_warning_by_default(self):
        p = plan.make_plan(device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: OLD_GB}))
        self.assertEqual([r.warning for r in p.rows], [''] * 5)


class Outcome(unittest.TestCase):
    def test_estimate_sums_ticked(self):
        p = plan.make_plan(device(running=OLD_RELEASE, record={**CURRENT, core.SLOT_GB: OLD_GB}))
        self.assertEqual(p.estimate_s, 10 + 60 + 150 + 30)

    def test_stock_estimate_counts_every_core_and_the_table(self):
        p = plan.make_plan(device(layout='stock', running=ts.STOCK, record={}, earlier=None))
        self.assertEqual(p.estimate_s, 180 + 60 + 4 * 150 + 10 + 30)

    def test_record_after_has_written_slots_only_changed(self):
        p = plan.make_plan(device(running=OLD_RELEASE, record={core.SLOT_GG: GG, core.SLOT_GB: OLD_GB}),
                           ticks('gb'))
        self.assertEqual(p.record_after, {core.SLOT_GG: GG, core.SLOT_GB: GB})

    def test_record_after_for_everything(self):
        p = plan.make_plan(device(layout='stock', running=ts.STOCK, record={}))
        self.assertEqual(p.record_after, CURRENT)


class MatchesFpgaPlan(unittest.TestCase):
    """Hard-coded expectations (from test_gb_next and test_safety), not core.fpga_plan, which wraps make_plan."""
    def writes(self, d, gb='standard'):
        p = plan.make_plan(d, Choice(gb=gb))
        return (p.temporary, 'fpga_gg' in p.steps, 'fpga_nes' in p.steps, 'fpga_lynx' in p.steps,
                'fpga_gb' in p.steps)

    def test_matches_fpga_plan(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': (NEXT_NAME, NEXT)}), \
                patch.object(core, 'bundled', return_value=False):
            stock, nxt = device(), device(record={**CURRENT, core.SLOT_GB: NEXT})
            self.assertEqual(self.writes(stock), (False, False, False, False, False))
            self.assertEqual(self.writes(stock, 'experimental'), (False, False, False, False, True))
            self.assertEqual(self.writes(nxt, 'experimental'), (False, False, False, False, False))
            self.assertEqual(self.writes(nxt), (False, False, False, False, True))

    def test_upgrade_cases_from_test_safety(self):
        for running in (ts.MB1, None):
            self.assertEqual(self.writes(device(running=running, record={})), (True, True, True, True, True))
        self.assertEqual(self.writes(device(layout='stock', running=ts.STOCK, record={})),
                         (False, True, True, True, True))
        self.assertEqual(self.writes(device(record={core.SLOT_NES: NES, core.SLOT_LYNX: LYNX})),
                         (True, True, True, False, True))   # Game Gear and NES go together
        self.assertEqual(self.writes(device(record={core.SLOT_GG: GG, core.SLOT_NES: NES})),
                         (True, False, False, True, True))

    def test_core_fpga_plan_wrapper(self):
        self.assertEqual(core.fpga_plan('three-systems', core.TARGET, CURRENT), (False, False, False, False, False))
        self.assertEqual(core.fpga_plan('three-systems', ts.MB1, {}), (True, True, True, True, True))



class ReadError(unittest.TestCase):
    """A three-systems unit that gave no versions is a failed read, not a plan: its record can't be believed,
    so an Experimental unit would read as unknown and default to Standard."""
    def test_three_systems_without_versions_is_a_read_error(self):
        self.assertTrue(plan.versions_unread(device(running=None, record={**CURRENT, core.SLOT_GB: PAST_NEXT})))
        self.assertFalse(plan.versions_unread(device()))
        # The other untrusted cases stay plans: an old FPGA, and the stock layout (older firmware has no fwversion).
        self.assertFalse(plan.versions_unread(device(running=ts.MB1 | {'fpga': '18.38'})))
        self.assertFalse(plan.versions_unread(device(layout='stock', running=None, record={})))
        self.assertIn('Read again', plan.VERSIONS_UNREAD)


class GgNesSlots(unittest.TestCase):
    """Game Gear + NES is one row. Ticked by default because one slot differs, only that slot is written;
    ticked by the user (Reinstall everything included), both are."""
    RECORD = {**CURRENT, core.SLOT_GG: '1' * 64}

    def test_default_tick_writes_only_the_slot_that_differs(self):
        p = plan.make_plan(device(record=self.RECORD))
        self.assertIn('fpga_gg', p.run_steps)
        self.assertNotIn('fpga_nes', p.run_steps)
        # The estimate counts the cores actually written: temporary, Game Gear and Game Boy.
        self.assertEqual(p.estimate_s, 10 + 3 * 150 + 30)

    def test_user_tick_writes_both(self):
        for choice in (ticks('ggnes'), ticks('mcu', 'gb', 'ggnes', 'lynx')):
            p = plan.make_plan(device(record=self.RECORD), choice)
            self.assertIn('fpga_gg', p.run_steps, choice)
            self.assertIn('fpga_nes', p.run_steps, choice)

    def test_link_warning_names_this_release(self):
        self.assertIn(core.RELEASE.removeprefix('halcyon-'), plan.LINK_WARNING)

if __name__ == '__main__':
    unittest.main()
