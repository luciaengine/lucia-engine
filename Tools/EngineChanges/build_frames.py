"""Read non-overlapping native frame windows while a local build is active."""

import math
import subprocess
import threading
import time


WINDOW = 120
INTERVAL = 3.5


def measuring(build):
    return build.get("running") and build.get("state") in ("building", "packaging")


class BuildFrames:
    """One sampler per panel host, shared by every tab. Keep only the last complete window."""

    def __init__(self, editor, read_build):
        self.editor = editor
        self.read_build = read_build
        self.lock = threading.Lock()
        self.thread = None
        self.build_id = self.first = self.latest = None
        self.next_read = 0

    def observe(self, build, build_id, active):
        with self.lock:
            if self.build_id != build_id:
                self.build_id = build_id
                self.first = self.latest = None
                self.next_read = 0
            if not build_id:
                return
            if self.latest:
                build["frameSample"] = self.latest
            if not active or not measuring(build) or time.monotonic() < self.next_read:
                return
            if self.thread and self.thread.is_alive():
                return
            self.next_read = time.monotonic() + INTERVAL
            self.thread = threading.Thread(target=self.sample, args=(build_id,), daemon=True)
            self.thread.start()

    def sample(self, build_id):
        try:
            # No per-frame payload, screenshot, trace or change to the editor's frame cap.
            report = self.editor.rpc("get_frame_phases", window=WINDOW)
            after = self.read_build()
            if not measuring(after) or after.get("buildId") != build_id:
                return
            count = report["framesRecorded"]
            if type(count) is not int or count < 0 or report["fixedFrameRate"] is not False:
                return
            with self.lock:
                if self.build_id != build_id:
                    return
                # Discard history from before this build. The first read is a boundary only.
                if self.first is None or count < self.first:
                    self.first, self.latest = count, None
                    return
                if count - self.first < WINDOW or report["window"] != WINDOW:
                    return
                stats = report["summary"]["frameMs"]
                values = [stats[key] for key in ("median", "p99", "max")]
                if not all(type(ms) in (float, int) and math.isfinite(ms) for ms in values):
                    return
                median, p99, worst = values
                if 0 < median <= p99 <= worst:
                    prior = self.latest or {}
                    self.latest = dict(window=WINDOW, median=median, p99=p99,
                                       peak=max(prior.get("peak", 0), worst),
                                       sampled=prior.get("sampled", 0) + WINDOW)
                    self.first = count
        except (OSError, RuntimeError, ValueError, KeyError, TypeError, OverflowError, subprocess.SubprocessError):
            # A disconnected or older editor must never block switching or a build.
            return
