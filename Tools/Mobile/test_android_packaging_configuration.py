import os
import plistlib
import stat
import subprocess
import tempfile
import unittest
import zipfile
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

    def test_resolve_orientation_mappings_and_validation(self):
        self.assertEqual(build_player.resolve_orientation({}, 'Android'), 'sensorLandscape')
        self.assertEqual(build_player.resolve_orientation({'orientation': 'Portrait'}, 'Android'), 'sensorPortrait')
        self.assertEqual(build_player.resolve_orientation({'orientation': 'Auto'}, 'Android'), 'fullSensor')
        self.assertEqual(
            build_player.resolve_orientation({'orientation': 'Portrait'}, 'iOS'),
            ['UIInterfaceOrientationPortrait', 'UIInterfaceOrientationPortraitUpsideDown'])
        self.assertEqual(len(build_player.resolve_orientation({'orientation': 'Auto'}, 'iOS')), 4)
        with self.assertRaisesRegex(RuntimeError, 'Unsupported screen orientation'):
            build_player.resolve_orientation({'orientation': 'Diagonal'}, 'Android')

    def test_resolve_version_code_validation(self):
        self.assertEqual(build_player.resolve_version_code({}), 1)
        self.assertEqual(build_player.resolve_version_code({'versionCode': '42'}), 42)
        with self.assertRaisesRegex(RuntimeError, 'positive integer'):
            build_player.resolve_version_code({'versionCode': '0'})
        with self.assertRaisesRegex(RuntimeError, 'positive integer'):
            build_player.resolve_version_code({'versionCode': 'abc'})

    def test_resolve_android_signing_release_and_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            keystore = Path(directory) / 'release.jks'
            with self.assertRaisesRegex(RuntimeError, 'not found'):
                build_player.resolve_android_signing({'androidKeystore': str(keystore)})
            keystore.write_bytes(b'ks')
            with self.assertRaisesRegex(RuntimeError, 'Keystore alias'):
                build_player.resolve_android_signing({'androidKeystore': str(keystore)})
            with patch.dict(os.environ, {}, clear=True):
                with self.assertRaisesRegex(RuntimeError, 'GE_ANDROID_KEYSTORE_PASS'):
                    build_player.resolve_android_signing(
                        {'androidKeystore': str(keystore), 'androidKeystoreAlias': 'rel'})
            with patch.dict(os.environ, {'GE_ANDROID_KEYSTORE_PASS': 'storepw', 'GE_ANDROID_KEY_PASS': 'keypw'}, clear=True):
                resolved = build_player.resolve_android_signing(
                    {'androidKeystore': str(keystore), 'androidKeystoreAlias': 'rel'})
                self.assertEqual(resolved, (keystore, 'rel', 'storepw', 'keypw'))

    def _prepare_android_fixture(self, root):
        cache = root / 'Release'
        (cache / 'mobile').mkdir(parents=True)
        (cache / 'mobile/libmain.so').write_bytes(b'native-so')
        (cache / 'Shaders/CBTLegacy').mkdir(parents=True)
        (cache / 'Shaders/CBTLegacy/cbt_kernels_legacy_0.comp.spv').write_bytes(b'spv')
        content = root / 'content'
        (content / 'Assets/Shaders/CBT').mkdir(parents=True)
        (content / 'Assets/Shaders/CBT/cbt_kernels_legacy_0.comp.spv').write_bytes(b'stale')
        (content / 'game.config').write_text('{"gameName":"My Game"}')
        ndk = root / 'ndk'
        cpp = ndk / 'toolchains/llvm/prebuilt/host/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so'
        cpp.parent.mkdir(parents=True)
        cpp.write_bytes(b'cpp-so')
        keystore = root / 'release.jks'
        keystore.write_bytes(b'ks')
        out = root / 'out'
        out.mkdir()
        scratch = root / 'scratch'
        scratch.mkdir()
        (scratch / 'SDL-LICENSE.txt').write_text('zlib')
        return cache, content, ndk, keystore, out, scratch

    def test_android_package_apk_uses_api35_orientation_and_release_signing(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache, content, ndk, keystore, out, scratch = self._prepare_android_fixture(root)
            calls = []

            def fake_run(*args, **kwargs):
                calls.append([str(a) for a in args])
                if 'd8.jar' in str(args):
                    (scratch / 'dex/classes.dex').write_bytes(b'dex')
                elif len(args) > 2 and args[1] == 'link':
                    Path(args[args.index('-o') + 1]).write_bytes(b'')
                    with zipfile.ZipFile(args[args.index('-o') + 1], 'w') as zf:
                        zf.writestr('AndroidManifest.xml', b'xml')
                elif 'zipalign' in str(args[0]):
                    Path(args[-1]).write_bytes(b'aligned')
                elif 'apksigner.jar' in str(args) and 'sign' in args:
                    Path(args[args.index('--out') + 1]).write_bytes(b'signed-apk')

            request = {
                'configuration': 'Release',
                'packageFormat': 'apk',
                'orientation': 'Portrait',
                'version': '2.3',
                'versionCode': '12',
                'contentRoot': str(content),
                'gameConfigPath': str(content / 'game.config'),
                'outputDirectory': str(out),
                'toolchain': {
                    'androidNDK': str(ndk),
                    'androidKeystore': str(keystore),
                    'androidKeystoreAlias': 'release-alias',
                },
            }
            with (patch.dict(os.environ, {'GE_ANDROID_KEYSTORE_PASS': 'sp', 'GE_ANDROID_KEY_PASS': 'kp'}),
                  patch.object(build_player, 'latest_directory', return_value=root),
                  patch.object(build_player, 'require_android_player_configuration'),
                  patch.object(build_player, 'sdl_java', return_value=[]),
                  patch.object(build_player, 'tool_path', side_effect=lambda name: name),
                  patch.object(build_player, 'run', side_effect=fake_run)):
                artifact = build_player.android_package(request, cache, None, scratch, 'org.example.app', 'Test', None)
            self.assertEqual(artifact, out / 'Test.apk')
            manifest_text = (scratch / 'AndroidManifest.xml').read_text()
            self.assertIn('android:targetSdkVersion="35"', manifest_text)
            self.assertIn('android:versionCode="12"', manifest_text)
            self.assertIn('android:screenOrientation="sensorPortrait"', manifest_text)
            sign_cmd = next(cmd for cmd in calls if 'apksigner.jar' in ' '.join(cmd) and 'sign' in cmd)
            self.assertIn('--ks-key-alias', sign_cmd)
            self.assertIn('release-alias', sign_cmd)
            self.assertIn('pass:sp', sign_cmd)
            self.assertIn('pass:kp', sign_cmd)

    def test_android_package_aab_builds_and_signs_bundle(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache, content, ndk, keystore, out, scratch = self._prepare_android_fixture(root)
            calls = []
            captured_base_entries = {}

            def fake_run(*args, **kwargs):
                cmd = [str(a) for a in args]
                calls.append(cmd)
                if 'd8.jar' in ' '.join(cmd):
                    (scratch / 'dex/classes.dex').write_bytes(b'dex')
                elif len(cmd) > 2 and cmd[1] == 'link':
                    out_path = Path(cmd[cmd.index('-o') + 1])
                    with zipfile.ZipFile(out_path, 'w') as zf:
                        zf.writestr('AndroidManifest.xml', b'proto-manifest')
                        zf.writestr('resources.pb', b'proto-res')
                elif 'build-bundle' in cmd:
                    module_arg = next(a for a in cmd if a.startswith('--modules='))
                    base_zip = Path(module_arg.split('=', 1)[1])
                    with zipfile.ZipFile(base_zip, 'r') as zf:
                        captured_base_entries.update({name: zf.read(name) for name in zf.namelist()})
                    out_arg = next(a for a in cmd if a.startswith('--output='))
                    Path(out_arg.split('=', 1)[1]).write_bytes(b'aab-bytes')

            request = {
                'configuration': 'Release',
                'packageFormat': 'aab',
                'orientation': 'Auto',
                'version': '2.3',
                'versionCode': '15',
                'contentRoot': str(content),
                'gameConfigPath': str(content / 'game.config'),
                'outputDirectory': str(out),
                'toolchain': {
                    'androidNDK': str(ndk),
                    'androidKeystore': str(keystore),
                    'androidKeystoreAlias': 'play-key',
                },
            }
            with (patch.dict(os.environ, {'GE_ANDROID_KEYSTORE_PASS': 'sp'}),
                  patch.object(build_player, 'latest_directory', return_value=root),
                  patch.object(build_player, 'require_android_player_configuration'),
                  patch.object(build_player, 'sdl_java', return_value=[]),
                  patch.object(build_player, 'locate_bundletool', return_value=['bundletool']),
                  patch.object(build_player, 'tool_path', side_effect=lambda name: name),
                  patch.object(build_player, 'run', side_effect=fake_run)):
                artifact = build_player.android_package(request, cache, None, scratch, 'org.example.app', 'Test', None)
            self.assertEqual(artifact, out / 'Test.aab')
            link_cmd = next(cmd for cmd in calls if len(cmd) > 2 and cmd[1] == 'link')
            self.assertIn('--proto-format', link_cmd)
            self.assertIn('manifest/AndroidManifest.xml', captured_base_entries)
            self.assertIn('dex/classes.dex', captured_base_entries)
            self.assertIn('lib/arm64-v8a/libmain.so', captured_base_entries)
            self.assertEqual(
                captured_base_entries['assets/game/Assets/Shaders/CBT/cbt_kernels_legacy_0.comp.spv'], b'spv')
            jarsign_cmd = next(cmd for cmd in calls if cmd[0] == 'jarsigner')
            self.assertIn('play-key', jarsign_cmd)

    def test_ios_package_ipa_sets_metadata_and_payload_layout(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / 'Release'
            app_src = cache / 'bin/Release/Player.app'
            app_src.mkdir(parents=True)
            exe = app_src / 'Player'
            exe.write_bytes(b'macho')
            exe.chmod(0o755)
            (app_src / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'Player'}))
            content = root / 'content'
            content.mkdir()
            (content / 'game.config').write_text('{"gameName":"My Game"}')
            out = root / 'out'
            out.mkdir()
            scratch = root / 'scratch'
            scratch.mkdir()
            request = {
                'configuration': 'Release',
                'packageFormat': 'ipa',
                'orientation': 'Auto',
                'version': '3.1',
                'versionCode': '99',
                'contentRoot': str(content),
                'gameConfigPath': str(content / 'game.config'),
                'outputDirectory': str(out),
                'toolchain': {},
            }
            with patch.object(build_player, 'run'):
                artifact = build_player.ios_package(request, cache, scratch, 'org.example.ios', 'Test')
            self.assertEqual(artifact, out / 'Test.ipa')
            with zipfile.ZipFile(artifact, 'r') as ipa:
                info = plistlib.loads(ipa.read('Payload/Test.app/Info.plist'))
                self.assertEqual(info['CFBundleVersion'], '99')
                self.assertEqual(len(info['UISupportedInterfaceOrientations']), 4)
                exe_info = ipa.getinfo('Payload/Test.app/Player')
                self.assertTrue((exe_info.external_attr >> 16) & stat.S_IXUSR)


if __name__ == '__main__':
    unittest.main()
