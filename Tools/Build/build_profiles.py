#!/usr/bin/env python3
"""Named cross-platform build profile resolver for Lucia Engine.

Loads a JSON profile catalog supporting inheritance via 'extends', per-target
CMake presets and flags, canonical feature toggles, locked override guards,
and cycle detection. Emits deterministic JSON or CMake command-line arguments.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
from typing import Dict, List, Mapping, Optional, Sequence, Set

kDefaultProfilesPath = Path(__file__).resolve().parent / "profiles" / "default_profiles.json"
kFlagNamePattern = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
kProfileNamePattern = re.compile(r"^[a-z0-9][a-z0-9._-]*$")
kBooleanTrueValues = frozenset({"1", "on", "true", "yes"})
kBooleanFalseValues = frozenset({"0", "off", "false", "no"})
kAllowedProfileKeys = frozenset(
    {
        "abstract",
        "allowed_overrides",
        "auto_trim",
        "build_type",
        "cmake_env",
        "cmake_flags",
        "cmake_preset",
        "description",
        "extends",
        "features",
        "locked_features",
        "locked_flags",
        "targets",
    }
)
kAllowedTargetKeys = frozenset(
    {"build_type", "cmake_env", "cmake_flags", "cmake_preset", "features"}
)
kAllowedAutoTrimKeys = frozenset({"enabled", "manifest", "target"})


class BuildProfileError(ValueError):
    """Raised when a profile catalog, inheritance graph, or override is invalid."""


def _ensure_str_dict(value: object, label: str) -> Dict[str, str]:
    if value is None:
        return {}
    if not isinstance(value, dict):
        raise BuildProfileError(f"Field '{label}' must be a JSON object")
    output: Dict[str, str] = {}
    for key, entry in value.items():
        if not isinstance(key, str) or not kFlagNamePattern.match(key):
            raise BuildProfileError(f"Invalid key '{key}' in '{label}'")
        if isinstance(entry, bool):
            output[key] = "ON" if entry else "OFF"
        elif isinstance(entry, (str, int, float)):
            text = str(entry)
            if "\n" in text or "\r" in text or "\x00" in text:
                raise BuildProfileError(f"Unsafe control character in '{label}.{key}'")
            output[key] = text
        else:
            raise BuildProfileError(
                f"Value for '{label}.{key}' must be a string, number, or boolean"
            )
    return output


def _ensure_bool_dict(value: object, label: str) -> Dict[str, bool]:
    if value is None:
        return {}
    if not isinstance(value, dict):
        raise BuildProfileError(f"Field '{label}' must be a JSON object")
    output: Dict[str, bool] = {}
    for key, entry in value.items():
        if not isinstance(key, str) or not kFlagNamePattern.match(key):
            raise BuildProfileError(f"Invalid feature name '{key}' in '{label}'")
        if not isinstance(entry, bool):
            raise BuildProfileError(f"Feature '{label}.{key}' must be a boolean")
        output[key] = entry
    return output


def _ensure_str_list(value: object, label: str) -> List[str]:
    if value is None:
        return []
    if not isinstance(value, list) or not all(isinstance(item, str) and item.strip() for item in value):
        raise BuildProfileError(f"Field '{label}' must be a list of non-empty strings")
    return list(value)


def _normalize_extends(value: object, profile_name: str) -> List[str]:
    if value is None:
        return []
    if isinstance(value, str):
        if not value.strip():
            raise BuildProfileError(f"Profile '{profile_name}' has empty 'extends' entry")
        return [value.strip()]
    if isinstance(value, list) and all(isinstance(item, str) and item.strip() for item in value):
        return [item.strip() for item in value]
    raise BuildProfileError(
        f"Profile '{profile_name}' field 'extends' must be a string or list of strings"
    )


def _parse_bool_string(raw_value: str, label: str) -> bool:
    lowered = raw_value.strip().lower()
    if lowered in kBooleanTrueValues:
        return True
    if lowered in kBooleanFalseValues:
        return False
    raise BuildProfileError(
        f"Override '{label}' must be a boolean (ON/OFF/true/false/1/0), got {raw_value!r}"
    )


def load_catalog(catalog_path: Path) -> Dict[str, object]:
    if not catalog_path.is_file():
        raise BuildProfileError(f"Profile catalog not found: {catalog_path}")
    raw_data = json.loads(catalog_path.read_text(encoding="utf-8"))
    if not isinstance(raw_data, dict):
        raise BuildProfileError("Profile catalog root must be a JSON object")
    if raw_data.get("schema_version") != 1:
        raise BuildProfileError("Profile catalog must declare schema_version 1")
    feature_flags = raw_data.get("feature_flags")
    if not isinstance(feature_flags, dict) or not feature_flags:
        raise BuildProfileError("Profile catalog must declare a non-empty 'feature_flags' object")
    for feature_name, cmake_flag in feature_flags.items():
        if not isinstance(feature_name, str) or not kFlagNamePattern.match(feature_name):
            raise BuildProfileError(f"Invalid feature name in feature_flags: {feature_name!r}")
        if not isinstance(cmake_flag, str) or not kFlagNamePattern.match(cmake_flag):
            raise BuildProfileError(f"Invalid CMake flag '{cmake_flag}' for feature '{feature_name}'")
    profiles = raw_data.get("profiles")
    if not isinstance(profiles, dict) or not profiles:
        raise BuildProfileError("Profile catalog must declare a non-empty 'profiles' object")
    return raw_data


def load_cmake_preset_names(presets_path: Path) -> Set[str]:
    if not presets_path.is_file():
        raise BuildProfileError(f"CMake presets file not found: {presets_path}")
    data = json.loads(presets_path.read_text(encoding="utf-8"))
    configure_presets = data.get("configurePresets", [])
    if not isinstance(configure_presets, list):
        raise BuildProfileError(f"Invalid configurePresets in {presets_path}")
    return {
        entry["name"]
        for entry in configure_presets
        if isinstance(entry, dict) and isinstance(entry.get("name"), str)
    }


def _validate_profile_schema(
    profile_name: str,
    profile_data: object,
    feature_flags: Mapping[str, str],
) -> None:
    if not kProfileNamePattern.match(profile_name):
        raise BuildProfileError(f"Invalid profile name: {profile_name!r}")
    if not isinstance(profile_data, dict):
        raise BuildProfileError(f"Profile '{profile_name}' must be a JSON object")
    unknown_keys = sorted(set(profile_data) - kAllowedProfileKeys)
    if unknown_keys:
        raise BuildProfileError(
            f"Profile '{profile_name}' has unknown keys: {', '.join(unknown_keys)}"
        )
    if "abstract" in profile_data and not isinstance(profile_data["abstract"], bool):
        raise BuildProfileError(f"Profile '{profile_name}' field 'abstract' must be a boolean")
    if "description" in profile_data and not isinstance(profile_data["description"], str):
        raise BuildProfileError(f"Profile '{profile_name}' field 'description' must be a string")
    if "build_type" in profile_data and not isinstance(profile_data["build_type"], str):
        raise BuildProfileError(f"Profile '{profile_name}' field 'build_type' must be a string")
    if "cmake_preset" in profile_data and profile_data["cmake_preset"] is not None:
        if not isinstance(profile_data["cmake_preset"], str) or not profile_data["cmake_preset"].strip():
            raise BuildProfileError(
                f"Profile '{profile_name}' field 'cmake_preset' must be a non-empty string or null"
            )

    _normalize_extends(profile_data.get("extends"), profile_name)
    _ensure_str_dict(profile_data.get("cmake_flags"), f"{profile_name}.cmake_flags")
    _ensure_str_dict(profile_data.get("cmake_env"), f"{profile_name}.cmake_env")
    features = _ensure_bool_dict(profile_data.get("features"), f"{profile_name}.features")
    for feature_name in sorted(features):
        if feature_name not in feature_flags:
            raise BuildProfileError(
                f"Profile '{profile_name}' references unknown feature '{feature_name}'"
            )

    locked_features = _ensure_str_list(
        profile_data.get("locked_features"), f"{profile_name}.locked_features"
    )
    for feature_name in locked_features:
        if feature_name not in feature_flags:
            raise BuildProfileError(
                f"Profile '{profile_name}' locks unknown feature '{feature_name}'"
            )
    _ensure_str_list(profile_data.get("locked_flags"), f"{profile_name}.locked_flags")
    if "allowed_overrides" in profile_data and profile_data["allowed_overrides"] is not None:
        _ensure_str_list(
            profile_data["allowed_overrides"], f"{profile_name}.allowed_overrides"
        )

    auto_trim = profile_data.get("auto_trim")
    if auto_trim is not None:
        if not isinstance(auto_trim, dict):
            raise BuildProfileError(f"Profile '{profile_name}' field 'auto_trim' must be a JSON object")
        bad_trim_keys = sorted(set(auto_trim) - kAllowedAutoTrimKeys)
        if bad_trim_keys:
            raise BuildProfileError(
                f"Profile '{profile_name}.auto_trim' has unknown keys: {', '.join(bad_trim_keys)}"
            )
        if "enabled" in auto_trim and not isinstance(auto_trim["enabled"], bool):
            raise BuildProfileError(f"Profile '{profile_name}.auto_trim.enabled' must be a boolean")
        if "target" in auto_trim and auto_trim["target"] not in ("web", "android", "ios", "desktop"):
            raise BuildProfileError(
                f"Profile '{profile_name}.auto_trim.target' must be web, android, ios, or desktop"
            )
        if "manifest" in auto_trim and not isinstance(auto_trim["manifest"], str):
            raise BuildProfileError(f"Profile '{profile_name}.auto_trim.manifest' must be a string")

    targets = profile_data.get("targets")
    if targets is not None:
        if not isinstance(targets, dict):
            raise BuildProfileError(f"Profile '{profile_name}' field 'targets' must be a JSON object")
        for target_name, target_entry in sorted(targets.items()):
            if not isinstance(target_name, str) or not kProfileNamePattern.match(target_name):
                raise BuildProfileError(
                    f"Profile '{profile_name}' has invalid target name: {target_name!r}"
                )
            if not isinstance(target_entry, dict):
                raise BuildProfileError(
                    f"Profile '{profile_name}.targets.{target_name}' must be a JSON object"
                )
            bad_target_keys = sorted(set(target_entry) - kAllowedTargetKeys)
            if bad_target_keys:
                raise BuildProfileError(
                    f"Profile '{profile_name}.targets.{target_name}' has unknown keys: "
                    + ", ".join(bad_target_keys)
                )
            if "build_type" in target_entry and not isinstance(target_entry["build_type"], str):
                raise BuildProfileError(
                    f"Profile '{profile_name}.targets.{target_name}.build_type' must be a string"
                )
            if "cmake_preset" in target_entry and target_entry["cmake_preset"] is not None:
                if (
                    not isinstance(target_entry["cmake_preset"], str)
                    or not target_entry["cmake_preset"].strip()
                ):
                    raise BuildProfileError(
                        f"Profile '{profile_name}.targets.{target_name}.cmake_preset' "
                        "must be a non-empty string or null"
                    )
            _ensure_str_dict(
                target_entry.get("cmake_flags"),
                f"{profile_name}.targets.{target_name}.cmake_flags",
            )
            _ensure_str_dict(
                target_entry.get("cmake_env"),
                f"{profile_name}.targets.{target_name}.cmake_env",
            )
            target_features = _ensure_bool_dict(
                target_entry.get("features"),
                f"{profile_name}.targets.{target_name}.features",
            )
            for feature_name in sorted(target_features):
                if feature_name not in feature_flags:
                    raise BuildProfileError(
                        f"Profile '{profile_name}.targets.{target_name}' "
                        f"references unknown feature '{feature_name}'"
                    )


def _compute_inheritance_chain(
    profile_name: str,
    profiles: Mapping[str, Mapping[str, object]],
    visiting: Optional[List[str]] = None,
    resolved_cache: Optional[Dict[str, List[str]]] = None,
) -> List[str]:
    if profile_name not in profiles:
        raise BuildProfileError(f"Unknown build profile: '{profile_name}'")
    if resolved_cache is not None and profile_name in resolved_cache:
        return list(resolved_cache[profile_name])
    active_stack = list(visiting) if visiting is not None else []
    if profile_name in active_stack:
        cycle_start = active_stack.index(profile_name)
        cycle_path = " -> ".join([*active_stack[cycle_start:], profile_name])
        raise BuildProfileError(f"Inheritance cycle detected: {cycle_path}")
    active_stack.append(profile_name)
    parents = _normalize_extends(profiles[profile_name].get("extends"), profile_name)
    chain: List[str] = []
    seen: Set[str] = set()
    for parent_name in parents:
        if parent_name not in profiles:
            raise BuildProfileError(
                f"Profile '{profile_name}' extends unknown profile '{parent_name}'"
            )
        for ancestor in _compute_inheritance_chain(
            parent_name, profiles, visiting=active_stack, resolved_cache=resolved_cache
        ):
            if ancestor not in seen:
                chain.append(ancestor)
                seen.add(ancestor)
    if profile_name not in seen:
        chain.append(profile_name)
    if resolved_cache is not None:
        resolved_cache[profile_name] = list(chain)
    return chain


def _parse_overrides(raw_overrides: Sequence[str]) -> Dict[str, str]:
    parsed: Dict[str, str] = {}
    for item in raw_overrides:
        if "=" not in item:
            raise BuildProfileError(f"Override must use KEY=VALUE syntax, got {item!r}")
        key, value = item.split("=", 1)
        key = key.strip()
        if not kFlagNamePattern.match(key):
            raise BuildProfileError(f"Invalid override key: {key!r}")
        if "\n" in value or "\r" in value or "\x00" in value:
            raise BuildProfileError(f"Unsafe control character in override '{key}'")
        parsed[key] = value
    return parsed


def validate_catalog(
    catalog: Mapping[str, object],
    cmake_presets_path: Optional[Path] = None,
) -> Dict[str, object]:
    feature_flags = catalog["feature_flags"]
    profiles = catalog["profiles"]
    assert isinstance(feature_flags, dict)
    assert isinstance(profiles, dict)

    for profile_name in sorted(profiles):
        _validate_profile_schema(profile_name, profiles[profile_name], feature_flags)

    resolved_cache: Dict[str, List[str]] = {}
    for profile_name in sorted(profiles):
        _compute_inheritance_chain(profile_name, profiles, resolved_cache=resolved_cache)

    known_presets: Optional[Set[str]] = None
    if cmake_presets_path is not None:
        known_presets = load_cmake_preset_names(cmake_presets_path)
        for profile_name in sorted(profiles):
            profile_data = profiles[profile_name]
            preset_name = profile_data.get("cmake_preset")
            if isinstance(preset_name, str) and preset_name not in known_presets:
                raise BuildProfileError(
                    f"Profile '{profile_name}' references unknown CMake preset '{preset_name}'"
                )
            targets = profile_data.get("targets") or {}
            for target_name, target_entry in sorted(targets.items()):
                target_preset = target_entry.get("cmake_preset")
                if isinstance(target_preset, str) and target_preset not in known_presets:
                    raise BuildProfileError(
                        f"Profile '{profile_name}.targets.{target_name}' references "
                        f"unknown CMake preset '{target_preset}'"
                    )

    concrete_profiles = sorted(
        name for name, data in profiles.items() if not data.get("abstract", False)
    )
    abstract_profiles = sorted(
        name for name, data in profiles.items() if data.get("abstract", False)
    )
    return {
        "ok": True,
        "profile_count": len(profiles),
        "concrete_profiles": concrete_profiles,
        "abstract_profiles": abstract_profiles,
        "presets_checked": cmake_presets_path.as_posix() if cmake_presets_path else None,
    }


def resolve_profile(
    catalog: Mapping[str, object],
    profile_name: str,
    target: Optional[str] = None,
    overrides: Sequence[str] = (),
    allow_abstract: bool = False,
    cmake_presets_path: Optional[Path] = None,
) -> Dict[str, object]:
    validate_catalog(catalog, cmake_presets_path=cmake_presets_path)
    feature_flags = catalog["feature_flags"]
    profiles = catalog["profiles"]
    assert isinstance(feature_flags, dict)
    assert isinstance(profiles, dict)

    chain = _compute_inheritance_chain(profile_name, profiles)
    leaf = profiles[profile_name]
    if leaf.get("abstract", False) and not allow_abstract:
        raise BuildProfileError(
            f"Profile '{profile_name}' is abstract and cannot be resolved directly"
        )

    description = ""
    build_type: Optional[str] = None
    cmake_preset: Optional[str] = None
    features: Dict[str, bool] = {}
    cmake_flags: Dict[str, str] = {}
    cmake_env: Dict[str, str] = {}
    targets: Dict[str, Dict[str, object]] = {}
    locked_features: Set[str] = set()
    locked_flags: Set[str] = set()
    allowed_overrides: Optional[Set[str]] = None
    auto_trim: Dict[str, object] = {}

    for step_name in chain:
        step = profiles[step_name]
        if "description" in step:
            description = step["description"]
        if "build_type" in step:
            build_type = step["build_type"]
        if "cmake_preset" in step:
            cmake_preset = step["cmake_preset"]
        features.update(_ensure_bool_dict(step.get("features"), f"{step_name}.features"))
        cmake_flags.update(_ensure_str_dict(step.get("cmake_flags"), f"{step_name}.cmake_flags"))
        cmake_env.update(_ensure_str_dict(step.get("cmake_env"), f"{step_name}.cmake_env"))
        if isinstance(step.get("auto_trim"), dict):
            auto_trim.update(step["auto_trim"])
        locked_features.update(step.get("locked_features", ()))
        locked_flags.update(step.get("locked_flags", ()))
        if "allowed_overrides" in step:
            if step["allowed_overrides"] is None:
                allowed_overrides = None
            else:
                step_allowed = set(step["allowed_overrides"])
                allowed_overrides = (
                    step_allowed
                    if allowed_overrides is None
                    else (allowed_overrides & step_allowed)
                )
        for target_name, target_entry in (step.get("targets") or {}).items():
            merged_target = targets.setdefault(
                target_name,
                {"build_type": None, "cmake_preset": None, "features": {}, "cmake_flags": {}, "cmake_env": {}},
            )
            if "build_type" in target_entry:
                merged_target["build_type"] = target_entry["build_type"]
            if "cmake_preset" in target_entry:
                merged_target["cmake_preset"] = target_entry["cmake_preset"]
            merged_target["features"].update(target_entry.get("features", {}))
            merged_target["cmake_flags"].update(target_entry.get("cmake_flags", {}))
            merged_target["cmake_env"].update(target_entry.get("cmake_env", {}))

    selected_target: Optional[str] = None
    if target is not None:
        if target not in targets:
            available = ", ".join(sorted(targets)) or "(none)"
            raise BuildProfileError(
                f"Profile '{profile_name}' does not define target '{target}'. Available: {available}"
            )
        selected_target = target
        target_data = targets[target]
        if target_data["build_type"] is not None:
            build_type = target_data["build_type"]
        if target_data["cmake_preset"] is not None:
            cmake_preset = target_data["cmake_preset"]
        features.update(target_data["features"])
        cmake_flags.update(target_data["cmake_flags"])
        cmake_env.update(target_data["cmake_env"])

    parsed_overrides = _parse_overrides(overrides)
    for override_key, override_value in sorted(parsed_overrides.items()):
        if allowed_overrides is not None and override_key not in allowed_overrides:
            raise BuildProfileError(
                f"Override '{override_key}' is not permitted by profile '{profile_name}'"
            )
        if override_key in feature_flags:
            if override_key in locked_features:
                raise BuildProfileError(
                    f"Feature '{override_key}' is locked by profile '{profile_name}'"
                )
            features[override_key] = _parse_bool_string(override_value, override_key)
        else:
            if override_key in locked_flags:
                raise BuildProfileError(
                    f"CMake flag '{override_key}' is locked by profile '{profile_name}'"
                )
            cmake_flags[override_key] = override_value

    effective_flags: Dict[str, str] = {}
    for feature_name in sorted(features):
        mapped_flag = feature_flags[feature_name]
        effective_flags[mapped_flag] = "ON" if features[feature_name] else "OFF"
    for flag_name, flag_value in sorted(cmake_flags.items()):
        effective_flags[flag_name] = flag_value
    if build_type is not None:
        effective_flags["CMAKE_BUILD_TYPE"] = build_type

    return {
        "name": profile_name,
        "description": description,
        "abstract": bool(leaf.get("abstract", False)),
        "inheritance_chain": chain,
        "target": selected_target,
        "available_targets": sorted(targets),
        "build_type": build_type,
        "cmake_preset": cmake_preset,
        "features": dict(sorted(features.items())),
        "cmake_flags": dict(sorted(effective_flags.items())),
        "cmake_env": dict(sorted(cmake_env.items())),
        "locked_features": sorted(locked_features),
        "locked_flags": sorted(locked_flags),
        "auto_trim": dict(sorted(auto_trim.items())),
    }


def format_cmake_args(
    resolved: Mapping[str, object],
    include_preset: bool = False,
) -> List[str]:
    args: List[str] = []
    preset_name = resolved.get("cmake_preset")
    if include_preset and isinstance(preset_name, str) and preset_name:
        args.extend(["--preset", preset_name])
    cmake_flags = resolved["cmake_flags"]
    assert isinstance(cmake_flags, dict)
    for flag_name, flag_value in sorted(cmake_flags.items()):
        args.append(f"-D{flag_name}={flag_value}")
    return args


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Named cross-platform build profile resolver for Lucia Engine."
    )
    parser.add_argument(
        "--profiles",
        type=Path,
        default=kDefaultProfilesPath,
        help="Path to the profile catalog JSON file.",
    )
    parser.add_argument(
        "--cmake-presets",
        type=Path,
        default=None,
        help="Optional path to CMakePresets.json for preset-name validation.",
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    list_parser = subparsers.add_parser("list", help="List available build profiles.")
    list_parser.add_argument("--include-abstract", action="store_true")
    list_parser.add_argument("--json", action="store_true")

    resolve_parser = subparsers.add_parser("resolve", help="Resolve a build profile.")
    resolve_parser.add_argument("name", help="Profile name.")
    resolve_parser.add_argument("--target", default=None, help="Target platform key.")
    resolve_parser.add_argument(
        "--override",
        action="append",
        default=[],
        help="Feature or CMake flag override in KEY=VALUE form (repeatable).",
    )
    resolve_parser.add_argument("--allow-abstract", action="store_true")

    validate_parser = subparsers.add_parser("validate", help="Validate the profile catalog.")
    validate_parser.add_argument("--json", action="store_true")

    args_parser = subparsers.add_parser(
        "cmake-args", help="Emit deterministic CMake configure arguments for a profile."
    )
    args_parser.add_argument("name", help="Profile name.")
    args_parser.add_argument("--target", default=None, help="Target platform key.")
    args_parser.add_argument(
        "--override",
        action="append",
        default=[],
        help="Feature or CMake flag override in KEY=VALUE form (repeatable).",
    )
    args_parser.add_argument("--include-preset", action="store_true")
    args_parser.add_argument("--format", choices=("cli", "json", "lines"), default="cli")
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    try:
        catalog = load_catalog(args.profiles)
        presets_path = args.cmake_presets
        if args.command == "validate":
            summary = validate_catalog(catalog, cmake_presets_path=presets_path)
            if args.json:
                print(json.dumps(summary, indent=2, sort_keys=True))
            else:
                print(
                    f"Validated {summary['profile_count']} profiles "
                    f"({len(summary['concrete_profiles'])} concrete, "
                    f"{len(summary['abstract_profiles'])} abstract)"
                )
            return 0

        if args.command == "list":
            validate_catalog(catalog, cmake_presets_path=presets_path)
            profiles = catalog["profiles"]
            assert isinstance(profiles, dict)
            entries = []
            for profile_name in sorted(profiles):
                entry = profiles[profile_name]
                is_abstract = bool(entry.get("abstract", False))
                if is_abstract and not args.include_abstract:
                    continue
                entries.append(
                    {
                        "name": profile_name,
                        "abstract": is_abstract,
                        "description": entry.get("description", ""),
                        "targets": sorted((entry.get("targets") or {}).keys()),
                    }
                )
            if args.json:
                print(json.dumps(entries, indent=2, sort_keys=True))
            else:
                for entry in entries:
                    suffix = " (abstract)" if entry["abstract"] else ""
                    print(f"{entry['name']}{suffix}: {entry['description']}")
            return 0

        if args.command == "resolve":
            resolved = resolve_profile(
                catalog=catalog,
                profile_name=args.name,
                target=args.target,
                overrides=args.override,
                allow_abstract=args.allow_abstract,
                cmake_presets_path=presets_path,
            )
            print(json.dumps(resolved, indent=2, sort_keys=True))
            return 0

        if args.command == "cmake-args":
            resolved = resolve_profile(
                catalog=catalog,
                profile_name=args.name,
                target=args.target,
                overrides=args.override,
                cmake_presets_path=presets_path,
            )
            cli_args = format_cmake_args(resolved, include_preset=args.include_preset)
            if args.format == "json":
                print(json.dumps(cli_args, indent=2))
            elif args.format == "lines":
                print("\n".join(cli_args))
            else:
                print(" ".join(cli_args))
            return 0

        raise BuildProfileError(f"Unsupported command: {args.command}")
    except (BuildProfileError, json.JSONDecodeError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
