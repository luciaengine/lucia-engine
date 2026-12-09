#!/usr/bin/env python3
"""Exercise a threaded Release candidate in a visible Chrome window."""
import argparse
import base64
import functools
import http.server
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time
import urllib.parse
import urllib.request

import browser_gate as gate



def verify_browser_events(events, observations):
    errors = []
    for event in events:
        message = gate.ConsoleText(event)
        text = message.lower()
        if (any(marker in text for marker in ("webgpu error", "validation error", "memory access out of bounds",
                                              "mailbox pump deferred", "exception uncaught"))
                or ("no cooked program" in text and "ge_lod_crossfade" not in text)):
            errors.append(message)
    observations["errors"] = errors
    if errors:
        raise RuntimeError(f"Browser reported errors: {errors[:5]}")

    for event in events:
        if event.get("method") != "Network.responseReceived":
            continue
        response = event["params"]["response"]
        if (urllib.parse.urlsplit(response["url"]).path.endswith("/opengine-core.mt.wasm")
                and (200 <= response["status"] < 300 or response["status"] == 304)):
            observations["threadedBinary"] = True
            return
    raise RuntimeError("No successful response for opengine-core.mt.wasm")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifact", type=Path, required=True, help="artifact directory from the threaded Release gate")
    parser.add_argument("--out", type=Path, required=True, help="new directory for captures and logs")
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2],
                        help="trusted release candidate checkout matching the artifact")
    args = parser.parse_args()
    repo = args.source.resolve()
    evidence = args.out.resolve()
    artifact = args.artifact.resolve()
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=repo, text=True).strip()
    if (artifact / "revision.txt").read_text().strip() != head:
        parser.error("check out the candidate revision recorded in the artifact before running the browser")
    if subprocess.check_output(["git", "status", "--porcelain", "--untracked-files=no"], cwd=repo):
        parser.error("the release candidate checkout has tracked changes")

    evidence.mkdir(parents=True)
    stage = evidence / "stage"
    shutil.copytree(repo / "Apps/WebLibrary/examples", stage / "examples")
    shutil.copy2(repo / "Apps/WebLibrary/coi-serviceworker.js", stage / "coi-serviceworker.js")
    core = stage / "ts/dist/src"
    shutil.copytree(artifact / "facade", core)
    for name in ("opengine-core.mt.js", "opengine-core.mt.wasm", "opengine-core-binding.js", "opengine-core.gepak"):
        shutil.copy2(artifact / name, core / name)
    shutil.copytree(artifact / "opengine-core-programs", core / "opengine-core-programs")


    class Handler(gate.WasmHandler):
        def log_message(self, fmt, *args):
            print("HTTP", fmt % args, flush=True)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=stage))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_port}/examples/model-viewer/index.html"
    cdp = None
    observations = {"commit": head, "configuration": "threaded WebAssembly Release", "url": url, "captures": []}

    def wait_for(get, expected, seconds=60):
        deadline = time.monotonic() + seconds
        while True:
            value = get()
            if expected(value):
                return value
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Last observed value: {value!r}")
            time.sleep(0.25)

    def command(method, **arguments):
        reply = cdp.Send(method, _timeout=10, **arguments)
        if "error" in reply:
            raise RuntimeError(f"{method}: {reply['error']}")
        return reply.get("result", {})

    def evaluate(expression):
        result = command("Runtime.evaluate", expression=expression, returnByValue=True)
        if "exceptionDetails" in result:
            raise RuntimeError(str(result["exceptionDetails"]))
        return result.get("result", {}).get("value")

    def sample():
        return evaluate("""(() => {
            const viewer = globalThis.viewer;
            const model = viewer?.model();
            const canvas = document.querySelector('canvas');
            const vec = (v) => v && [v.x, v.y, v.z];
            const quat = (q) => q && [q.x, q.y, q.z, q.w];
            return { visible: document.visibilityState === 'visible', isolated: crossOriginIsolated,
              webGPU: !!navigator.gpu, status: document.querySelector('output[name=status]')?.value,
              modelId: model?.id ?? null, modelPosition: vec(model?.transform.position),
              modelRotation: vec(model?.transform.rotation), modelScale: vec(model?.transform.scale),
              camera: vec(viewer?.engine.scene.camera.transform.position),
              cameraRotation: quat(viewer?.engine.scene.camera.transform.quaternion), target: vec(viewer?.controls.target),
              pitch: viewer?.controls.pitch, distance: viewer?.controls.distance,
              canvasSize: canvas && [canvas.width, canvas.height], timeOfDay: viewer?.engine.scene.sky.timeOfDay,
              frames: globalThis.__smokeFrames ?? 0 };
        })()""")

    def capture(name):
        pose = sample()
        (evidence / f"{name}.json").write_text(json.dumps({"commit": head, **pose}, indent=2))
        image = base64.b64decode(command("Page.captureScreenshot", format="png", captureBeyondViewport=False)["data"])
        (evidence / f"{name}.png").write_bytes(image)
        observations["captures"].append(name)
        return pose

    with tempfile.TemporaryDirectory(prefix="lucia-browser-") as profile_dir, (evidence / "chrome.log").open("w") as chrome_log:
        profile = Path(profile_dir)
        browser = subprocess.Popen([gate.FindChrome(), f"--user-data-dir={profile}", "--remote-debugging-port=0",
            "--no-first-run", "--no-default-browser-check", "--window-size=1280,800",
            "--disable-background-networking", "about:blank"], stdout=chrome_log, stderr=chrome_log)
        try:
            port_file = profile / "DevToolsActivePort"
            wait_for(port_file.exists, bool, 30)
            port = int(port_file.read_text().splitlines()[0])
            def endpoint(suffix):
                return json.load(urllib.request.urlopen(f"http://127.0.0.1:{port}/json/{suffix}", timeout=5))
            observations["browser"] = endpoint("version")["Browser"]
            target = wait_for(lambda: next((t for t in endpoint("list") if t["type"] == "page" and t["url"] == "about:blank"), None), bool, 10)
            cdp = gate.Cdp(target["webSocketDebuggerUrl"])
            for method in ("Page.enable", "Runtime.enable", "Log.enable", "Network.enable"):
                command(method)
            command("Page.navigate", url=url)
            first = wait_for(sample, lambda s: s["modelId"] is not None and s["status"] == "Showing Fox", 90)
            if not (first["visible"] and first["isolated"] and first["webGPU"]):
                raise RuntimeError(f"Opening viewer failed visibility, isolation or WebGPU checks: {first}")
            observations["openingModel"] = first["status"]
            evaluate("""(() => {
              globalThis.__smokeFrames = 0;
              viewer.engine.onFrame(() => { ++globalThis.__smokeFrames; });
              const turn = document.querySelector('[name=turn]');
              if (turn.checked) { turn.checked = false; turn.dispatchEvent(new Event('change', {bubbles:true})); }
            })()""")
            wait_for(sample, lambda s: s["frames"] >= 30, 20)
            start = capture("01-opening")
            evaluate("""(() => {
              const time = document.querySelector('[name=time]');
              time.value = '15'; time.dispatchEvent(new Event('input', {bubbles:true}));
              document.querySelector('canvas').dispatchEvent(new WheelEvent('wheel',
                {deltaY:-140, bubbles:true, cancelable:true}));
            })()""")
            wait_for(sample, lambda s: s["frames"] > start["frames"] + 30 and abs(s["distance"] - start["distance"]) > 0.001 and abs(s["timeOfDay"] - 15) < .02, 25)
            after = capture("02-light-and-zoom")
            document = command("DOM.getDocument")["root"]["nodeId"]
            file_input = command("DOM.querySelector", nodeId=document, selector="input[type=file]")["nodeId"]
            file = repo / "Tests/EditorHarness/rg2-gate1-content/Assets/Models/Duck/Duck.glb"
            command("DOM.setFileInputFiles", nodeId=file_input, files=[str(file)])
            switched = wait_for(sample, lambda s: s["modelId"] not in (None, after["modelId"]) and "Duck" in s["status"], 60)
            wait_for(sample, lambda s: s["frames"] >= switched["frames"] + 90, 30)
            final = capture("03-local-duck")
            if not final["visible"]:
                raise RuntimeError(f"The Duck viewer is hidden: {final}")
            for _ in range(2):
                previous = sample()["modelId"]
                evaluate("""(() => {
                    const list = document.querySelector('[name=model]');
                    list.selectedIndex = [...list.options].findIndex(o => o.dataset.name === 'Fox');
                    list.dispatchEvent(new Event('change', {bubbles:true}));
                })()""")
                fox = wait_for(sample, lambda s: s["modelId"] not in (None, previous) and s["status"] == "Showing Fox", 60)
                evaluate("document.querySelector('input[type=file]').value = ''")
                command("DOM.setFileInputFiles", nodeId=file_input, files=[str(file)])
                duck = wait_for(sample, lambda s: s["modelId"] not in (None, fox["modelId"]) and s["status"] == "Showing Duck.glb", 60)
                wait_for(sample, lambda s: s["visible"] and s["frames"] >= duck["frames"] + 60, 25)
            final = capture("04-after-repeated-switches")
            observations["additionalModelSwitches"] = 4
            for before, after in (("01-opening", "02-light-and-zoom"), ("02-light-and-zoom", "03-local-duck")):
                if (evidence / f"{before}.png").read_bytes() == (evidence / f"{after}.png").read_bytes():
                    raise RuntimeError(f"Identical browser captures: {before} and {after}")
            observations["final"] = final
            verify_browser_events(cdp.events, observations)
            observations["result"] = "passed"
        except Exception as error:
            observations["error"] = repr(error)
            if cdp:
                try:
                    observations["last"] = capture("failure")
                except Exception:
                    pass
            raise
        finally:
            if cdp:
                (evidence / "browser-console.log").write_text("\n".join(filter(None, (gate.ConsoleText(e) for e in cdp.events))))
                cdp.socket.close()
            (evidence / "browser-result.json").write_text(json.dumps(observations, indent=2))
            if browser.poll() is None:
                browser.terminate()
                try:
                    browser.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    browser.kill()
                    browser.wait(timeout=10)
            server.shutdown()
    print(json.dumps(observations, indent=2))


if __name__ == "__main__":
    main()
