"""Unit checks for artifact selection and the quality helper."""
from pathlib import Path
import tempfile
import unittest

from quality import benchmark_measurements_ok, coverage_objects


class CoverageSelectionTests(unittest.TestCase):
    def test_select_distinct_instrumented_test_binaries(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build"
            build.mkdir()
            exe = build / "unit-test"
            exe.touch()
            other = root / "not-in-build"
            other.touch()
            info = {"tests": [
                {"command": [str(exe), "--gtest_filter=one"]},
                {"command": [str(exe), "--gtest_filter=two"]},
                {"command": [str(other)]},
                {"command": [str(build / "not-found")]},
                {"name": "not-discovered"},
            ]}
            self.assertEqual(coverage_objects(info, build), [exe.resolve()])

    def test_empty_listing_is_empty(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(coverage_objects({}, Path(tmp)), [])


class BenchmarkTests(unittest.TestCase):
    def test_reject_empty_or_failed_benchmark(self):
        self.assertFalse(benchmark_measurements_ok({}))
        self.assertFalse(benchmark_measurements_ok({"benchmarks": [{"error_occurred": True}]}))
        self.assertTrue(benchmark_measurements_ok({"benchmarks": [{"name": "BM_CacheRemap", "iterations": 100}]}))


if __name__ == "__main__":
    unittest.main()
