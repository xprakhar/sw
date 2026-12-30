"""Fast, tool-independent regression tests for the Python CI helpers."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import ci

runner_path = ci.ROOT / "genmc/run-local.py"
spec = importlib.util.spec_from_file_location("genmc_runner", runner_path)
genmc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(genmc)


class OrchestrationTests(unittest.TestCase):
    def test_build_interfaces(self):
        self.assertEqual(ci.test_option("option(SW_BUILD_TESTS \"Build\" ON)"), "SW_BUILD_TESTS")
        self.assertEqual(ci.test_option("option(WEFT_BUILD_TESTS \"Build\" ON)"), "WEFT_BUILD_TESTS")
        with self.assertRaises(ValueError):
            ci.test_option("project(unknown)")

    def test_branch_and_message_conventions(self):
        self.assertTrue(ci.valid_branch("main", "main.12"))
        self.assertTrue(ci.valid_branch("main.25", "main.25.26"))
        self.assertFalse(ci.valid_branch("main", "main.012"))
        self.assertFalse(ci.valid_branch("main", "main.25.26"))
        self.assertTrue(ci.valid_message("[CI/CD] Update workflows\n\nDescribe changes.\n"))
        self.assertFalse(ci.valid_message("[CI/CD] Title\nNo body\n"))
        self.assertFalse(ci.valid_message("[CI/CD] Title\n\n \n"))

    def test_suite_selection(self):
        self.assertEqual(ci.choose_suite("push", "refs/heads/main", "main"), "full")
        self.assertEqual(ci.choose_suite("push", "refs/heads/main.12", "main"), "quick")
        self.assertEqual(ci.choose_suite("pull_request", "refs/pull/2/merge", "main", 0), "quick")
        self.assertEqual(ci.choose_suite("pull_request", "refs/pull/2/merge", "main", 1), "full")
        self.assertEqual(ci.choose_suite("pull_request", "refs/pull/2/merge", "main", 128), "full")
        self.assertEqual(ci.choose_suite("schedule", "refs/heads/main", "main"), "full")

    def test_non_gating_selectors(self):
        self.assertIn(ci.LEGACY_STRESS, ci.gating_selector())
        self.assertEqual(ci.stress_selector("All Labels:\n  non-gating\n"), ["-L", "^non-gating$"])
        self.assertEqual(ci.stress_selector("All Labels:\n  experimental-queue\n"), ["-R", ci.LEGACY_STRESS])
        self.assertEqual(ci.gating_selector("tsan"), ["--label-exclude", ci.NON_GATING_TSAN])
        self.assertEqual(ci.stress_selector("", "tsan"), ["--label-regex", ci.NON_GATING_TSAN])

    def test_evidence(self):
        import json
        with tempfile.TemporaryDirectory() as tmp, patch.object(ci, "EVIDENCE", Path(tmp)):
            with patch.dict(os.environ, {"GITHUB_SHA": "abc", "WEFT_EVIDENCE_STATUS": "failure",
                                        "GITHUB_STEP_SUMMARY": ""}):
                ci.record()
                ci.record(True)
            self.assertEqual(json.loads((Path(tmp) / "context.json").read_text())["commit"], "abc")
            self.assertEqual(json.loads((Path(tmp) / "outcome.json").read_text())["job_status"], "failure")


class ModelRunnerTests(unittest.TestCase):
    def test_recursive_discovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in (("queue/quick.cxx", ""), ("queue/slow.cxx", "// GenMC tier: extended\n"),
                               ("controls/negative.cxx", "// GenMC tier: extended\n// GenMC expected assertion: x\n")):
                path = root / name
                path.parent.mkdir(exist_ok=True)
                path.write_text(text)
            self.assertEqual(genmc.discover(root, True), ["controls/negative.cxx", "queue/quick.cxx"])
            self.assertEqual(len(genmc.discover(root)), 3)
            self.assertEqual(genmc.expected_assertion(root / "controls/negative.cxx"), "x")

    def test_verdict_is_fail_closed(self):
        positive = "Number of complete executions explored: 2\n"
        negative = "Error detected: Safety violation!\nAssertion violation: observed == 42\n"
        self.assertTrue(genmc.verdict("pass", 0, positive, False))
        self.assertFalse(genmc.verdict("pass", 0, "", False))
        self.assertFalse(genmc.verdict("pass", 0, positive + "Error detected: Safety violation!", True))
        self.assertFalse(genmc.verdict("pass", 124, positive, False))
        self.assertTrue(genmc.verdict("assertion", 1, negative, True, "observed == 42"))
        self.assertFalse(genmc.verdict("assertion", 124, negative, True, "observed == 42"))
        self.assertFalse(genmc.verdict("assertion", 1, negative, False, "observed == 42"))
        self.assertFalse(genmc.verdict("assertion", 1, negative, True, "wrong"))

    def test_process_timeout_preserves_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "model.log"
            status = genmc.execute_model([sys.executable, "-u", "-c",
                                            "import time; print('partial evidence'); time.sleep(30)"],
                                           log, 1)
            self.assertIn(status, (124, 137))
            self.assertIn("partial evidence", log.read_text())


if __name__ == "__main__":
    unittest.main()
