from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
import unittest
from unittest.mock import patch

from tools import simulate_install_partition as simulator


MIB = 1024 * 1024
GB300 = 300_000_000_000


class SimulateInstallPartitionTests(unittest.TestCase):
    def test_exact_decimal_size_fits_boundary(self):
        self.assertEqual(simulator.plan_install((MIB - 1, MIB + GB300), []),
                         (MIB, MIB + GB300))

    def test_unsorted_occupied_ranges_are_not_modified_or_overlapped(self):
        occupied = [(MIB * 5 + GB300, MIB * 6 + GB300), (0, MIB + 1)]
        original = occupied.copy()
        self.assertEqual(simulator.plan_install((0, MIB * 7 + GB300), occupied),
                         (2 * MIB, 2 * MIB + GB300))
        self.assertEqual(occupied, original)

    def test_validates_all_ranges_before_returning_a_plan(self):
        with self.assertRaisesRegex(ValueError, "overlap"):
            simulator.plan_install((0, 3 * GB300),
                                   [(2 * GB300, 2 * GB300 + 50),
                                    (2 * GB300 + 1, 2 * GB300 + 60)])
        with self.assertRaisesRegex(ValueError, "outside"):
            simulator.plan_install((0, GB300), [(GB300, 2 * GB300)])

    def test_adjacent_occupied_intervals_are_valid(self):
        self.assertEqual(simulator.plan_install((0, 2 * GB300),
                                               [(0, MIB), (MIB, 2 * MIB)]),
                         (2 * MIB, 2 * MIB + GB300))

    def test_alignment_can_make_raw_space_insufficient(self):
        with self.assertRaisesRegex(ValueError, "no aligned contiguous"):
            simulator.plan_install((1, GB300 + 1), [])

    def test_combined_disjoint_free_space_is_not_enough(self):
        with self.assertRaisesRegex(ValueError, "no aligned contiguous"):
            simulator.plan_install((0, GB300 + 3 * MIB), [(GB300 // 2, GB300 // 2 + MIB)])

    def test_rejects_bad_geometry(self):
        for usable in ((False, GB300), (2, 1), (-1, GB300), (0, 2**64), [0]):
            with self.subTest(usable=usable):
                with self.assertRaises(ValueError):
                    simulator.plan_install(usable, [])

    def call_cli(self, value):
        with (patch("sys.stdin", StringIO(json.dumps(value))),
              redirect_stdout(StringIO()) as output, redirect_stderr(StringIO()) as error):
            result = simulator.main([])
        return result, output.getvalue(), error.getvalue()

    def test_cli_reports_a_simulation_in_bytes(self):
        result, output, error = self.call_cli({"usable": [0, GB300], "occupied": []})
        self.assertEqual((result, error), (0, ""))
        self.assertEqual(json.loads(output), {
            "simulated": True, "start_byte": 0, "end_exclusive_byte": GB300,
            "size_bytes": GB300, "start_alignment_bytes": MIB,
        })

    def test_cli_no_fit_never_emits_a_plan(self):
        result, output, error = self.call_cli({"usable": [0, GB300 - 1], "occupied": []})
        self.assertEqual((result, output), (1, ""))
        self.assertIn("no aligned contiguous", error)

    def test_cli_rejects_misspelled_occupied_key_instead_of_assuming_free_space(self):
        result, output, error = self.call_cli({"usable": [0, GB300], "occuppied": []})
        self.assertEqual((result, output), (1, ""))
        self.assertIn("usable and occupied", error)


if __name__ == "__main__":
    unittest.main()
