"""Record a series of Scene View HDR samples from an isolated macOS editor on a verified port."""
import argparse
import json
from pathlib import Path
import socket
import subprocess
import time

from score import decode


def call(args, method, **params):
    owner = subprocess.check_output(["lsof", "-a", "-p", str(args.pid), "-nP", "-t", f"-iTCP:{args.port}", "-sTCP:LISTEN"], text=True)
    if owner.strip() != str(args.pid):
        raise RuntimeError("Editor port changed owner")
    with socket.create_connection(("127.0.0.1", args.port), timeout=90) as server:
        server.sendall((json.dumps(dict(id=1, method=method, params=params)) + "\n").encode())
        reply = json.loads(server.makefile("rb").readline())
    if "error" in reply:
        raise RuntimeError(reply["error"])
    return reply["result"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--resource", required=True)
    parser.add_argument("--poses", type=Path, required=True, help="JSON array of set_camera parameters")
    parser.add_argument("--settle", type=float, required=True, help="Seconds after each camera change")
    parser.add_argument("--region", type=int, nargs=4, required=True, metavar=("X", "Y", "W", "H"))
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    poses = json.loads(args.poses.read_text())
    x, y, w, h = args.region
    if not poses or min(x, y) < 0 or min(w, h) <= 0 or args.settle < 0:
        parser.error("Expected poses, nonnegative delay and a nonempty crop")
    args.output.mkdir(parents=True, exist_ok=False)
    previous = -1
    for index, pose in enumerate(poses):
        call(args, "set_camera", **pose)
        time.sleep(args.settle)
        camera = call(args, "get_camera")
        frame = call(args, "capture_resource", name=args.resource, raw=True, x=x, y=y, w=w, h=h)
        decode(frame)
        if frame["frameIndex"] <= previous or camera != call(args, "get_camera"):
            raise RuntimeError("Repeated frame or camera changed during readback")
        previous = frame["frameIndex"]
        frame.update(camera=camera, build=args.sha)
        (args.output / f"{index:06d}.json").write_text(json.dumps(frame))


if __name__ == "__main__":
    main()
