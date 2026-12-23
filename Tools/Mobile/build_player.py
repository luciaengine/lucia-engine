#!/usr/bin/env python3
"""Compile and package the engine-owned native mobile Player for an editor export."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile


def run(*args, **kwargs):
    print('+', ' '.join(str(arg) for arg in args), flush=True)
    subprocess.run([str(arg) for arg in args], check=True, **kwargs)


def tool_path(name):
    found = shutil.which(name)
    if not found:
        raise RuntimeError(f'Install {name} and make it available on PATH.')
    return found


def latest_directory(parent):
    def version(path):
        return tuple(int(part) for part in re.findall(r'\d+', path.name))
    candidates = [path for path in parent.glob('*') if path.is_dir()]
    if not candidates:
        raise RuntimeError(f'Install the required SDK component under {parent}.')
    return max(candidates, key=version)


def android_sdk(chain):
    configured = chain.get('androidSDK') or os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT')
    if configured: return Path(configured)
    if os.name == 'nt': return Path(os.environ.get('LOCALAPPDATA', Path.home() / 'AppData/Local')) / 'Android/Sdk'
    if sys.platform == 'darwin': return Path.home() / 'Library/Android/sdk'
    return Path.home() / 'Android/Sdk'


def cmake_quote(value):
    text = str(value).replace('\\', '/')
    delimiter = '='
    while ']' + delimiter + ']' in text:
        delimiter += '='
    return '[' + delimiter + '[' + text + ']' + delimiter + ']'


def write_if_changed(path, text):
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


def publish_managed(managed, platform, cache, ndk):
    project = Path(managed['project'])
    runtime = 'android-arm64' if platform == 'Android' else 'ios-arm64'
    output = cache / 'managed-publish'
    output.mkdir(exist_ok=True)
    link_inputs = cache / 'managed-link.cmake'
    shared_library = None
    libraries = []
    framework_names = []
    archive_manifest = output / 'archives.txt'
    system_manifest = output / 'system.txt'
    framework_manifest = output / 'frameworks.txt'
    manifests = (archive_manifest, system_manifest, framework_manifest)
    # Link only inputs from a successful publish for this request.
    for manifest in manifests:
        manifest.unlink(missing_ok=True)
    args = [managed['dotnet'], 'publish', project, '-c', 'Release', '-r', runtime, '-o', output]
    if platform == 'Android':
        sysroot = next((ndk / 'toolchains/llvm/prebuilt').glob('*/sysroot'), None)
        if sysroot is None:
            raise RuntimeError(f'The Android NDK at {ndk} has no LLVM sysroot.')
        llvm = sysroot.parent
        bin_dir = llvm / 'bin'
        compiler = bin_dir / ('aarch64-linux-android28-clang.cmd' if os.name == 'nt' else 'aarch64-linux-android28-clang')
        archiver = bin_dir / ('llvm-ar.exe' if os.name == 'nt' else 'llvm-ar')
        args.extend([f'-p:SysRoot={llvm / "sysroot"}',
                     f'-p:CppCompilerAndLinker={compiler}', f'-p:CppLibCreator={archiver}'])
    else:
        args.append('-p:AppleMinOSVersion=16.3')
    run(*args, cwd=project.parent)
    if platform == 'Android':
        # Keep .NET's unwinder inside the managed library. The Player uses
        # the NDK C++ unwinder and resolves the managed exports at link time.
        published = output / (project.stem + '.so')
        if not published.is_file():
            raise RuntimeError('.NET did not publish the Android ARM64 NativeAOT library.')
        shared_library = output / f'lib{project.stem}.so'
        shutil.copyfile(published, shared_library)
        libraries.append(shared_library)
    else:
        archive = output / (project.stem + '.a')
        if any(not artifact.is_file() for artifact in (archive, *manifests)):
            raise RuntimeError('.NET did not publish the iOS ARM64 NativeAOT library and link manifest.')
        runtime_files = archive_manifest.read_text().splitlines()
        if not runtime_files or any(not Path(path).is_file() for path in runtime_files):
            raise RuntimeError('.NET did not supply the iOS ARM64 NativeAOT runtime inputs.')
        # CMake's C++ linker already selects the platform C++ runtime.
        system_libraries = [name for name in system_manifest.read_text().splitlines() if name != 'stdc++']
        libraries = [archive, *runtime_files, *system_libraries]
        framework_names = framework_manifest.read_text().splitlines()
    text = 'set(GE_MOBILE_MANAGED_LIBRARIES\n' + '\n'.join(cmake_quote(path) for path in libraries) + '\n)\n'
    text += 'set(GE_MOBILE_MANAGED_FRAMEWORKS\n' + '\n'.join(cmake_quote(name) for name in framework_names) + '\n)\n'
    write_if_changed(link_inputs, text)
    return link_inputs, shared_library


def configure(request, cache):
    chain = request['toolchain']
    engine = Path(chain['engineRoot']).resolve()
    vcpkg = engine / 'dependencies/vcpkg'
    # A source checkout may share the toolchain, while each build owns its install tree.
    configured_toolchain = os.environ.get('VCPKG_ROOT')
    if configured_toolchain:
        vcpkg = Path(configured_toolchain)
    if not (vcpkg / 'scripts/buildsystems/vcpkg.cmake').is_file():
        common = subprocess.run(['git', '-C', str(engine), 'rev-parse', '--git-common-dir'], text=True, capture_output=True)
        if common.returncode == 0:
            git_dir = Path(common.stdout.strip())
            if not git_dir.is_absolute(): git_dir = engine / git_dir
            candidate = git_dir.resolve().parent / 'dependencies/vcpkg'
            if (candidate / 'scripts/buildsystems/vcpkg.cmake').is_file(): vcpkg = candidate
    if not (vcpkg / 'scripts/buildsystems/vcpkg.cmake').is_file():
        raise RuntimeError('Initialize the engine vcpkg checkout, or set VCPKG_ROOT to the installed toolchain.')
    native_input = Path(request.get('nativeSourcesPath', ''))
    native_inputs = json.loads(native_input.read_text()) if native_input.is_file() else {}
    native_cmake = cache / 'game-sources.cmake'
    lines = []
    for module in native_inputs.get('modules', []):
        for source in module['sources']:
            lines.append('target_sources(Player PRIVATE ' + cmake_quote(source) + ')')
        lines.append('target_include_directories(Player PRIVATE ' + cmake_quote(module['includeRoot']) + ')')
        for define in module.get('defines', []):
            lines.append('target_compile_definitions(Player PRIVATE ' + cmake_quote(define) + ')')
    write_if_changed(native_cmake, '\n'.join(lines) + '\n')
    args = ['cmake', '-S', engine, '-B', cache, f'-DGE_MOBILE_GAME_SOURCES={native_cmake}',
            f'-DCMAKE_TOOLCHAIN_FILE={vcpkg}/scripts/buildsystems/vcpkg.cmake',
            '-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON', '-DVCPKG_MANIFEST_FEATURES=physics;nav;ui-extras',
            '-DGE_SKIP_VCPKG_VERIFY=ON', '-DBUILD_EDITOR=OFF', '-DBUILD_TESTING=OFF',
            '-DRENDERING_BUILD_TESTS=OFF', '-DENABLE_SCRIPTING=OFF', '-DRENDERING_BUILD_WEBGPU=OFF',
            '-DCMAKE_POSITION_INDEPENDENT_CODE=ON']
    glslc = request.get('hostGlslc')
    if glslc and Path(glslc).is_file():
        args += [f'-DGLSLC_EXECUTABLE={glslc}']
    ndk = None
    if request['platform'] == 'Android':
        sdk = android_sdk(chain)
        ndk = Path(chain['androidNDK']) if chain.get('androidNDK') else latest_directory(sdk / 'ndk')
        revision = re.search(r'Pkg.Revision\s*=\s*(\d+)', (ndk / 'source.properties').read_text())
        if not revision or int(revision[1]) < 29:
            raise RuntimeError('Install Android NDK r29 or later for the engine C++20 runtime.')
        tools = latest_directory(sdk / 'build-tools')
        if int(tools.name.split('.')[0]) < 35:
            raise RuntimeError('Install Android SDK build tools 35 or later for the SDL Java bytecode.')
        platform = latest_directory(sdk / 'platforms')
        if int(re.findall(r'\d+', platform.name)[0]) < 35:
            raise RuntimeError('Install Android SDK platform 35 or later for the SDL activity.')
        os.environ['ANDROID_NDK_HOME'] = str(ndk)
        args += ['-G', 'Ninja', '-DVCPKG_TARGET_TRIPLET=arm64-android',
                 f'-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE={ndk}/build/cmake/android.toolchain.cmake',
                 '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-28', '-DANDROID_STL=c++_shared',
                 f'-DCMAKE_BUILD_TYPE={request["configuration"]}', '-DRENDERING_BUILD_METAL=OFF']
    else:
        args += ['-G', 'Xcode', '-DVCPKG_TARGET_TRIPLET=arm64-ios', f'-DVCPKG_OVERLAY_PORTS={engine}/cmake/ios-ports', '-DCMAKE_SYSTEM_NAME=iOS',
                 '-DCMAKE_OSX_SYSROOT=iphoneos', '-DCMAKE_OSX_ARCHITECTURES=arm64',
                 '-DCMAKE_OSX_DEPLOYMENT_TARGET=16.3', '-DRENDERING_BUILD_VULKAN=OFF', '-DRENDERING_BUILD_METAL=ON',
                 f'-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED={"YES" if chain.get("signingTeam") else "NO"}',
                 f'-DGE_MOBILE_APP_IDENTIFIER={request["applicationIdentifier"]}']
        if chain.get('signingTeam'):
            args += [f'-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM={chain["signingTeam"]}',
                     '-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic']
    managed = native_inputs.get('managed')
    link_inputs, managed_library = publish_managed(managed, request['platform'], cache, ndk) if managed else ('', None)
    args.append(f'-DGE_MOBILE_MANAGED_LINK_INPUTS={link_inputs}')
    run(*args, cwd=engine)
    build = ['cmake', '--build', cache, '--config', request['configuration'], '--target', 'Player', '-j', '12']
    if request['platform'] == 'iOS' and chain.get('signingTeam'):
        build += ['--', '-allowProvisioningUpdates', '-allowProvisioningDeviceRegistration']
        if chain.get('deviceUDID'): build += ['-destination', f'id={chain["deviceUDID"]}']
    run(*build)
    installed = cache / 'vcpkg_installed' / ('arm64-android' if request['platform'] == 'Android' else 'arm64-ios')
    return installed, managed_library


def sdl_java(installed, scratch):
    spdx = json.loads((installed / 'share/sdl3/vcpkg.spdx.json').read_text())
    package = next(item for item in spdx['packages'] if item['name'] == 'libsdl-org/SDL')
    ref = package['downloadLocation'].split('@', 1)[1]
    digest = next(item['checksumValue'] for item in package['checksums'] if item['algorithm'] == 'SHA512')
    archive_name = f'libsdl-org-SDL-{ref}.tar.gz'
    download_root = Path(os.environ.get('VCPKG_DOWNLOADS', Path.home() / '.cache/vcpkg/downloads'))
    archive = download_root / archive_name
    if not archive.is_file():
        archive = scratch / archive_name
        urllib.request.urlretrieve(f'https://github.com/libsdl-org/SDL/archive/{ref}.tar.gz', archive)
    if hashlib.sha512(archive.read_bytes()).hexdigest() != digest:
        raise RuntimeError('SDL Android Java source checksum does not match the installed native library.')
    java = scratch / 'java/org/libsdl/app'
    java.mkdir(parents=True, exist_ok=True)
    marker = '/android-project/app/src/main/java/org/libsdl/app/'
    with tarfile.open(archive) as source:
        for member in source.getmembers():
            if marker in member.name and member.isfile() and member.name.endswith('.java'):
                (java / Path(member.name).name).write_bytes(source.extractfile(member).read())
    shutil.copyfile(installed / 'share/sdl3/copyright', scratch / 'SDL-LICENSE.txt')
    return list(java.glob('*.java'))


def require_android_player_configuration(native, llvm, expected):
    nm = llvm / ('llvm-nm.exe' if os.name == 'nt' else 'llvm-nm')
    prefix = 'lucia_android_player_configuration_'
    symbols = subprocess.run(
        [str(nm), '--dynamic', '--defined-only', '--format=just-symbols', str(native)],
        check=True, capture_output=True, text=True).stdout.splitlines()
    configurations = [symbol.removeprefix(prefix) for symbol in symbols if symbol.startswith(prefix)]
    if configurations != [expected]:
        found = ', '.join(configurations) or 'no configuration marker'
        raise RuntimeError(f'Android Player build configuration mismatch: expected {expected}, found {found}. '
                           f'Rebuild the native Player in {expected} before packaging.')


def resolve_orientation(request, platform):
    raw = (request.get('orientation') or 'Landscape').strip()
    if raw not in ('Landscape', 'Portrait', 'Auto'):
        raise RuntimeError(f'Unsupported screen orientation: {raw}. Choose Landscape, Portrait, or Auto.')
    if platform == 'Android':
        return {'Landscape': 'sensorLandscape', 'Portrait': 'sensorPortrait', 'Auto': 'fullSensor'}[raw]
    return {
        'Landscape': ['UIInterfaceOrientationLandscapeLeft', 'UIInterfaceOrientationLandscapeRight'],
        'Portrait': ['UIInterfaceOrientationPortrait', 'UIInterfaceOrientationPortraitUpsideDown'],
        'Auto': ['UIInterfaceOrientationPortrait', 'UIInterfaceOrientationLandscapeLeft',
                 'UIInterfaceOrientationLandscapeRight', 'UIInterfaceOrientationPortraitUpsideDown'],
    }[raw]


def resolve_version_code(request):
    raw = str(request.get('versionCode', '1') or '1').strip()
    if not re.fullmatch(r'\d+', raw) or int(raw) < 1:
        raise RuntimeError('Build number (versionCode) must be a positive integer.')
    return int(raw)


def resolve_android_signing(chain):
    keystore_str = (chain.get('androidKeystore') or '').strip()
    if keystore_str:
        keystore = Path(keystore_str)
        if not keystore.is_file():
            raise RuntimeError(f'Android release keystore not found: {keystore}')
        alias = (chain.get('androidKeystoreAlias') or '').strip()
        if not alias:
            raise RuntimeError('Set Keystore alias when using an Android release keystore.')
        store_pass = os.environ.get('GE_ANDROID_KEYSTORE_PASS', '')
        if not store_pass:
            raise RuntimeError('Set GE_ANDROID_KEYSTORE_PASS in the environment to sign with an Android release keystore.')
        key_pass = os.environ.get('GE_ANDROID_KEY_PASS') or store_pass
        return keystore, alias, store_pass, key_pass
    key = Path.home() / '.android/debug.keystore'
    key.parent.mkdir(parents=True, exist_ok=True)
    if not key.exists():
        run(tool_path('keytool'), '-genkeypair', '-keystore', key, '-storepass', 'android', '-keypass', 'android',
            '-alias', 'androiddebugkey', '-keyalg', 'RSA', '-validity', '3650', '-dname', 'CN=Android Debug')
    return key, 'androiddebugkey', 'android', 'android'


def locate_bundletool(sdk):
    env_jar = (os.environ.get('GE_BUNDLETOOL_JAR') or '').strip()
    if env_jar and Path(env_jar).is_file():
        return [tool_path('java'), '-jar', env_jar]
    found = shutil.which('bundletool')
    if found:
        return [found]
    candidate = sdk / 'bundletool/bundletool.jar'
    if candidate.is_file():
        return [tool_path('java'), '-jar', str(candidate)]
    raise RuntimeError('Install bundletool on PATH or set GE_BUNDLETOOL_JAR to build an Android App Bundle (.aab).')


def write_android_payload_entries(archive, request, cache, ndk, scratch, native, managed_library, dex, is_aab=False):
    archive.write(dex / 'classes.dex', 'dex/classes.dex' if is_aab else 'classes.dex')
    archive.write(native, 'lib/arm64-v8a/libmain.so')
    if managed_library is not None:
        archive.write(managed_library, f'lib/arm64-v8a/{managed_library.name}')
    cpp = next((ndk / 'toolchains/llvm/prebuilt').glob('*/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so'))
    archive.write(cpp, 'lib/arm64-v8a/libc++_shared.so')
    content = Path(request['contentRoot'])
    legacy_programs = sorted((cache / 'Shaders/CBTLegacy').glob('cbt_kernels_legacy_*.comp.spv'))
    if not legacy_programs:
        raise RuntimeError('Android Player build is missing the legacy Vulkan terrain shaders.')
    packaged_legacy_paths = {f'Assets/Shaders/CBT/{program.name}' for program in legacy_programs}
    for source in sorted(content.rglob('*')):
        relative = source.relative_to(content).as_posix()
        if source.is_file() and relative not in packaged_legacy_paths:
            archive.write(source, 'assets/game/' + relative)
    for program in legacy_programs:
        archive.write(program, f'assets/game/Assets/Shaders/CBT/{program.name}')
    archive.write(scratch / 'SDL-LICENSE.txt', 'assets/game/ThirdParty/SDL-LICENSE.txt')
    for source in (Path(__file__).parent / 'Demo').iterdir():
        if source.is_file():
            archive.write(source, 'assets/game/PlayerDemo/' + source.name)


def android_package(request, cache, installed, scratch, identifier, name, managed_library):
    chain = request['toolchain']
    package_format = (request.get('packageFormat') or 'apk').strip().lower()
    if package_format not in ('apk', 'aab'):
        raise RuntimeError(f'Unsupported Android package format: {package_format}. Choose apk or aab.')
    sdk = android_sdk(chain)
    ndk = Path(chain['androidNDK']) if chain.get('androidNDK') else latest_directory(sdk / 'ndk')
    llvm = latest_directory(ndk / 'toolchains/llvm/prebuilt') / 'bin'
    native = scratch / 'libmain.so'
    shutil.copyfile(cache / 'mobile/libmain.so', native)
    require_android_player_configuration(native, llvm, request['configuration'])
    tools = latest_directory(sdk / 'build-tools')
    platform = latest_directory(sdk / 'platforms')
    android_jar = platform / 'android.jar'
    java = sdl_java(installed, scratch)
    java.append(Path(__file__).parent / 'Android/PlayerActivity.java')
    resources = []
    icon_attribute = ''
    icon = Path(request.get('iconsRoot', '')) / 'Android/AppIcon192.png'
    if icon.is_file():
        icon_dir = scratch / 'res/mipmap-xxxhdpi'
        icon_dir.mkdir(parents=True)
        shutil.copyfile(icon, icon_dir / 'icon.png')
        resource_zip = scratch / 'resources.zip'
        run(tools / ('aapt2.exe' if os.name == 'nt' else 'aapt2'), 'compile', '--dir', scratch / 'res', '-o', resource_zip)
        resources = [resource_zip]
        icon_attribute = 'android:icon="@mipmap/icon"'
    version_code = resolve_version_code(request)
    orientation = resolve_orientation(request, 'Android')
    manifest = scratch / 'AndroidManifest.xml'
    from xml.sax.saxutils import escape
    manifest.write_text(f'''<manifest xmlns:android="http://schemas.android.com/apk/res/android"
        package="{identifier}" android:versionCode="{version_code}" android:versionName="{escape(request['version'], {'"': '&quot;'})}">
        <uses-sdk android:minSdkVersion="28" android:targetSdkVersion="35"/>
        <uses-feature android:name="android.hardware.vulkan.level" android:required="true" android:version="1"/>
        <uses-permission android:name="android.permission.INTERNET"/>
        <uses-permission android:name="android.permission.VIBRATE"/>
        <application android:label="{escape(json.loads(Path(request['gameConfigPath']).read_text()).get('gameName', name), {'"': '&quot;'})}" android:hasCode="true" android:debuggable="{str(request['configuration'] != 'Release').lower()}" android:extractNativeLibs="true" {icon_attribute}>
        <activity android:name="com.luciaengine.player.PlayerActivity" android:exported="true"
          android:configChanges="keyboard|keyboardHidden|orientation|screenSize|screenLayout|uiMode"
          android:screenOrientation="{orientation}">
          <intent-filter><action android:name="android.intent.action.MAIN"/><category android:name="android.intent.category.LAUNCHER"/></intent-filter>
        </activity></application></manifest>''')
    classes, dex = scratch / 'classes', scratch / 'dex'
    classes.mkdir(); dex.mkdir()
    run(tool_path('javac'), '--release', '8', '-classpath', android_jar, '-d', classes, *java)
    run(tool_path('java'), '-cp', tools / 'lib/d8.jar', 'com.android.tools.r8.D8', '--min-api', '28', '--lib', android_jar, '--output', dex, *classes.rglob('*.class'))
    run(llvm / ('llvm-strip.exe' if os.name == 'nt' else 'llvm-strip'), '--strip-debug', native)
    keystore, key_alias, store_pass, key_pass = resolve_android_signing(chain)
    aapt2 = tools / ('aapt2.exe' if os.name == 'nt' else 'aapt2')
    if package_format == 'aab':
        proto_apk = scratch / 'proto.apk'
        run(aapt2, 'link', '--proto-format', '-o', proto_apk, '-I', android_jar, '--manifest', manifest, *resources)
        base_zip = scratch / 'base.zip'
        with zipfile.ZipFile(proto_apk, 'r') as proto, zipfile.ZipFile(base_zip, 'w', compression=zipfile.ZIP_DEFLATED) as base:
            for item in proto.infolist():
                data = proto.read(item.filename)
                if item.filename == 'AndroidManifest.xml':
                    base.writestr('manifest/AndroidManifest.xml', data)
                else:
                    base.writestr(item.filename, data)
            write_android_payload_entries(base, request, cache, ndk, scratch, native, managed_library, dex, is_aab=True)
        artifact = Path(request['outputDirectory']) / f'{name}.aab'
        if artifact.exists():
            artifact.unlink()
        run(*locate_bundletool(sdk), 'build-bundle', f'--modules={base_zip}', f'--output={artifact}')
        run(tool_path('jarsigner'), '-sigalg', 'SHA256withRSA', '-digestalg', 'SHA-256',
            '-keystore', keystore, '-storepass', store_pass, '-keypass', key_pass, artifact, key_alias)
        return artifact
    unsigned = scratch / 'unsigned.apk'
    run(aapt2, 'link', '-o', unsigned, '-I', android_jar, '--manifest', manifest, *resources)
    with zipfile.ZipFile(unsigned, 'a', compression=zipfile.ZIP_DEFLATED) as apk:
        write_android_payload_entries(apk, request, cache, ndk, scratch, native, managed_library, dex)
    aligned = scratch / 'aligned.apk'
    run(tools / ('zipalign.exe' if os.name == 'nt' else 'zipalign'), '-f', '4', unsigned, aligned)
    artifact = Path(request['outputDirectory']) / f'{name}.apk'
    run(tool_path('java'), '-jar', tools / 'lib/apksigner.jar', 'sign',
        '--ks', keystore, '--ks-key-alias', key_alias,
        '--ks-pass', f'pass:{store_pass}', '--key-pass', f'pass:{key_pass}',
        '--out', artifact, aligned)
    run(tool_path('java'), '-jar', tools / 'lib/apksigner.jar', 'verify', '--verbose', artifact)
    return artifact


def write_ipa_archive(app_dir, ipa_path):
    with zipfile.ZipFile(ipa_path, 'w', compression=zipfile.ZIP_DEFLATED) as ipa:
        for root, dirs, files in os.walk(app_dir, followlinks=False):
            root_path = Path(root)
            for entry_name in sorted(dirs + files):
                entry = root_path / entry_name
                arcname = f'Payload/{app_dir.name}/{entry.relative_to(app_dir).as_posix()}'
                st = os.lstat(entry)
                if stat.S_ISLNK(st.st_mode):
                    info = zipfile.ZipInfo(arcname)
                    info.create_system = 3
                    info.external_attr = (stat.S_IFLNK | 0o777) << 16
                    ipa.writestr(info, os.readlink(entry))
                elif stat.S_ISREG(st.st_mode):
                    info = zipfile.ZipInfo(arcname)
                    info.create_system = 3
                    info.compress_type = zipfile.ZIP_DEFLATED
                    info.external_attr = (st.st_mode & 0xFFFF) << 16
                    ipa.writestr(info, entry.read_bytes())


def ios_package(request, cache, scratch, identifier, name):
    package_format = (request.get('packageFormat') or 'app').strip().lower()
    if package_format not in ('app', 'ipa'):
        raise RuntimeError(f'Unsupported iOS package format: {package_format}. Choose app or ipa.')
    candidates = [cache / 'bin' / request['configuration'] / 'Player.app']
    candidates = [candidate for candidate in candidates if candidate.is_dir()]
    if not candidates:
        raise RuntimeError('The native iOS Player build did not produce Player.app.')
    app = scratch / f'{name}.app'
    shutil.copytree(candidates[0], app, symlinks=True)
    content = Path(request['contentRoot'])
    shutil.copytree(content, app, dirs_exist_ok=True)
    shutil.copytree(Path(__file__).parent / 'Demo', app / 'PlayerDemo', dirs_exist_ok=True)
    info_path = app / 'Info.plist'
    info = plistlib.loads(info_path.read_bytes())
    run('xcrun', 'strip', '-S', app / info['CFBundleExecutable'])
    info.update(CFBundleIdentifier=identifier, CFBundleName=name, CFBundleDisplayName=json.loads(Path(request['gameConfigPath']).read_text()).get('gameName', name),
                CFBundleShortVersionString=request['version'], CFBundleVersion=str(resolve_version_code(request)),
                UILaunchScreen={}, UIRequiresFullScreen=True,
                UISupportedInterfaceOrientations=resolve_orientation(request, 'iOS'))
    icons = Path(request.get('iconsRoot', '')) / 'iOS'
    if icons.is_dir():
        for icon in icons.glob('*.png'): shutil.copyfile(icon, app / icon.name)
        info['CFBundleIcons'] = {'CFBundlePrimaryIcon': {'CFBundleIconFiles': ['AppIcon120', 'AppIcon180']}}
        info['CFBundleIcons~ipad'] = {'CFBundlePrimaryIcon': {'CFBundleIconFiles': ['AppIcon152', 'AppIcon167']}}
    info_path.write_bytes(plistlib.dumps(info))
    team = request['toolchain'].get('signingTeam')
    if team:
        details = subprocess.run(['codesign', '-d', '--verbose=4', str(candidates[0])], capture_output=True, text=True, check=True)
        identity = next(line.split('=', 1)[1] for line in details.stderr.splitlines() if line.startswith('Authority='))
        extracted = subprocess.run(['codesign', '-d', '--entitlements', '-', '--xml', str(candidates[0])], capture_output=True, check=True)
        data = extracted.stdout
        start, end = data.find(b'<?xml'), data.find(b'</plist>')
        if start < 0 or end < 0: raise RuntimeError('Could not extract development signing entitlements from the native Player.')
        entitlements = scratch / 'entitlements.plist'
        entitlements.write_bytes(data[start:end + len(b'</plist>')])
        run('codesign', '--force', '--sign', identity, '--entitlements', entitlements, '--generate-entitlement-der', app)
        run('codesign', '--verify', '--deep', '--strict', app)
    if package_format == 'ipa':
        artifact = Path(request['outputDirectory']) / f'{name}.ipa'
        if artifact.exists():
            artifact.unlink()
        write_ipa_archive(app, artifact)
        return artifact
    artifact = Path(request['outputDirectory']) / app.name
    if artifact.exists():
        shutil.rmtree(artifact)
    shutil.move(app, artifact)
    return artifact


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--request', type=Path, required=True)
    args = parser.parse_args()
    request = json.loads(args.request.read_text())
    if request['schemaVersion'] != 1 or request['platform'] not in ('Android', 'iOS'):
        raise RuntimeError('Unsupported mobile build request.')
    output = Path(request['outputDirectory']).resolve()
    project = Path(request['projectRoot']).resolve()
    config = json.loads(Path(request['gameConfigPath']).read_text())
    name = request['artifactName']
    if not name or name.startswith('.') or Path(name).name != name:
        raise RuntimeError('Invalid mobile artifact name.')
    identifier = request.get('applicationIdentifier') or 'com.luciaengine.game.g' + hashlib.sha256(str(project).encode()).hexdigest()[:12]
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+', identifier):
        raise RuntimeError('Application identifier must use reverse-domain segments starting with a letter.')
    request['applicationIdentifier'] = identifier
    cache_inputs = {key: request['toolchain'].get(key, '') for key in ('engineRoot', 'androidSDK', 'androidNDK', 'signingTeam')}
    cache_inputs['projectRoot'] = str(project)
    if request['platform'] == 'Android' and not cache_inputs['androidNDK']:
        sdk = android_sdk(request['toolchain'])
        request['toolchain']['androidNDK'] = cache_inputs['androidNDK'] = str(latest_directory(sdk / 'ndk'))
    engine_key = hashlib.sha256(json.dumps(cache_inputs, sort_keys=True).encode()).hexdigest()[:12]
    cache = Path(request['buildCache']) / engine_key / request['platform'] / request['configuration']
    cache.mkdir(parents=True, exist_ok=True)
    installed, managed_library = configure(request, cache)
    with tempfile.TemporaryDirectory(prefix='.mobile-package-', dir=output) as temporary:
        scratch = Path(temporary)
        if request['platform'] == 'Android':
            artifact = android_package(request, cache, installed, scratch, identifier, name, managed_library)
        else:
            artifact = ios_package(request, cache, scratch, identifier, name)
    result = {key: request[key] for key in ('requestId', 'platform', 'configuration')}
    result['artifact'] = str(artifact.relative_to(output))
    Path(request['resultPath']).write_text(json.dumps(result, indent=2))
    print(f'Built {artifact}', flush=True)


if __name__ == '__main__':
    main()
