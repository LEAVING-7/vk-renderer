#!/usr/bin/env python3
"""Structural validation for the generated feature-test GLBs.

Uses only the Python standard library. Run after generate.py:
  python tools/feature_scene/validate.py [--dir assets/feature_test]
"""

from __future__ import annotations

import argparse
import collections
import json
import struct
import sys
from pathlib import Path


def read_glb(path: Path) -> tuple[dict, bytes]:
    data = path.read_bytes()
    if data[:4] != b"glTF":
        raise AssertionError(f"{path.name}: not a GLB")
    version, total = struct.unpack_from("<II", data, 4)
    if version != 2 or total != len(data):
        raise AssertionError(f"{path.name}: unexpected GLB header")
    json_len, json_type = struct.unpack_from("<II", data, 12)
    if json_type != 0x4E4F534A:
        raise AssertionError(f"{path.name}: first chunk is not JSON")
    doc = json.loads(data[20 : 20 + json_len])
    bin_offset = 20 + json_len
    bin_chunk = b""
    if bin_offset + 8 <= len(data):
        bin_len, bin_type = struct.unpack_from("<II", data, bin_offset)
        if bin_type == 0x004E4942:
            bin_chunk = data[bin_offset + 8 : bin_offset + 8 + bin_len]
    return doc, bin_chunk


def light_counts(doc: dict) -> collections.Counter:
    lights = doc.get("extensions", {}).get("KHR_lights_punctual", {}).get("lights", [])
    return collections.Counter(light.get("type") for light in lights)


def animations(doc: dict) -> list[dict]:
    return doc.get("animations", [])


class Report:
    def __init__(self) -> None:
        self.errors: list[str] = []

    def check(self, condition: bool, message: str) -> None:
        if not condition:
            self.errors.append(message)


def check_common(name: str, doc: dict, bin_chunk: bytes, report: Report) -> None:
    where = f"{name}: "
    report.check(doc.get("asset", {}).get("version") == "2.0", where + "asset.version != 2.0")
    report.check(len(doc.get("cameras", [])) == 1, where + "expected exactly one camera")
    report.check(
        "KHR_lights_punctual" in doc.get("extensionsUsed", []),
        where + "missing KHR_lights_punctual in extensionsUsed",
    )
    lights = doc.get("extensions", {}).get("KHR_lights_punctual", {}).get("lights", [])
    light_nodes = [
        node for node in doc.get("nodes", []) if "KHR_lights_punctual" in node.get("extensions", {})
    ]
    report.check(len(lights) == len(light_nodes), where + "not every light is attached to a node")
    report.check(light_counts(doc).get("directional", 0) >= 1, where + "no directional light")
    for i, light in enumerate(lights):
        report.check(light.get("intensity", 1.0) > 0.0, where + f"lights[{i}] has zero intensity")
        if light.get("type") in ("point", "spot"):
            report.check(float(light.get("range", 0.0)) > 0.0, where + f"lights[{i}] lacks a range")
        if light.get("type") == "spot":
            spot = light.get("spot", {})
            report.check(
                spot.get("innerConeAngle", 0.0) <= spot.get("outerConeAngle", 0.0),
                where + f"lights[{i}] inner cone exceeds outer cone",
            )
    # Any textures must be embedded PNGs (scenes without textures are fine).
    images = doc.get("images", [])
    report.check(
        all(image.get("mimeType") == "image/png" for image in images),
        where + "all images must be PNG",
    )
    report.check(
        all("bufferView" in image and "uri" not in image for image in images),
        where + "all images must be embedded in the GLB",
    )
    for i, image in enumerate(images):
        view = doc["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        report.check(
            bin_chunk[start : start + 8] == b"\x89PNG\r\n\x1a\n",
            where + f"images[{i}] payload does not start with a PNG signature",
        )
    # Every primitive should reference a valid material and attributes.
    for mi, mesh in enumerate(doc.get("meshes", [])):
        for pi, primitive in enumerate(mesh.get("primitives", [])):
            for attr in ("POSITION", "NORMAL"):
                report.check(
                    attr in primitive.get("attributes", {}),
                    where + f"meshes[{mi}].primitives[{pi}] lacks {attr}",
                )
            report.check(
                primitive.get("material") is not None
                and primitive["material"] < len(doc.get("materials", [])),
                where + f"meshes[{mi}].primitives[{pi}] has an invalid material",
            )


def validate_materials(doc: dict, report: Report) -> None:
    where = "materials.glb: "
    required = {
        "KHR_materials_clearcoat",
        "KHR_materials_emissive_strength",
        "KHR_materials_ior",
        "KHR_materials_specular",
        "KHR_materials_transmission",
        "KHR_materials_unlit",
    }
    used = set(doc.get("extensionsUsed", []))
    for ext in required:
        report.check(ext in used, where + f"missing extension {ext}")
    materials = {m["name"]: m for m in doc.get("materials", [])}
    report.check(
        any(m.get("alphaMode") == "MASK" and m.get("doubleSided") for m in materials.values()),
        where + "no double-sided alpha MASK material",
    )
    report.check(
        any(m.get("alphaMode") == "BLEND" for m in materials.values()),
        where + "no alpha BLEND material",
    )
    textured = materials.get("Mat_M05_TexturedPBR", {})
    pbr = textured.get("pbrMetallicRoughness", {})
    report.check("baseColorTexture" in pbr, where + "M05 lacks baseColorTexture")
    report.check("metallicRoughnessTexture" in pbr, where + "M05 lacks metallicRoughnessTexture")
    report.check("normalTexture" in textured, where + "M05 lacks normalTexture")
    report.check("occlusionTexture" in textured, where + "M05 lacks occlusionTexture")
    report.check(
        pbr.get("metallicRoughnessTexture", {}).get("index")
        == textured.get("occlusionTexture", {}).get("index"),
        where + "M05 ORM textures are not packed into one image",
    )
    m05_prim = next(
        (
            m
            for m in doc.get("materials", [])
            if m["name"] == "Mat_M05_TexturedPBR"
        ),
        None,
    )
    report.check(m05_prim is not None, where + "M05 material missing")
    emissive = materials.get("Mat_M10_Emissive", {})
    report.check(
        emissive.get("extensions", {})
        .get("KHR_materials_emissive_strength", {})
        .get("emissiveStrength")
        == 8.0,
        where + "M10 emissive strength is not 8",
    )
    report.check(
        "emissiveTexture" in emissive, where + "M10 lacks emissiveTexture"
    )
    glass = materials.get("Mat_M04_Transmission", {})
    report.check(
        glass.get("extensions", {}).get("KHR_materials_transmission", {}).get("transmissionFactor")
        >= 0.999,
        where + "M04 transmission factor missing",
    )
    coat_values = [
        m.get("extensions", {}).get("KHR_materials_clearcoat", {}).get("clearcoatFactor", 0.0)
        for m in materials.values()
    ]
    report.check(max(coat_values) >= 0.999, where + "no full clearcoat material")
    spec_factors = [
        m.get("extensions", {}).get("KHR_materials_specular", {}).get("specularFactor", 1.0)
        for m in materials.values()
    ]
    report.check(0.0 in spec_factors and 1.0 in spec_factors, where + "specular factor sweep incomplete")
    unlit = [
        m
        for m in materials.values()
        if "KHR_materials_unlit" in m.get("extensions", {})
    ]
    report.check(len(unlit) >= 2, where + "expected unlit labels and M09")
    metal_mats = [m for m in materials if m.startswith("Mat_M01_M")]
    report.check(len(metal_mats) == 25, where + f"expected 25 metal/rough materials, got {len(metal_mats)}")
    report.check(len(doc.get("images", [])) == 6, where + "expected six embedded PNG textures")
    report.check(
        light_counts(doc) == collections.Counter({"directional": 1, "point": 1}),
        where + f"unexpected light counts {light_counts(doc)}",
    )


def validate_geometry(doc: dict, report: Report) -> None:
    where = "geometry.glb: "
    node_mesh_counts = collections.Counter(
        node["mesh"] for node in doc.get("nodes", []) if "mesh" in node
    )
    report.check(
        any(count == 12 for count in node_mesh_counts.values()),
        where + "no mesh shared by 12 nodes",
    )
    report.check(
        any(
            "scale" in node and any(axis < 0.0 for axis in node["scale"])
            for node in doc.get("nodes", [])
        ),
        where + "no node with negative scale",
    )
    report.check(
        any(len(mesh.get("primitives", [])) >= 4 for mesh in doc.get("meshes", [])),
        where + "no mesh with 4+ material primitives",
    )
    report.check(
        any("G06_ThinFence" == node.get("name") for node in doc.get("nodes", [])),
        where + "G06 thin fence node missing",
    )


def validate_lighting(doc: dict, bin_chunk: bytes, report: Report) -> None:
    where = "lighting.glb: "
    counts = light_counts(doc)
    report.check(
        counts == collections.Counter({"directional": 1, "point": 47, "spot": 3}),
        where + f"unexpected light counts {counts}",
    )
    lights = doc["extensions"]["KHR_lights_punctual"]["lights"]
    overflow = [light for light in lights if light.get("name", "").startswith("L05_Overflow_")]
    report.check(len(overflow) == 40, where + f"expected 40 overflow lights, got {len(overflow)}")
    spots = [light for light in lights if light.get("type") == "spot"]
    report.check(
        len({round(light["spot"]["outerConeAngle"], 5) for light in spots}) == 3,
        where + "spot lights do not cover three distinct cone pairs",
    )
    range_light = next((light for light in lights if light.get("name") == "L04_RangePoint"), None)
    report.check(
        range_light is not None and abs(range_light.get("range", 0.0) - 3.5) < 1e-4,
        where + "L04 range must be 3.5 m",
    )
    report.check(
        not any(image.get("mimeType") != "image/png" for image in doc.get("images", [])),
        where + "non-PNG image",
    )
    report.check(len(bin_chunk) > 0, where + "missing binary chunk")


def validate_shadows_post(doc: dict, report: Report) -> None:
    where = "shadows_post.glb: "
    camera = doc["cameras"][0]["perspective"]
    report.check(camera["znear"] >= 2.49, where + "near plane was not raised for cascade 0")
    report.check(
        light_counts(doc) == collections.Counter({"directional": 1}),
        where + f"unexpected light counts {light_counts(doc)}",
    )
    materials = doc.get("materials", [])
    strengths = [
        m.get("extensions", {})
        .get("KHR_materials_emissive_strength", {})
        .get("emissiveStrength")
        for m in materials
    ]
    report.check(
        strengths.count(32.0) == 1 and strengths.count(2.0) == 1,
        where + "bloom ladder 2..32 is incomplete",
    )
    names = {node.get("name") for node in doc.get("nodes", [])}
    for required in ("S01_Pillar_0_0", "S01_Pillar_4_1", "P04_Bar_00", "P02_Bridge"):
        report.check(required in names, where + f"missing node {required}")


def validate_animation(doc: dict, report: Report) -> None:
    where = "animation.glb: "
    clips = animations(doc)
    report.check(len(clips) == 1, where + f"expected one animation, got {len(clips)}")
    if not clips:
        return
    clip = clips[0]
    report.check(clip.get("name") == "FeatureLoop", where + f"unexpected clip name {clip.get('name')}")
    paths = collections.Counter(
        channel["target"]["path"] for channel in clip.get("channels", [])
    )
    report.check(paths.get("translation", 0) == 1, where + "expected one translation channel")
    report.check(paths.get("rotation", 0) == 2, where + "expected two rotation channels")
    report.check(paths.get("scale", 0) == 1, where + "expected one scale channel")
    report.check(len(clip.get("channels", [])) == 4, where + "expected exactly four channels")
    for sampler in clip.get("samplers", []):
        accessor = doc["accessors"][sampler["input"]]
        report.check(
            accessor["count"] >= 100 and abs(accessor["max"][0] - 4.0) < 1e-3,
            where + "animation input is not a 121-sample 4.0 s timeline",
        )
    nodes = doc.get("nodes", [])
    pivot = next((n for n in nodes if n.get("name") == "A04_PendulumPivot"), None)
    report.check(pivot is not None and len(pivot.get("children", [])) == 2, where + "pendulum pivot hierarchy broken")
    targets = {channel["target"]["node"] for channel in clip.get("channels", [])}
    report.check(
        any(n.get("name") == "A04_PendulumPivot" and i in targets for i, n in enumerate(nodes)),
        where + "pendulum pivot is not animated",
    )
    report.check(
        light_counts(doc) == collections.Counter({"directional": 1, "point": 1}),
        where + f"unexpected light counts {light_counts(doc)}",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", default="assets/feature_test")
    args = parser.parse_args()
    root = Path(args.dir)
    checks = {
        "materials": lambda d, b, r: validate_materials(d, r),
        "geometry": lambda d, b, r: validate_geometry(d, r),
        "lighting": lambda d, b, r: validate_lighting(d, b, r),
        "shadows_post": lambda d, b, r: validate_shadows_post(d, r),
        "animation": lambda d, b, r: validate_animation(d, r),
    }
    report = Report()
    for name, specific in checks.items():
        path = root / f"{name}.glb"
        if not path.is_file():
            report.errors.append(f"{name}.glb: file missing at {path}")
            continue
        doc, bin_chunk = read_glb(path)
        current = Report()
        check_common(name, doc, bin_chunk, current)
        specific(doc, bin_chunk, current)
        report.errors.extend(current.errors)
        status = "ok" if not current.errors else f"{len(current.errors)} errors"
        print(f"[validate] {name}.glb: {status} ({path.stat().st_size // 1024} KiB)")
    if report.errors:
        for error in report.errors:
            print(f"[validate] ERROR: {error}", file=sys.stderr)
        return 1
    print("[validate] all feature-test GLBs passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
