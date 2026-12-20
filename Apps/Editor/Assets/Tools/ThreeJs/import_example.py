"""Generate an embedded Lucia content package from a Three.js Git repository."""
import argparse
from html.parser import HTMLParser
import json
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path, PurePosixPath
from urllib.parse import urlsplit


def parse_url(value):
    url, _, ref = value.strip().removeprefix("git+").partition("#")
    parts = urlsplit(url)
    if (parts.scheme != "https" or not parts.hostname or parts.username or parts.password
            or parts.query or not re.fullmatch(r"/[\w./-]+", parts.path)):
        raise ValueError("Enter an HTTPS Git repository URL, optionally followed by #branch or #tag.")
    if ref and not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9/._-]*", ref):
        raise ValueError("Enter a branch, tag or commit after #.")
    return url, ref or "HEAD"


def read_object(path):
    if not path.exists():
        return {}
    contents = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(contents, dict):
        raise ValueError(f"{path.name} must contain a JSON object.")
    return contents


def package_name(url):
    name = urlsplit(url).path.rstrip("/").split("/")[-1].removesuffix(".git").lower()
    if not re.fullmatch(r"[a-z0-9][a-z0-9._-]{0,100}", name):
        raise ValueError("The repository needs a package-compatible name.")
    return "three-" + name


def install_three(source, dest):
    manifest = read_object(source / "package.json")
    lock = read_object(source / "package-lock.json")
    version = lock.get("packages", {}).get("node_modules/three", {}).get("version")
    if not version:
        for group in ("dependencies", "devDependencies", "peerDependencies"):
            version = manifest.get(group, {}).get("three")
            if version:
                break
    if not version:
        version = "0.170.0"
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Commit a package-lock.json with an exact three version before importing.")
    # Only the official three distribution is needed. No package scripts run.
    with urllib.request.urlopen(f"https://registry.npmjs.org/three/-/three-{version}.tgz", timeout=45) as data:
        with tarfile.open(fileobj=data, mode="r|gz") as archive:
            for member in archive:
                path = PurePosixPath(member.name)
                if (not member.isfile() or path.parts[:1] != ("package",)
                        or ".." in path.parts or "\\" in member.name or ":" in member.name):
                    continue
                target = dest.joinpath(*path.parts[1:])
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.extractfile(member) as content, target.open("xb") as file:
                    shutil.copyfileobj(content, file)
    if not (dest / "build/three.module.js").is_file():
        raise ValueError("The three distribution is missing build/three.module.js.")


class ModuleScripts(HTMLParser):
    def __init__(self):
        super().__init__()
        self.entries = []
        self.module = False

    def handle_starttag(self, tag, attributes):
        attrs = dict(attributes)
        if tag == "script" and attrs.get("type") == "module":
            self.module = True
            self.entries.append((attrs.get("src"), ""))

    def handle_data(self, data):
        if self.module:
            src, previous = self.entries[-1]
            self.entries[-1] = (src, previous + data)

    def handle_endtag(self, tag):
        if tag == "script":
            self.module = False


def owns_renderer(code):
    return (re.search(r"""(?:from\s*|import\s*)['"]three(?:/webgpu)?['"]""", code)
            and re.search(r"new\s+(?:\w+\.)?(?:WebGL|WebGPU)Renderer\s*\(", code))


def find_script(root):
    index = root / "index.html"
    if index.is_file():
        html = ModuleScripts()
        html.feed(index.read_text(encoding="utf-8"))
        if len(html.entries) == 1:
            src, code = html.entries[0]
            if not src and owns_renderer(code):
                return Path("lucia-inline-entry.mjs"), code, True
            if src:
                path = (root / src).resolve()
                if path.is_relative_to(root.resolve()) and path.is_file():
                    code = path.read_text(encoding="utf-8")
                    if owns_renderer(code):
                        return path.relative_to(root.resolve()), code, False
    scripts = []
    for path in sorted(root.rglob("*")):
        if path.suffix not in (".js", ".mjs") or path.stat().st_size > 2_000_000:
            continue
        if any(part in ("node_modules", "dist", "build", "test", "tests") for part in path.relative_to(root).parts):
            continue
        source = path.read_text(encoding="utf-8")
        if owns_renderer(source):
            scripts.append((path.relative_to(root), source, False))
    if len(scripts) != 1:
        raise ValueError(f"Found {len(scripts)} renderer modules. Import a standalone example with one renderer entry.")
    return scripts[0]


WATER_HOST = """import * as THREE from 'three';
import { createWaterSurface } from './Source/src/water-surface.js';

const renderer = new THREE.WebGLRenderer();
document.body.appendChild(renderer.domElement);
const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(55, 1, 0.1, 300);
camera.position.set(0, 5, 12);
camera.lookAt(0, 0, 0);
scene.background = new THREE.Color(0x9bc7df);
const water = createWaterSurface(THREE);
scene.add(water.mesh);
renderer.setSize(window.innerWidth, window.innerHeight);
camera.aspect = window.innerWidth / window.innerHeight;
camera.updateProjectionMatrix();
let previous;
renderer.setAnimationLoop(time => {
    water.syncSignals({}, previous === undefined ? 0 : (time - previous) / 1000);
    previous = time;
    renderer.render(scene, camera);
});
"""


MEADOW_HOST = """import * as THREE from 'three';
import { createStandGeometry } from './Source/src/geometry.js';

const renderer = new THREE.WebGLRenderer();
document.body.appendChild(renderer.domElement);
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.setClearColor(0xa6c9df);
const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(42, window.innerWidth / window.innerHeight, 0.02, 30);
camera.position.set(1.7, 1.05, 2.4);
camera.lookAt(0, 0.2, 0);
const roots = [];
for (let row = 0; row < 14; row++) {
    for (let column = 0; column < 14; column++) {
        const angle = (row * 14 + column) * 2.39996;
        roots.push({x: (column - 6.5) * 0.14 + 0.035 * Math.sin(angle),
                    z: (row - 6.5) * 0.14 + 0.035 * Math.cos(angle), yaw: angle});
    }
}
const grass = new THREE.Mesh(createStandGeometry('meadow', {roots, lod: 'near'}),
    new THREE.MeshBasicMaterial({color: 0x80ad54, vertexColors: true, side: THREE.DoubleSide}));
scene.add(grass);
const soil = new THREE.Mesh(new THREE.PlaneGeometry(2.2, 2.2),
    new THREE.MeshBasicMaterial({color: 0x544731}));
soil.rotation.x = -Math.PI / 2;
soil.position.y = -0.003;
scene.add(soil);
renderer.setAnimationLoop(() => renderer.render(scene, camera));
"""


GEOLO_HOST = """import * as THREE from 'three';
import { piece } from './Source/src/piece.js';

const stone = piece({ id: 'lucia-boulder', kind: 'boulder', rock: 'granite', size: [2, 1.3, 1.6], seed: 42 });
const geometry = new THREE.BufferGeometry();
geometry.setAttribute('position', new THREE.BufferAttribute(stone.positions, 3));
geometry.setIndex(Array.from(stone.indices));
geometry.computeVertexNormals();
const scene = new THREE.Scene();
const normals = geometry.getAttribute('normal');
const colors = new Float32Array(normals.count * 3);
for (let i = 0; i < normals.count; ++i) {
    const light = 0.55 + 0.4 * normals.getY(i) + 0.1 * normals.getX(i);
    colors.set([light * 0.56, light * 0.52, light * 0.48], 3 * i);
}
geometry.setAttribute('color', new THREE.BufferAttribute(colors, 3));
const rock = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({vertexColors: true}));
scene.add(rock);
const renderer = new THREE.WebGLRenderer();
document.body.appendChild(renderer.domElement);
renderer.setSize(window.innerWidth, window.innerHeight);
const camera = new THREE.PerspectiveCamera(42, window.innerWidth / window.innerHeight, 0.02, 30);
camera.position.set(2.4, 1.5, 3);
camera.lookAt(0, 0, 0);
renderer.setAnimationLoop(() => renderer.render(scene, camera));
"""


def convert(source, dest, url, commit, mode):
    name = package_name(url)
    water = source / "src/water-surface.js"
    manifest = read_object(source / "package.json")
    geometry = source / "src/geometry.js"
    meadow = (manifest.get("name") == "weedsjs" and isinstance(manifest.get("exports"), dict)
              and manifest["exports"].get("./geometry") == "./src/geometry.js" and geometry.is_file()
              and "export function createStandGeometry(" in geometry.read_text(encoding="utf-8"))
    watery = (manifest.get("name") == "wateryjs" and water.is_file()
              and "export function createWaterSurface(" in water.read_text(encoding="utf-8"))
    piece = source / "src/piece.js"
    geology = (manifest.get("name") == "geolojs" and isinstance(manifest.get("exports"), dict)
               and manifest["exports"].get(".") == "./src/index.js" and piece.is_file()
               and "export function piece(" in piece.read_text(encoding="utf-8"))
    inline = False
    if watery:
        feature = "Water Surface"
        entry = "water.mjs"
        native = "OceanSurface.Enabled = true\n"
        mapping = "Lucia ocean surface"
    elif geology:
        feature = "Granite Boulder"
        entry = "boulder.mjs"
        mapping = "Lucia mesh from a baked GeoloJS granite boulder"
        model = "Models/GeoloJS/Boulder.glb"
        model_guid = "5723f483-8ede-468c-a295-bb217e01d620"
        native = f'MeshRenderer.meshAsset = [path="{model}" guid="{model_guid}"]\n'
        if mode == "native":
            template = Path(__file__).parent / "GeoloJS"
            target = dest / "Assets" / model
            target.parent.mkdir(parents=True)
            shutil.copyfile(template / "Boulder.glb", target)
            shutil.copyfile(template / "LICENSE.txt", dest / "LICENSE-GeoloJS.txt")
            (dest / "Assets/.assetmanifest").write_text(
                json.dumps({"format": "assetdb", "version": 2}) + "\n" +
                json.dumps({"guid": model_guid, "path": model, "type": "Model"}) + "\n" +
                json.dumps({"guid": "87605f96-b891-4677-969b-845b9ed3ed83",
                            "path": "Package Features/Granite Boulder.prefab", "type": "Prefab"}) + "\n", encoding="utf-8")
    elif meadow:
        feature = "Meadow Grass"
        entry = "meadow.mjs"
        mapping = "Lucia terrain grass"
        native = ("Terrain.enabled = true\nTerrain.sizeX = 12\nTerrain.sizeZ = 12\n"
                  "Terrain.heightScale = 0\nTerrain.samplesPerMeter = 2\nTerrain.renderLayers = [0]\n"
                  "TerrainGrass.enabled = true\nTerrainGrass.bladesPerSquareMeter = 160\n"
                  "TerrainGrass.bladeHeight = 0.5\nTerrainGrass.bladeWidth = 0.025\n"
                  "TerrainGrass.maskThreshold = 0\n")
    else:
        script, code, inline = find_script(source)
        entry = "Source/" + script.as_posix()
        if not re.fullmatch(r"[a-zA-Z0-9./_ -]+", entry):
            raise ValueError("Rename the entry module to use a portable file name.")
        feature = "Three.js Scene"
        native = None
        number = r"(\d+(?:\.\d+)?)"
        bloom = re.search(r"new\s+UnrealBloomPass\(\s*new\s+(?:THREE\.)?Vector2\([^()]*\),\s*"
                          + number + r",\s*" + number + r",\s*" + number + r"\s*\)", code)
        if bloom and "postprocessing/UnrealBloomPass.js" in code:
            feature = "Bloom"
            mapping = "Lucia global bloom volume"
            strength, radius, threshold = bloom.groups()
            native = ("PostProcessVolume.enabled = true\nPostProcessVolume.isGlobal = true\n"
                      f"BloomEffect.enabled = true\nBloomEffect.intensity = {strength}\n"
                      f"BloomEffect.scatter = {radius}\nBloomEffect.threshold = {threshold}\n")
    if mode == "native" and native is None:
        raise ValueError("No native Lucia mapping for this example. Choose Keep Three.js.")
    if mode == "source":
        mapping = "Three.js scene"
        (dest / ".assetignore").write_text("Source/\nThree/\n", encoding="utf-8")
        install_three(source, dest / "Three")
        shutil.copytree(source, dest / "Source", ignore=shutil.ignore_patterns(".git", "node_modules"))
        if inline:
            with (dest / entry).open("x", encoding="utf-8") as file:
                file.write(code)
        if watery or meadow or geology:
            hosts = {"water.mjs": WATER_HOST, "meadow.mjs": MEADOW_HOST, "boulder.mjs": GEOLO_HOST}
            (dest / entry).write_text(hosts[entry], encoding="utf-8")
        fields = (f'ThreeJsScene.entryScript = "Packages/{name}/{entry}"\n'
                  f'ThreeJsScene.threeRoot = "Packages/{name}/Three"\n')
    else:
        fields = native
    assets = dest / "Assets/Package Features"
    assets.mkdir(parents=True)
    (assets / (feature + ".prefab")).write_text(
        f'[prefab name="{feature}" version=1]\n[entity id="root"]\nName.value = "{feature}"\n'
        'Transform.position = (0, 0, 0)\n' + fields, encoding="utf-8")
    manifest = dict(name=name, version="1.0.0", displayName=f"{name[6:]} — {feature}",
                    description=f"{mapping}. Drag {feature}.prefab into the scene.",
                    assets="Assets/", threeExample=dict(url=url, commit=commit, mode=mode))
    if mode == "source":
        manifest["dependencies"] = {"threejs-runtime": ">=0.1.0"}
    (dest / "package.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return name


def import_repository(project, value, mode, reserved_names=()):
    url, ref = parse_url(value)
    packages = project / "Packages"
    name = package_name(url)
    target = packages / name
    packages.mkdir(exist_ok=True)
    if target.exists() or name in reserved_names:
        raise ValueError(f"Package {name} already exists.")
    with tempfile.TemporaryDirectory(dir=packages, prefix=".three-") as work:
        source = Path(work) / "checkout"
        def git(*args):
            result = subprocess.run(["git", "-c", "protocol.allow=never", "-c", "protocol.https.allow=always",
                                     "-C", str(source), *args], capture_output=True, text=True, timeout=120)
            if result.returncode:
                raise ValueError(result.stderr.strip())
            return result.stdout.strip()
        source.mkdir()
        git("init", "-q")
        git("fetch", "-q", "--depth=1", "--", url, ref)
        if any(line.startswith(("120000 ", "160000 ")) for line in git("ls-tree", "-r", "FETCH_HEAD").splitlines()):
            raise ValueError("Examples with symlinks or submodules require a self-contained checkout.")
        git("-c", "core.hooksPath=" + str(Path(work) / "no-hooks"), "checkout", "-q", "--detach", "FETCH_HEAD")
        dest = Path(work) / "package"
        dest.mkdir()
        convert(source, dest, url, git("rev-parse", "HEAD"), mode)
        dest.rename(target)
    return name


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("mode", choices=("native", "source"))
    parser.add_argument("url")
    parser.add_argument("reserved_names", nargs="*")
    args = parser.parse_args()
    try:
        print(import_repository(args.project, args.url, args.mode, args.reserved_names))
    except (ValueError, OSError, subprocess.SubprocessError, tarfile.TarError) as error:
        sys.exit(str(error))
