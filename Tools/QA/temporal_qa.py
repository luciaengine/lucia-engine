#!/usr/bin/env python3
"""Automated CPU temporal and geometry QA checker for rendered sequences.

Reads a JSON sequence description (Python 3.9+ standard library only) and reports:
  - frame-to-frame temporal luminance jumps and isolated single-frame flicker spikes;
  - frame-to-frame temporal motion-energy spikes;
  - camera-to-entity AABB interpenetration / clipping bounds;
  - overlapping entity AABB heuristics (minimum penetration depth and 3D IoU);
  - non-monotonic or duplicate frame indices.

Exit codes:
  0: pass (no findings)
  1: fail (one or more QA findings)
  2: invalid input, schema violation, or I/O error
"""

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

Vec3 = Tuple[float, float, float]
Aabb = Tuple[Vec3, Vec3]


class ValidationError(ValueError):
    """Raised when input JSON or CLI arguments violate the QA schema."""


def _reject_non_finite_constant(token: str) -> Any:
    raise ValidationError(f"Non-finite JSON constant is not allowed: {token}")


def _require_finite_number(value: Any, label: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValidationError(f"{label} must be a finite number")
    result = float(value)
    if not math.isfinite(result):
        raise ValidationError(f"{label} must be finite")
    return result


def _require_vec3(value: Any, label: str) -> Vec3:
    if not isinstance(value, list) or len(value) != 3:
        raise ValidationError(f"{label} must be a 3-element array")
    return (
        _require_finite_number(value[0], f"{label}[0]"),
        _require_finite_number(value[1], f"{label}[1]"),
        _require_finite_number(value[2], f"{label}[2]"),
    )


def _require_aabb(min_raw: Any, max_raw: Any, label: str) -> Aabb:
    bounds_min = _require_vec3(min_raw, f"{label} min")
    bounds_max = _require_vec3(max_raw, f"{label} max")
    for axis_index in range(3):
        if bounds_min[axis_index] > bounds_max[axis_index]:
            raise ValidationError(
                f"{label} min[{axis_index}] ({bounds_min[axis_index]}) exceeds max[{axis_index}] ({bounds_max[axis_index]})"
            )
    return bounds_min, bounds_max


def _aabb_volume(box: Aabb) -> float:
    bounds_min, bounds_max = box
    return max(0.0, bounds_max[0] - bounds_min[0]) * max(0.0, bounds_max[1] - bounds_min[1]) * max(
        0.0, bounds_max[2] - bounds_min[2]
    )


def _aabb_overlap(box_a: Aabb, box_b: Aabb) -> Tuple[float, float, float]:
    """Returns (min_penetration_depth, intersection_volume, iou_3d)."""
    min_a, max_a = box_a
    min_b, max_b = box_b
    overlap_x = min(max_a[0], max_b[0]) - max(min_a[0], min_b[0])
    overlap_y = min(max_a[1], max_b[1]) - max(min_a[1], min_b[1])
    overlap_z = min(max_a[2], max_b[2]) - max(min_a[2], min_b[2])
    if overlap_x <= 0.0 or overlap_y <= 0.0 or overlap_z <= 0.0:
        return 0.0, 0.0, 0.0

    penetration = min(overlap_x, overlap_y, overlap_z)
    intersection_volume = overlap_x * overlap_y * overlap_z
    union_volume = _aabb_volume(box_a) + _aabb_volume(box_b) - intersection_volume
    iou = intersection_volume / union_volume if union_volume > 0.0 else 0.0
    return penetration, intersection_volume, iou


def _parse_camera_aabb(camera_raw: Any, frame_index: int) -> Optional[Aabb]:
    if camera_raw is None:
        return None
    if not isinstance(camera_raw, dict):
        raise ValidationError(f"frames[{frame_index}].camera must be an object")
    if "boundsMin" in camera_raw or "boundsMax" in camera_raw:
        if "boundsMin" not in camera_raw or "boundsMax" not in camera_raw:
            raise ValidationError(f"frames[{frame_index}].camera must define both boundsMin and boundsMax")
        return _require_aabb(
            camera_raw["boundsMin"],
            camera_raw["boundsMax"],
            f"frames[{frame_index}].camera.bounds",
        )
    if "position" in camera_raw:
        position = _require_vec3(camera_raw["position"], f"frames[{frame_index}].camera.position")
        near_clip = _require_finite_number(camera_raw.get("nearClip", 0.1), f"frames[{frame_index}].camera.nearClip")
        if near_clip <= 0.0:
            raise ValidationError(f"frames[{frame_index}].camera.nearClip must be positive")
        return (
            (position[0] - near_clip, position[1] - near_clip, position[2] - near_clip),
            (position[0] + near_clip, position[1] + near_clip, position[2] + near_clip),
        )
    raise ValidationError(f"frames[{frame_index}].camera requires boundsMin/boundsMax or position")


def _parse_entities(entities_raw: Any, frame_index: int) -> List[Dict[str, Any]]:
    if entities_raw is None:
        return []
    if not isinstance(entities_raw, list):
        raise ValidationError(f"frames[{frame_index}].entities must be a list")

    parsed: List[Dict[str, Any]] = []
    seen_ids = set()
    for entity_pos, raw in enumerate(entities_raw):
        if not isinstance(raw, dict):
            raise ValidationError(f"frames[{frame_index}].entities[{entity_pos}] must be an object")
        entity_id = raw.get("id")
        if not isinstance(entity_id, str) or not entity_id.strip():
            raise ValidationError(f"frames[{frame_index}].entities[{entity_pos}].id must be a non-empty string")
        if entity_id in seen_ids:
            raise ValidationError(f"frames[{frame_index}] contains duplicate entity id '{entity_id}'")
        seen_ids.add(entity_id)

        if "aabbMin" not in raw or "aabbMax" not in raw:
            raise ValidationError(f"frames[{frame_index}].entities[{entity_pos}] requires aabbMin and aabbMax")
        box = _require_aabb(raw["aabbMin"], raw["aabbMax"], f"frames[{frame_index}].entities[{entity_pos}].aabb")

        ignore_raw = raw.get("ignoreOverlapWith", [])
        if not isinstance(ignore_raw, list) or not all(isinstance(entry, str) for entry in ignore_raw):
            raise ValidationError(
                f"frames[{frame_index}].entities[{entity_pos}].ignoreOverlapWith must be a list of strings"
            )

        parsed.append(
            {
                "id": entity_id,
                "aabb": box,
                "allowOverlap": bool(raw.get("allowOverlap", False)),
                "allowCameraClip": bool(raw.get("allowCameraClip", False)),
                "ignoreOverlapWith": set(ignore_raw),
            }
        )
    return parsed


def _parse_thresholds(raw_thresholds: Dict[str, float]) -> Dict[str, float]:
    validated: Dict[str, float] = {}
    for key, value in raw_thresholds.items():
        numeric = _require_finite_number(value, f"threshold.{key}")
        if numeric < 0.0:
            raise ValidationError(f"threshold.{key} must be non-negative")
        validated[key] = numeric
    return validated


def analyze_sequence(data: Any, thresholds: Optional[Dict[str, float]] = None) -> Dict[str, Any]:
    """Analyzes a decoded sequence dict and returns a structured QA report dictionary."""
    if not isinstance(data, dict):
        raise ValidationError("Root JSON value must be an object")

    defaults = {
        "maxLuminanceJump": 0.15,
        "maxLuminancePop": 0.12,
        "maxMotionSpike": 0.35,
        "aabbPenetrationEpsilon": 1e-4,
        "overlapIouThreshold": 0.05,
    }
    if thresholds:
        defaults.update(thresholds)
    active_thresholds = _parse_thresholds(defaults)

    frames_raw = data.get("frames")
    if not isinstance(frames_raw, list) or len(frames_raw) == 0:
        raise ValidationError("Input JSON must contain a non-empty 'frames' array")

    parsed_frames: List[Dict[str, Any]] = []
    for position, frame_raw in enumerate(frames_raw):
        if not isinstance(frame_raw, dict):
            raise ValidationError(f"frames[{position}] must be an object")
        frame_index_raw = frame_raw.get("frameIndex", position)
        if isinstance(frame_index_raw, bool) or not isinstance(frame_index_raw, int):
            raise ValidationError(f"frames[{position}].frameIndex must be an integer")

        luminance: Optional[float] = None
        if "meanLuminance" in frame_raw and frame_raw["meanLuminance"] is not None:
            luminance = _require_finite_number(frame_raw["meanLuminance"], f"frames[{position}].meanLuminance")

        motion: Optional[float] = None
        if "motionEnergy" in frame_raw and frame_raw["motionEnergy"] is not None:
            motion = _require_finite_number(frame_raw["motionEnergy"], f"frames[{position}].motionEnergy")
            if motion < 0.0:
                raise ValidationError(f"frames[{position}].motionEnergy must be non-negative")

        parsed_frames.append(
            {
                "frameIndex": frame_index_raw,
                "meanLuminance": luminance,
                "motionEnergy": motion,
                "cameraAabb": _parse_camera_aabb(frame_raw.get("camera"), position),
                "entities": _parse_entities(frame_raw.get("entities"), position),
            }
        )

    findings: List[Dict[str, Any]] = []
    summary = {
        "totalFindings": 0,
        "luminanceSpikes": 0,
        "motionSpikes": 0,
        "cameraClips": 0,
        "entityOverlaps": 0,
        "sequenceErrors": 0,
    }
    max_luma_delta = 0.0
    max_motion_delta = 0.0
    max_camera_penetration = 0.0
    max_overlap_iou = 0.0

    for position in range(len(parsed_frames)):
        frame = parsed_frames[position]
        frame_index = frame["frameIndex"]

        if position > 0:
            prev_frame = parsed_frames[position - 1]
            if frame_index <= prev_frame["frameIndex"]:
                findings.append(
                    {
                        "kind": "frame_sequence_error",
                        "frameIndex": frame_index,
                        "previousFrameIndex": prev_frame["frameIndex"],
                        "message": "Frame index is not strictly increasing",
                    }
                )
                summary["sequenceErrors"] += 1

            if frame["meanLuminance"] is not None and prev_frame["meanLuminance"] is not None:
                luma_delta = abs(frame["meanLuminance"] - prev_frame["meanLuminance"])
                max_luma_delta = max(max_luma_delta, luma_delta)
                if luma_delta > active_thresholds["maxLuminanceJump"]:
                    findings.append(
                        {
                            "kind": "luminance_jump",
                            "frameIndex": frame_index,
                            "delta": round(luma_delta, 6),
                            "threshold": active_thresholds["maxLuminanceJump"],
                        }
                    )
                    summary["luminanceSpikes"] += 1

            if frame["motionEnergy"] is not None and prev_frame["motionEnergy"] is not None:
                motion_delta = abs(frame["motionEnergy"] - prev_frame["motionEnergy"])
                max_motion_delta = max(max_motion_delta, motion_delta)
                if motion_delta > active_thresholds["maxMotionSpike"]:
                    findings.append(
                        {
                            "kind": "motion_spike",
                            "frameIndex": frame_index,
                            "delta": round(motion_delta, 6),
                            "threshold": active_thresholds["maxMotionSpike"],
                        }
                    )
                    summary["motionSpikes"] += 1

        if 0 < position < len(parsed_frames) - 1:
            prev_luma = parsed_frames[position - 1]["meanLuminance"]
            curr_luma = frame["meanLuminance"]
            next_luma = parsed_frames[position + 1]["meanLuminance"]
            if prev_luma is not None and curr_luma is not None and next_luma is not None:
                baseline = 0.5 * (prev_luma + next_luma)
                pop_magnitude = abs(curr_luma - baseline)
                if pop_magnitude > active_thresholds["maxLuminancePop"]:
                    findings.append(
                        {
                            "kind": "luminance_pop_spike",
                            "frameIndex": frame_index,
                            "popMagnitude": round(pop_magnitude, 6),
                            "threshold": active_thresholds["maxLuminancePop"],
                        }
                    )
                    summary["luminanceSpikes"] += 1

        camera_aabb = frame["cameraAabb"]
        entities = frame["entities"]
        if camera_aabb is not None:
            for entity in entities:
                if entity["allowCameraClip"]:
                    continue
                penetration, volume, _ = _aabb_overlap(camera_aabb, entity["aabb"])
                if penetration > active_thresholds["aabbPenetrationEpsilon"]:
                    max_camera_penetration = max(max_camera_penetration, penetration)
                    findings.append(
                        {
                            "kind": "camera_aabb_clip",
                            "frameIndex": frame_index,
                            "entityId": entity["id"],
                            "penetrationDepth": round(penetration, 6),
                            "overlapVolume": round(volume, 6),
                        }
                    )
                    summary["cameraClips"] += 1

        for left_pos in range(len(entities)):
            entity_a = entities[left_pos]
            for right_pos in range(left_pos + 1, len(entities)):
                entity_b = entities[right_pos]
                if entity_a["allowOverlap"] or entity_b["allowOverlap"]:
                    continue
                if entity_b["id"] in entity_a["ignoreOverlapWith"] or entity_a["id"] in entity_b["ignoreOverlapWith"]:
                    continue
                penetration, volume, iou = _aabb_overlap(entity_a["aabb"], entity_b["aabb"])
                if (
                    penetration > active_thresholds["aabbPenetrationEpsilon"]
                    and iou >= active_thresholds["overlapIouThreshold"]
                ):
                    max_overlap_iou = max(max_overlap_iou, iou)
                    findings.append(
                        {
                            "kind": "entity_overlap",
                            "frameIndex": frame_index,
                            "entityA": entity_a["id"],
                            "entityB": entity_b["id"],
                            "penetrationDepth": round(penetration, 6),
                            "overlapVolume": round(volume, 6),
                            "iou3d": round(iou, 6),
                        }
                    )
                    summary["entityOverlaps"] += 1

    summary["totalFindings"] = len(findings)
    return {
        "schemaVersion": 1,
        "sequenceName": str(data.get("sequenceName", "unnamed")),
        "passed": len(findings) == 0,
        "frameCount": len(parsed_frames),
        "thresholds": active_thresholds,
        "summary": summary,
        "metrics": {
            "maxLuminanceDelta": round(max_luma_delta, 6),
            "maxMotionDelta": round(max_motion_delta, 6),
            "maxCameraPenetration": round(max_camera_penetration, 6),
            "maxEntityOverlapIou": round(max_overlap_iou, 6),
        },
        "findings": findings,
    }


def _emit_json(payload: Dict[str, Any], output_path: Optional[Path]) -> None:
    encoded = json.dumps(payload, indent=2, sort_keys=False) + "\n"
    if output_path is not None:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(encoded, encoding="utf-8")
    else:
        sys.stdout.write(encoded)


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Automated CPU temporal and geometry QA checker.")
    parser.add_argument("--input", required=True, help="Path to input sequence JSON file.")
    parser.add_argument("--output", default=None, help="Optional path for output JSON report.")
    parser.add_argument("--max-luminance-jump", type=float, default=0.15)
    parser.add_argument("--max-luminance-pop", type=float, default=0.12)
    parser.add_argument("--max-motion-spike", type=float, default=0.35)
    parser.add_argument("--aabb-penetration-epsilon", type=float, default=1e-4)
    parser.add_argument("--overlap-iou-threshold", type=float, default=0.05)
    args = parser.parse_args(argv)

    output_path = Path(args.output) if args.output else None
    try:
        input_path = Path(args.input)
        raw_text = input_path.read_text(encoding="utf-8")
        decoded = json.loads(raw_text, parse_constant=_reject_non_finite_constant)
        thresholds = {
            "maxLuminanceJump": args.max_luminance_jump,
            "maxLuminancePop": args.max_luminance_pop,
            "maxMotionSpike": args.max_motion_spike,
            "aabbPenetrationEpsilon": args.aabb_penetration_epsilon,
            "overlapIouThreshold": args.overlap_iou_threshold,
        }
        report = analyze_sequence(decoded, thresholds)
    except (OSError, json.JSONDecodeError, ValidationError) as error:
        error_report = {
            "schemaVersion": 1,
            "passed": False,
            "error": str(error),
        }
        if output_path is not None:
            output_path.parent.mkdir(parents=True, exist_ok=True)
            output_path.write_text(json.dumps(error_report, indent=2) + "\n", encoding="utf-8")
        sys.stderr.write(json.dumps(error_report, indent=2) + "\n")
        return 2

    _emit_json(report, output_path)
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
