#!/usr/bin/env python3
"""List local Lucia Players and read one fresh JSON snapshot from a running game."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import socket
import stat
import struct
import sys
import time


MAX_BYTES = 128 * 1024
TIMEOUT = 2.0
PIPE_ROOT = "\\\\.\\pipe\\"
PIPE_PREFIX = "lucia-playtest-"
FIELD_KEY = re.compile(r"[A-Za-z0-9._-]{1,64}")


def socket_directory():
    directory = Path(f"/tmp/lucia-playtest-{os.geteuid()}")
    info = directory.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid() or stat.S_IMODE(info.st_mode) != 0o700:
        raise PermissionError(f"Refusing unsafe playtest directory {directory}")
    return directory


def read_socket(pid):
    endpoint = socket_directory() / f"{pid}.sock"
    info = endpoint.lstat()
    if not stat.S_ISSOCK(info.st_mode) or info.st_uid != os.geteuid() or stat.S_IMODE(info.st_mode) != 0o600:
        raise PermissionError("Unexpected socket owner, type or permissions")
    deadline = time.monotonic() + TIMEOUT
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(TIMEOUT)
        connection.connect(str(endpoint))
        if sys.platform == "darwin":
            # sys/un.h, SOL_LOCAL and LOCAL_PEERPID
            actual = connection.getsockopt(0, 2)
        else:
            peer = connection.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize("iII"))
            actual, uid, _ = struct.unpack("iII", peer)
            if uid != os.geteuid():
                raise PermissionError("Unexpected Player user")
        if actual != pid:
            raise PermissionError("Unexpected Player process")
        packet = bytearray()
        while len(packet) < MAX_BYTES:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("Player did not respond")
            connection.settimeout(remaining)
            chunk = connection.recv(MAX_BYTES - len(packet))
            if not chunk:
                break
            packet.extend(chunk)
            if packet.endswith(b"\n"):
                return packet
    raise ValueError("Incomplete or oversized snapshot")


def check_pipe_owner(pipe, kernel):
    """Compare the pipe's explicit owner SID to the current process's user SID."""
    import ctypes as c
    from ctypes import wintypes as w

    security = c.WinDLL("advapi32", use_last_error=True)
    security.GetSecurityInfo.argtypes = [w.HANDLE, w.DWORD, w.DWORD] + [w.LPVOID] * 5
    security.GetTokenInformation.argtypes = [w.HANDLE, w.DWORD, w.LPVOID, w.DWORD, w.LPDWORD]
    security.EqualSid.argtypes = [w.LPVOID, w.LPVOID]
    kernel.LocalFree.argtypes = [w.LPVOID]
    kernel.LocalFree.restype = w.LPVOID
    # GetCurrentProcessToken() pseudo-handle, TokenUser. TOKEN_USER begins with the SID pointer.
    size = w.DWORD()
    token = w.HANDLE(-4)
    security.GetTokenInformation(token, 1, None, 0, c.byref(size))
    user = c.create_string_buffer(size.value)
    if not security.GetTokenInformation(token, 1, user, len(user), c.byref(size)):
        raise c.WinError(c.get_last_error())
    owner = w.LPVOID()
    descriptor = w.LPVOID()
    # SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION
    error = security.GetSecurityInfo(pipe, 6, 1, c.byref(owner), None, None, None, c.byref(descriptor))
    if error:
        raise c.WinError(error)
    try:
        if not owner.value or not security.EqualSid(owner, w.LPVOID.from_buffer(user)):
            raise PermissionError("Unexpected Player user")
    finally:
        kernel.LocalFree(descriptor)


def read_pipe(pid):
    import ctypes as c
    from ctypes import wintypes as w

    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE]
    kernel.CreateFileW.restype = w.HANDLE
    kernel.GetNamedPipeServerProcessId.argtypes = [w.HANDLE, w.LPDWORD]
    kernel.PeekNamedPipe.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, w.LPDWORD, w.LPDWORD, w.LPDWORD]
    kernel.ReadFile.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, w.LPDWORD, w.LPVOID]
    kernel.CloseHandle.argtypes = [w.HANDLE]
    # GENERIC_READ, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS
    deadline = time.monotonic() + TIMEOUT
    while True:
        pipe = kernel.CreateFileW(f"{PIPE_ROOT}{PIPE_PREFIX}{pid}", 0x80000000, 0, None, 3, 0x100000, None)
        if pipe != w.HANDLE(-1).value:
            break
        error = c.get_last_error()
        if error != 231 or time.monotonic() >= deadline:  # ERROR_PIPE_BUSY until the next frame
            raise c.WinError(error)
        time.sleep(0.01)
    try:
        actual = w.DWORD()
        if not kernel.GetNamedPipeServerProcessId(pipe, c.byref(actual)) or actual.value != pid:
            raise PermissionError("Unexpected Player process")
        check_pipe_owner(pipe, kernel)
        available = w.DWORD()
        while time.monotonic() < deadline:
            if not kernel.PeekNamedPipe(pipe, None, 0, None, c.byref(available), None):
                raise c.WinError(c.get_last_error())
            if available.value:
                if available.value > MAX_BYTES:
                    raise ValueError("Oversized snapshot")
                data = c.create_string_buffer(available.value)
                count = w.DWORD()
                if not kernel.ReadFile(pipe, data, len(data), c.byref(count), None):
                    raise c.WinError(c.get_last_error())
                return data.raw[:count.value]
            time.sleep(0.01)
        raise TimeoutError("Player did not respond")
    finally:
        kernel.CloseHandle(pipe)


def snapshot(pid):
    packet = read_pipe(pid) if os.name == "nt" else read_socket(pid)
    if not packet.endswith(b"\n"):
        raise ValueError("Incomplete snapshot")
    state = json.loads(packet.decode("utf-8"))
    if (not isinstance(state, dict) or any(type(state.get(k)) is not int for k in ("version", "pid", "frame"))
            or state["version"] != 1 or state["pid"] != pid or state["frame"] < 0
            or not isinstance(state.get("game"), str) or not isinstance(state.get("scene"), str)):
        raise ValueError("Invalid snapshot or incompatible Player")
    fields = state.get("fields")
    if (not isinstance(fields, dict) or len(fields) > 64
            or any(not FIELD_KEY.fullmatch(key) or not isinstance(value, str) or len(value.encode("utf-8")) > 256
                   for key, value in fields.items())):
        raise ValueError("Invalid playtest fields")
    return state


def probe(pid):
    try:
        return snapshot(pid)
    except (OSError, ValueError, RecursionError):
        # A socket name can outlive a crash. Only a fresh reply counts.
        return None


def discover():
    try:
        if os.name == "nt":
            names = os.listdir(PIPE_ROOT)
            pattern = re.compile(PIPE_PREFIX + r"([1-9][0-9]{0,9})")
        else:
            names = os.listdir(socket_directory())
            pattern = re.compile(r"([1-9][0-9]{0,9})\.sock")
    except FileNotFoundError:
        return []
    pids = sorted(int(m[1]) for name in names if (m := pattern.fullmatch(name)))
    # A suspended game should not hold up the queries to running games.
    with ThreadPoolExecutor(max_workers=8) as readers:
        return [state for state in readers.map(probe, pids) if state is not None]


def query(args):
    if args.command == "state" and args.pid is not None:
        if not 0 < args.pid <= 0xFFFFFFFF:
            raise ValueError("Expected a positive process ID")
        return snapshot(args.pid)
    players = discover()
    if args.command == "list":
        return [{key: item[key] for key in ("pid", "game", "scene", "frame")} for item in players]
    if args.game is not None:
        players = [item for item in players if item["game"].casefold() == args.game.casefold()]
    if not players:
        raise ValueError("No matching live Player with playtest inspection enabled")
    if len(players) > 1:
        raise ValueError("Multiple matching Players. Run list and choose a process with --pid")
    return players[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list", help="List responsive playtest builds for this user")
    state = commands.add_parser("state", help="Inspect one live Player", allow_abbrev=False)
    target = state.add_mutually_exclusive_group()
    target.add_argument("--game", help="Full game name, ignoring case")
    target.add_argument("--pid", type=int, help="Process ID from list")
    try:
        print(json.dumps(query(parser.parse_args()), indent=2, allow_nan=False))
    except (OSError, ValueError, RecursionError) as error:
        print(f"Cannot inspect Player. {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
