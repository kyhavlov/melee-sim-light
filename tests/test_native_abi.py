"""Reject stale native libraries before exposing any array-based API."""

import os
import platform
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from melee_sim import EnvBatch, _native


class NativeAbiTest(unittest.TestCase):
    def tearDown(self):
        _native.library.cache_clear()

    def test_current_library_reports_matching_abi(self):
        self.assertEqual(_native.library().msl_abi_version(), _native.ABI_VERSION)

    @unittest.skipUnless(sys.platform == 'linux' and platform.machine() == 'x86_64',
                         'requires the x86-64 SysV ABI')
    def test_shared_calls_preserve_caller_registers(self):
        root = Path(__file__).resolve().parents[1]
        library = _native.library()._name
        with tempfile.TemporaryDirectory() as folder:
            client = Path(folder) / 'shared-entry'
            subprocess.run(['cc', '-O2', '-I', root / 'src',
                            root / 'tests/melee_core/shared_entry.c', library, '-o', client],
                           check=True)
            subprocess.run([client, os.environ.get('MSL_DATA_DIR', 'data')], check=True)

    def test_wheel_uses_best_supported_library(self):
        with tempfile.TemporaryDirectory() as folder, \
             mock.patch.object(_native, '__file__', str(Path(folder) / '_native.py')), \
             mock.patch.dict(os.environ, MSL_CORE_LIBRARY=''), \
             mock.patch.object(_native.ctypes, 'CDLL') as load:
            bundled = Path(folder) / 'libmelee_core.so'
            bundled.touch()
            self.assertEqual(_native._library_path(), bundled)
            load.assert_not_called()
            (Path(folder) / 'libmsl_cpu.so').touch()
            for level, suffix in ((1, ''), (3, '_v3'), (4, '_v4')):
                load.return_value.msl_cpu_level.return_value = level
                self.assertEqual(_native._library_path().name, f'libmelee_core{suffix}.so')
            load.return_value.msl_cpu_level.return_value = 0
            with self.assertRaisesRegex(_native.NativeError, 'FMA'):
                _native._library_path()
            with mock.patch.dict(os.environ, MSL_CORE_LIBRARY=str(bundled)):
                self.assertEqual(_native._library_path(), bundled)

    @unittest.skipUnless(sys.platform == 'linux' and shutil.which('objcopy'),
                         'requires ELF and binutils')
    def test_restore_rejects_another_build_with_the_same_image_size(self):
        with tempfile.TemporaryDirectory() as folder:
            library = Path(folder) / 'other.so'
            note = Path(folder) / 'id'
            state = Path(folder) / 'state'
            shutil.copyfile(_native.library()._name, library)
            section = f'.note.gnu.build-id={note}'
            subprocess.run(['objcopy', '--dump-section', section, library], check=True)
            if not note.exists():
                self.skipTest('no GNU build ID')
            data = bytearray(note.read_bytes())
            data[-1] ^= 1
            note.write_bytes(data)
            subprocess.run(['objcopy', '--update-section', section, library], check=True)

            # Use a separate process so each test loads just one simulator.
            subprocess.run([sys.executable, '-c', """
import sys
from pathlib import Path
from melee_sim import EnvBatch
with EnvBatch(1) as env:
    env.reset_all()
    Path(sys.argv[1]).write_bytes(env.save(0))
""", state], env=dict(os.environ, MSL_CORE_LIBRARY=str(library)), check=True)
            with EnvBatch(1) as env:
                env.reset_all()
                with self.assertRaisesRegex(_native.NativeError, 'incompatible'):
                    env.restore(0, state.read_bytes())
                env.step()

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
