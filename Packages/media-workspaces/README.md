# Media Workspaces

Editroom and Compositor open as dockable Lucia Editor panels on Apple Silicon with macOS 15 or later.
The Apple Silicon Editor build bundles both native hosts by default. Both
packages are enabled in new projects. Choose **Editroom** or **Compositor**
from the Window menu. Compositor’s Camera Raw highlight recovery uses a system
feature available on macOS 26 or later.

When configuring with `VCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON`, add
`editor-workspaces` to `VCPKG_MANIFEST_FEATURES` to bundle the hosts.

The vcpkg ports pin [Editroom](https://github.com/robbietilton/Editroom) and
[Compositor](https://github.com/robbietilton/Compositor). The native bundles
carry their licenses. Editroom uses the manifest's FFmpeg executable for
media that AVFoundation cannot read.

## Editroom on macOS

Open **Window > Editroom**. Use **+** beside the project tabs to start another project,
or choose **File > Open** to bring an existing project into the workspace. The
**File**, **Edit**, **Clip**, **Mark**, **View**, and **Tabs** menus operate on the
current project. The **Export** button and the Settings gear are in the same toolbar.

Enable Final Cut Pro XML export in **Settings > General**. To connect an AI app,
open **Settings > Magic** and enable **Let AI apps edit in Editroom**. Connected
apps can edit the current project while the workspace is visible. The **Updates**
tab shows the bundled Editroom version and links to the upstream release notes.
Editroom updates ship with Lucia Editor.

## Portable desktop hosts

Windows and Linux builds can stage media hosts from a prepared directory. Set
`GE_MEDIA_WORKSPACE_HOST_ROOT` to the absolute path of that directory when
configuring Lucia. Each workspace has its own folder named `Compositor` or
`Editroom`. **Compositor** and **Editroom** are enabled by default. Open either panel from
the Window menu. You can disable them independently in the project's Package
Manager and reopen the project. Existing opt-outs are preserved.

### Compositor

The portable Compositor hosts use the native Windows and Linux ports of
Compositor. They open `.comp` projects and use the ports' editing and export
tools. Choose **Live Texture > Paint Project PNG** to open a texture from the
project's Assets folder. Painting updates the scene from memory as each
composite is ready. Use Compositor's export action to write the image.
**Stop Live Preview** restores the source texture in the scene.

For Linux x64, install the CompositorLX build dependencies and `patchelf`, then
use the pinned host builder. It stages the linked imaging libraries in a private
runtime folder and records their package versions and notices on Debian. Use a
Debian build environment for release artifacts. The host uses the system Qt and
Poppler Qt runtimes and an X11 or XWayland session.

```sh
bash Packages/media-workspaces/Hosts/compositor-linux/build.sh \
  /absolute/path/to/new-build-scratch /absolute/path/to/media-hosts
```

For Windows x64, prepare the dependencies in the pinned CompositorWindows
checkout using its build guide. Extract the matching portable release to a
separate directory for its runtime and notices. Run the Lucia host builder with
`-Source`, `-Build`, `-HostRoot`, and `-RuntimeDirectory` pointing to those
directories. The pinned Git revision is recorded in the script.

### Editroom

The portable Editroom host opens version 1 `.room` and `.cutplay` project files.
It imports video and audio, adds media to the timeline, splits and trims linked
clips, renders a playback preview, and exports H.264 MP4 with audio. It
preserves effect data in opened projects and reports unsupported effects
when previewing or exporting.

Build the host with Qt 6 Widgets, Multimedia, and Multimedia Widgets. On
Linux, install the Qt Multimedia playback plugin and use an X11 or XWayland
session. On Windows, run Qt's `windeployqt --release --no-translations` on
the staged `Editroom/LuciaMediaWorkspace.dll` to install the matching runtime.
Provide `ffmpeg` and `ffprobe` beside
the host or on PATH. Use FFmpeg 7.1 or newer with a permissive or platform H.264 encoder (`h264_videotoolbox`, `h264_mf`, or `libopenh264`) and AAC audio encoding.

```sh
cmake -S Packages/media-workspaces/Hosts/editroom -B /absolute/path/to/editroom-build
cmake --build /absolute/path/to/editroom-build --config Release
cmake --install /absolute/path/to/editroom-build --config Release --prefix /absolute/path/to/media-hosts
```
