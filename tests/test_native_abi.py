"""Reject stale native libraries before exposing any array-based API."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

from melee_sim import _native


class NativeAbiTest(unittest.TestCase):
    def tearDown(self):
        _native.library.cache_clear()

    def test_current_library_reports_matching_abi(self):
        self.assertEqual(_native.library().msl_abi_version(), _native.ABI_VERSION)

    def test_stale_libraries_fail_before_environment_calls(self):
        sources = {
            'legacy': 'int legacy_library(void) { return 0; }',
            'wrong_version': 'unsigned msl_abi_version(void) { return 999; }',
        }
        with tempfile.TemporaryDirectory() as folder:
            for name, source in sources.items():
                library = Path(folder) / (name + '.so')
                subprocess.run(['cc', '-shared', '-fPIC', '-x', 'c', '-', '-o', str(library)],
                               input=source, text=True, check=True, capture_output=True)
                with self.subTest(library=name), \
                     mock.patch.dict(os.environ, MSL_CORE_LIBRARY=str(library)):
                    _native.library.cache_clear()
                    with self.assertRaisesRegex(_native.NativeError, 'ABI .*expected') as raised:
                        _native.library()
                    self.assertIn(str(library), str(raised.exception))
                    self.assertIn('Rebuild', str(raised.exception))


if __name__ == '__main__':
    unittest.main()
