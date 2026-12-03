import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import build_player


class AndroidPlayerPackagingConfigurationTest(unittest.TestCase):
    def package_release(self, symbols):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / 'Release'
            (cache / 'mobile').mkdir(parents=True)
            (cache / 'CMakeCache.txt').write_text('CMAKE_BUILD_TYPE:STRING=Release\n')
            (cache / 'mobile/libmain.so').write_bytes(b'native player')
            scratch = root / 'package'
            scratch.mkdir()
            request = {'configuration': 'Release', 'toolchain': {'androidNDK': str(root)}}
            result = subprocess.CompletedProcess([], 0, stdout=symbols)
            with (patch.object(build_player, 'latest_directory', return_value=root),
                  patch.object(build_player.subprocess, 'run', return_value=result),
                  patch.object(build_player, 'sdl_java', side_effect=LookupError('native configuration accepted'))):
                build_player.android_package(request, cache, None, scratch, 'org.example.test', 'Test',
                                            managed_library=None)

    def test_rejects_debugfast_binary_in_release_cache(self):
        with self.assertRaisesRegex(RuntimeError, 'expected Release, found DebugFast'):
            self.package_release('lucia_android_player_configuration_DebugFast\n')

    def test_rejects_unmarked_binary(self):
        with self.assertRaisesRegex(RuntimeError, 'expected Release, found no configuration marker'):
            self.package_release('SDL_main\n')

    def test_accepts_release_binary(self):
        with self.assertRaisesRegex(LookupError, 'native configuration accepted'):
            self.package_release('SDL_main\nlucia_android_player_configuration_Release\n')


if __name__ == '__main__':
    unittest.main()
