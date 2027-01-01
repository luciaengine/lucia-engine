"""Class 12, shaders: duplicated inline helpers and constants outside canonical shader includes.

Canonical shared libraries under Engine/Modules/Rendering/Shaders/Includes/ are out of scope.
Lines (or the line immediately above) annotated with `// cleanup-ok: <reason>` are skipped.
"""
import os
import re
import subprocess

from gate_common import Site, Source, code_lines, read_lines

CLASS_ID = "12_shaders"
PATTERNS = [
    "shader_inline_smoothstep",
    "shader_duplicate_float_hash",
    "shader_duplicate_luminance",
    "shader_duplicate_pi",
]

kShaderExtensions = (".glsl", ".vert", ".frag", ".comp", ".hlsl", ".slang", ".wgsl")
kShaderRoot = "Engine/Modules/Rendering/Shaders/"
kExcludedShaderFolders = re.compile(r"(^|/)(Includes|ThirdParty|Tests|External|Examples|Generated)/")
kOptOutComment = re.compile(r"//\s*cleanup-ok\s*:\s*\S")

kInlineSmoothStep = re.compile(r"\b(\w+)\s*\*\s*\1\s*\*\s*\(\s*3\.0*f?\s*-\s*2\.0*f?\s*\*\s*\1\s*\)")
kDuplicateFloatHash = re.compile(r"\b12\.9898\b|\b43758\.5453\b")
kDuplicateLuminance = re.compile(
    r"\b(?:vec3|float3|vec3<f32>)\s*\(\s*0\.2126\s*,\s*0\.7152\s*,\s*0\.0722\s*\)"
    r"|\b(?:vec3|float3|vec3<f32>)\s*\(\s*0\.299\s*,\s*0\.587\s*,\s*0\.114\s*\)"
)
kDuplicatePi = re.compile(
    r"^\s*#\s*define\s+(?:PI|M_PI|kPi)\s+3\.14159"
    r"|^\s*(?:const|static\s+const|constexpr)\s+(?:float|double|f32)\s+(?:PI|M_PI|kPi)\s*=\s*3\.14159"
)

kPieces = {
    "shader_inline_smoothstep": "the built-in smoothstep(edge0, edge1, x)",
    "shader_duplicate_float_hash": "the shared hash include under Engine/Modules/Rendering/Shaders/Includes/",
    "shader_duplicate_luminance": "the shared color/luminance helper under Engine/Modules/Rendering/Shaders/Includes/",
    "shader_duplicate_pi": "the shared math constants include under Engine/Modules/Rendering/Shaders/Includes/",
}


def shader_scope_files(root):
    """Returns tracked shader files under Engine/Modules/Rendering/Shaders/, excluding canonical Includes/."""
    try:
        listing = subprocess.run(
            ["git", "-C", root, "ls-files", "-z", "--", kShaderRoot],
            capture_output=True,
            check=True,
        ).stdout.decode("utf-8")
    except (OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"cleanup gate: shader scope uses `git ls-files`, which failed under {root} ({error})")
    files = []
    for path in listing.split("\0"):
        if not path or not path.endswith(kShaderExtensions):
            continue
        if kExcludedShaderFolders.search(path):
            continue
        if os.path.isfile(os.path.join(root, path)):
            files.append(path)
    return sorted(files)


def load_shader_source(root, path):
    return Source(path, "Shaders", list(code_lines(read_lines(root, path))))


class Rule:
    def __init__(self, files=None):
        pass

    def scan_file(self, source):
        if kExcludedShaderFolders.search(source.path):
            return []
        path = source.path
        sites = []
        previous_raw = ""
        for line_number, code, raw in source.code:
            has_opt_out = bool(kOptOutComment.search(raw) or kOptOutComment.search(previous_raw))
            previous_raw = raw
            if has_opt_out or not code.strip():
                continue
            if kInlineSmoothStep.search(code):
                sites.append(Site(path, line_number, "shader_inline_smoothstep", kPieces["shader_inline_smoothstep"]))
            if kDuplicateFloatHash.search(code):
                sites.append(Site(path, line_number, "shader_duplicate_float_hash", kPieces["shader_duplicate_float_hash"]))
            if kDuplicateLuminance.search(code):
                sites.append(Site(path, line_number, "shader_duplicate_luminance", kPieces["shader_duplicate_luminance"]))
            if kDuplicatePi.search(code):
                sites.append(Site(path, line_number, "shader_duplicate_pi", kPieces["shader_duplicate_pi"]))
        return sites

    def finish(self):
        return []
