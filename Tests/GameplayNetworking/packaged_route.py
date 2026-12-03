"""Drive one dedicated Player and two clients from the same staged route package."""
import argparse
import heapq
import itertools
import json
import math
import os
from pathlib import Path
import random
import selectors
import socket
import subprocess
import threading
import time


class Link:
    """A distinct UDP endpoint for each direction preserves the server's peer identity."""

    def __init__(self, server, seed, impaired, trace):
        self.selector = selectors.DefaultSelector()
        self.sockets = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
        for index, sock in enumerate(self.sockets):
            sock.bind(("127.0.0.1", 0))
            self.selector.register(sock, selectors.EVENT_READ, index)
        self.port = self.sockets[0].getsockname()[1]
        self.server = server
        self.client = None
        self.rng = random.Random(seed)
        self.impaired = impaired
        self.trace = trace
        self.stop = threading.Event()
        self.worker = threading.Thread(target=self.pump)
        self.worker.start()

    def pump(self):
        queue = []
        serial = itertools.count()
        with self.trace.open("w") as log:
            while not self.stop.is_set():
                for key, _ in self.selector.select(0.002):
                    data, sender = key.fileobj.recvfrom(1500)
                    side = key.data
                    if side == 0:
                        self.client = sender
                    target = self.client if side else self.server
                    drop = self.impaired and self.rng.random() < 0.1
                    delay = self.rng.uniform(0.015, 0.075) if self.impaired else 0
                    log.write(f"{time.monotonic():.6f} {side} {delay:.6f} {int(drop)} {data.hex()}\n")
                    if not drop and target and len(queue) < 128:
                        heapq.heappush(queue, (time.monotonic() + delay, next(serial), 1-side, target, data))
                while queue and queue[0][0] <= time.monotonic():
                    _, _, side, target, data = heapq.heappop(queue)
                    self.sockets[side].sendto(data, target)

    def close(self):
        self.stop.set()
        self.worker.join()
        self.selector.close()
        for sock in self.sockets:
            sock.close()


def position_error(a, b):
    def decode(text):
        return {int(e[0]): (e[1], e[5], tuple(map(float, e[2:5])))
                for e in (record.split(",") for record in text.split(";"))}
    left, right = decode(a), decode(b)
    if left.keys() != right.keys() or any(v[:2] != right[k][:2] for k, v in left.items()):
        return math.inf
    return max(math.dist(v[2], right[k][2]) for k, v in left.items())


def run(args):
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    processes = {}
    links = []
    logs = []
    exe = args.player.resolve()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]

    def start(name, destination):
        work = out / name
        work.mkdir()
        sink = (work / "player.log").open("w")
        logs.append(sink)
        env = dict(os.environ, GE_ROUTE_ROLE=name, GE_ROUTE_PORT=str(destination),
                   GE_ROUTE_LOG=str(work / "ticks"), GE_ROUTE_UNIFORM=str(int(args.uniform)),
                   GE_ROUTE_DIRECTION="1" if name == "first" else "-1",
                   APPDATA=str(work), LOCALAPPDATA=str(work), XDG_CACHE_HOME=str(work / "cache"))
        command = [str(exe), "--headless", "--fixed-fps", "60"]
        if args.movie and name == "first":
            command = [str(exe), "--silent-audio", "--window-mode", "windowed", "--write-movie", str(work / "observer.mp4"),
                       "--movie-codec", "h264", "--movie-fps", "60"]
        processes[name] = subprocess.Popen(command, cwd=work, env=env, stdout=sink, stderr=sink)

    def wait(name, predicate, timeout=100):
        deadline = time.monotonic() + timeout
        path = out / name / "ticks"
        while time.monotonic() < deadline:
            if processes[name].poll() is not None:
                raise RuntimeError(f"{name} exited with {processes[name].returncode}, see {path.parent}")
            if path.exists():
                lines = path.read_text().splitlines()
                if lines and predicate(lines[-1].split()):
                    return lines[-1].split()
            time.sleep(.045)
        raise TimeoutError(f"{name}: {path.read_text()[-500:] if path.exists() else 'no ticks'}")

    def join(name, seed):
        link = Link(("127.0.0.1", port), seed, args.impaired, out / (name + ".packets"))
        links.append(link)
        start(name, link.port)

    def stop(name):
        (out / name / "ticks.stop").touch()
        if processes[name].wait(timeout=15):
            raise RuntimeError(f"{name} did not exit cleanly")

    try:
        start("server", port)
        wait("server", lambda row: int(row[1]) >= 2)
        join("first", 194)
        wait("first", lambda row: int(row[3]) >= 15)
        join("late", 195)
        previous = wait("late", lambda row: int(row[3]) == 62 and int(row[9]) == 27)
        stop("late")
        # A dropped leave recovers through the server's connection timeout.
        wait("server", lambda row: all(e.split(",")[1] != previous[2] for e in row[6].split(";")))
        join("rejoined", 196)
        rejoined = wait("rejoined", lambda row: int(row[3]) == 62 and int(row[9]) == 27)
        assert rejoined[2] != previous[2]
        first = wait("first", lambda row: int(row[3]) == 62 and position_error(row[6], rejoined[6]) < 0.01)
        server = wait("server", lambda row: position_error(row[6], first[6]) < 0.01)
        for client, direction in ((first, 1), (rejoined, -1)):
            avatar = next(e.split(",") for e in client[6].split(";") if e.split(",")[0] == client[2])
            assert abs(float(avatar[2]) - direction * 6) < .001 and avatar[5] == "27", avatar
            assert int(client[9]) == 27, "replicated score did not reach the local ECS component"

        start_tick = int(server[1]) + args.warmup
        wait("server", lambda row: int(row[1]) >= start_tick)
        for name in ("first", "rejoined"):
            (out / name / "ticks.measure").write_text(str(args.samples))
        stop_tick = start_tick + args.samples
        wait("server", lambda row: int(row[1]) >= stop_tick)
        for name in ("first", "rejoined"):
            wait(name, lambda row: int(row[3]) == 62 + args.samples)
        server = wait("server", lambda row: int(row[1]) > stop_tick)
        # When one route ends a few ticks later, wait for a common authoritative snapshot.
        def converged(name):
            return wait(name, lambda row: position_error(row[6], server[6]) < 0.01)
        first = converged("first")
        rejoined = converged("rejoined")
        for final, column in ((server, 7), (first, 8), (rejoined, 8)):
            assert int(final[column]) == len(final[6].split(";")), f"replicas missing from ECS: {final}"
        data = [r.split() for r in (out / "server/ticks").read_text().splitlines()]
        seconds = float(next(r[8] for r in data if int(r[1]) == stop_tick)) - float(next(r[8] for r in data if int(r[1]) == start_tick))
        data = [r for r in data if start_tick < int(r[1]) <= stop_tick]
        assert len(data) == args.samples
        timing = sorted(float(r[2]) for r in data)
        rates = {}
        uploads = {}
        for name in ("first", "rejoined"):
            rows = [r.split() for r in (out / name / "ticks").read_text().splitlines()]
            window = [r for r in rows if start_tick < int(r[1]) <= stop_tick]
            rates[name] = sum(int(r[5]) for r in window) / seconds
            uploads[name] = sum(int(r[7]) for r in window) / seconds
        report = dict(uniform=args.uniform, impaired=args.impaired, ticks=len(data), seconds=seconds,
                      tick_p99_us=timing[math.ceil(len(timing)*.99)-1],
                      received_payload_bytes_s=rates, sent_payload_bytes_s=uploads,
                      max_end_divergence_m=max(position_error(first[6], server[6]), position_error(rejoined[6], server[6])),
                      max_correction_m=max(float(first[4]),float(rejoined[4])),
                      near_per_tick=sum(int(r[4]) for r in data)/len(data),
                      far_per_tick=sum(int(r[5]) for r in data)/len(data), end_state=server[6])
        (out / "result.json").write_text(json.dumps(report, indent=2))
        for name in ("first", "rejoined", "server"):
            stop(name)
    finally:
        for proc in processes.values():
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(10)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
        for link in links:
            link.close()
        for log in logs:
            log.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--impaired", action="store_true")
    parser.add_argument("--uniform", action="store_true")
    parser.add_argument("--movie", action="store_true")
    parser.add_argument("--warmup", type=int, default=300)
    parser.add_argument("--samples", type=int, default=600)
    run(parser.parse_args())
