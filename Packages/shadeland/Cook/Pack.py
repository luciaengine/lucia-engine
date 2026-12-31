"""Pack the native island data into its runtime module for standalone builds."""

from pathlib import Path
import sys

# Keep each literal below the compiler's 16 KiB limit even after escaping.
CHUNK = 3072
ESCAPE = [f"\\{i:03o}".encode("ascii") for i in range(256)]


def emit(stream, name, data):
    stream.write(f"constexpr size_t {name}Size = {len(data)};\n".encode())
    stream.write(f"constexpr unsigned char {name}[][kChunk + 1] = {{\n".encode())
    for i in range(0, len(data), CHUNK):
        row = data[i : i + CHUNK]
        stream.write(b'"' + b"".join(map(ESCAPE.__getitem__, row)) + b'",\n')
    stream.write(b"};\n")


def pack(directory):
    with (directory / "IslandData.inl").open("wb") as stream:
        stream.write(f"constexpr size_t kChunk = {CHUNK};\n".encode())
        emit(stream, "kManifest", (directory / "Island.json").read_bytes())
        emit(stream, "kPayload", (directory / "Island.bin").read_bytes())


def pack_rc(directory):
    resolved = directory.resolve()
    manifest_path = (resolved / "Island.json").as_posix()
    payload_path = (resolved / "Island.bin").as_posix()
    with (directory / "IslandData.rc").open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(f'101 RCDATA "{manifest_path}"\n')
        stream.write(f'102 RCDATA "{payload_path}"\n')


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--rc":
        pack_rc(Path(sys.argv[2]))
    else:
        pack(Path(sys.argv[1]))
