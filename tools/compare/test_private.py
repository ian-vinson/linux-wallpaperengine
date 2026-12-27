#!/usr/bin/env python3
"""Checks private.py: python3 tools/compare/test_private.py. Attempts run in the sandbox, on names that don't exist."""
import os, subprocess, sys, tempfile, unittest
from pathlib import Path

import private

ATTEMPT = """
import sys
from pathlib import Path
for path in sys.argv[1:]:
    try:
        Path(path, "lwe-guard-test").write_text("x")
        print("worked")
    except OSError:
        print("refused")
"""


class PrivateTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix="lwe-guard-")
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name)
        for sub in ("home", "run"):
            (self.tmp / sub).mkdir(mode=0o700)
        self.env = private.environment(self.tmp)

    def test_problems(self):
        self.assertEqual(private.problems(self.env), [])
        for name, value in (("HOME", private.HOME), ("XDG_CONFIG_HOME", private.HOME / ".config/x"), ("XDG_RUNTIME_DIR", private.RUNTIME),
                            ("XDG_RUNTIME_DIR", ""), ("DBUS_SESSION_BUS_ADDRESS", f"unix:path={private.RUNTIME}/bus")):
            self.assertTrue(private.problems({**self.env, name: str(value)}), name)

    def test_real_environment_stops_before_the_command_runs(self):
        code = "import os, private; private.session(['echo', 'STARTED'], {**os.environ, 'HOME': str(private.HOME)}).wait()"
        result = subprocess.run([sys.executable, "-c", code], cwd=Path(__file__).parent, capture_output=True, text=True)
        self.assertEqual(result.returncode, private.EXIT_CODE)
        self.assertNotIn("STARTED", result.stdout)

    def test_sandbox_only_writes_where_it_may(self):
        real = [private.RUNTIME, *(private.HOME / folder for folder in private.FOLDERS.values())]
        process = private.session([sys.executable, "-c", ATTEMPT, *map(str, [*real, self.tmp / "home"])], self.env,
                                  stdout=subprocess.PIPE, text=True)
        self.assertEqual(process.communicate()[0].split(), ["refused"] * len(real) + ["worked"])


if __name__ == "__main__":
    unittest.main()
