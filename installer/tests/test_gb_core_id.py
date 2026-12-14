"""Telling the stock and opt-in Game Boy cores apart (both report FPGA 50.1) from the core record."""
import unittest
from pathlib import Path
from unittest.mock import patch
import core

STOCK = core.IMAGES['fpga_gb'][1]
NEXT = core.OPTIONAL_IMAGES['fpga_gb_next'][1]
RUNNING = {'mcu': 'vhalcyon-1.2.0', 'fpga': '50.1'}


class GbCore(unittest.TestCase):
    def test_stock(self):
        self.assertEqual(core.gb_core({core.SLOT_GB: STOCK}, RUNNING), 'stock')

    def test_opt_in(self):
        self.assertEqual(core.gb_core({core.SLOT_GB: NEXT}, RUNNING), 'opt-in')

    def test_no_record_is_unknown(self):
        self.assertEqual(core.gb_core({}, RUNNING), 'unknown')

    def test_other_digest_is_unknown(self):
        self.assertEqual(core.gb_core({core.SLOT_GB: 'a' * 64}, RUNNING), 'unknown')

    def test_past_release_cores_keep_their_kind(self):
        self.assertEqual(core.gb_core({core.SLOT_GB: '7c1c028b19ea2413b6e2ed0ec8d22bda76123f3fb919dbfe81ee314d59a872de'},
                                      RUNNING), 'opt-in')   # 1.2.0 gb-gbc-next
        self.assertEqual(core.gb_core({core.SLOT_GB: '957cc70290cc92db99d5b43713e51691d63aed2b5521a9dafa0b88c8dffedb4b'},
                                      RUNNING), 'stock')    # 1.2.0 standard
        self.assertFalse(set(core.PAST_GB_CORES) & {STOCK, NEXT})

    def test_not_a_halcyon_fpga_is_unknown(self):
        self.assertEqual(core.gb_core({core.SLOT_GB: NEXT}, {'fpga': '1.0'}), 'unknown')

    def test_unbundled_next_core_never_matches_a_missing_record(self):
        with patch.dict(core.OPTIONAL_IMAGES, {'fpga_gb_next': ('x.fs', None)}):
            self.assertEqual(core.gb_core({}, RUNNING), 'unknown')


class ReadInstalledCores(unittest.TestCase):
    def test_reads_only_the_record_sector_and_never_writes(self):
        reads = []

        def fake_read(port, offset, size, path, log):
            reads.append((offset, size))
            Path(path).write_bytes(core.core_record({core.SLOT_GB: NEXT}))

        with patch.object(core, 'version', return_value=RUNNING), \
                patch.object(core, 'read_flash', side_effect=fake_read), \
                patch.object(core, 'run_tool', side_effect=AssertionError('no esptool writes')), \
                patch.object(core, 'write_and_verify', side_effect=AssertionError('no writes')):
            import tempfile
            with tempfile.TemporaryDirectory() as tmp:
                result = core.read_installed_cores('/dev/null', tmp)
        self.assertEqual(reads, [(core.CORE_RECORD_OFFSET, core.CORE_RECORD_SIZE)])
        self.assertEqual(result['gb'], 'opt-in')

    def test_sector_parse_matches_full_flash_parse(self):
        sector = core.core_record({core.SLOT_GB: STOCK})
        flash = b'\xff' * core.CORE_RECORD_OFFSET + sector
        self.assertEqual(core.parse_core_sector(sector), core.parse_core_record(flash))


if __name__ == '__main__':
    unittest.main()
