"""Procedurally builds the engine feature-test GLB scenes with Blender.

Run headless:
  blender --background --factory-startup --python tools/feature_scene/generate.py -- \
      --out assets/feature_test

The script is the source of truth: it generates deterministic PNG textures,
meshes, PBR materials, cameras, KHR_lights_punctual lights and animation, then
exports self-contained GLB files ready for `vk_renderer --model`.
"""

from __future__ import annotations

import argparse
import math
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

import bpy
from mathutils import Vector

RAD = math.pi / 180.0
TAU = math.pi * 2.0


# ---------------------------------------------------------------------------
# Small math / PNG utilities
# ---------------------------------------------------------------------------


def clamp01(x: float) -> float:
    return 0.0 if x < 0.0 else 1.0 if x > 1.0 else x


def smoothstep(a: float, b: float, x: float) -> float:
    t = clamp01((x - a) / (b - a)) if b != a else (1.0 if x >= b else 0.0)
    return t * t * (3.0 - 2.0 * t)


def mix(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def rgba(r: float, g: float, b: float, a: float = 1.0) -> tuple[float, float, float, float]:
    return (clamp01(r), clamp01(g), clamp01(b), clamp01(a))


def write_png(path: Path, size: int, pixel_fn) -> None:
    """Writes an 8-bit RGBA PNG from pixel_fn(x, y, u, v) -> (r, g, b, a)."""
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        v = 1.0 - (y / max(size - 1, 1))
        for x in range(size):
            u = x / max(size - 1, 1)
            r, g, b, a = pixel_fn(x, y, u, v)
            rows.extend(
                (
                    int(round(clamp01(r) * 255.0)),
                    int(round(clamp01(g) * 255.0)),
                    int(round(clamp01(b) * 255.0)),
                    int(round(clamp01(a) * 255.0)),
                )
            )

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
        + chunk(b"IEND", b"")
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def _checker_base(x: int, y: int, u: float, v: float):
    cell = 32
    cx, cy = x // cell, y // cell
    light = (0.93, 0.89, 0.82)
    dark = (0.055, 0.16, 0.18)
    color = light if (cx + cy) % 2 == 0 else dark
    # Thin orange seams make UV orientation and mip filtering easy to read.
    if x % 64 < 2 or y % 64 < 2:
        color = (0.95, 0.44, 0.12)
    # Small contrasting dot in every light cell.
    lx, ly = x % cell, y % cell
    if (cx + cy) % 2 == 0 and (lx - 16) ** 2 + (ly - 16) ** 2 < 5 ** 2:
        color = (0.12, 0.42, 0.5)
    return rgba(*color)


def _normal_emboss(x: int, y: int, u: float, v: float):
    def height(a: float, b: float) -> float:
        return (
            0.55 * math.sin(TAU * 3.0 * a) * math.sin(TAU * 3.0 * b)
            + 0.25 * math.sin(TAU * 6.0 * (a + b))
            + 0.15 * math.cos(TAU * 10.0 * (a - b))
        )

    eps = 1.0 / 256.0
    dh_du = (height(u + eps, v) - height(u - eps, v)) / (2.0 * eps)
    dh_dv = (height(u, v + eps) - height(u, v - eps)) / (2.0 * eps)
    strength = 0.045
    nx, ny, nz = -dh_du * strength, -dh_dv * strength, 1.0
    inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
    nx, ny, nz = nx * inv, ny * inv, nz * inv
    return (nx * 0.5 + 0.5, ny * 0.5 + 0.5, nz * 0.5 + 0.5, 1.0)


def _orm(x: int, y: int, u: float, v: float):
    cell = 32
    cx, cy = x // cell, y // cell
    fx, fy = (x % cell) / cell, (y % cell) / cell
    edge = min(fx, 1.0 - fx, fy, 1.0 - fy)
    ao = 0.38 + 0.62 * smoothstep(0.0, 0.16, edge)
    rough = 0.2 + 0.55 * (0.5 + 0.5 * math.sin(TAU * 2.0 * u) * math.sin(TAU * 2.0 * v))
    metal = 0.92 if (cx + cy) % 2 == 0 else 0.04
    return (ao, rough, metal, 1.0)


def _emissive_grid(x: int, y: int, u: float, v: float):
    cell = 64
    fx = (x % cell) / cell - 0.5
    fy = (y % cell) / cell - 0.5
    cx, cy = x // cell, y // cell
    radius = math.sqrt(fx * fx + fy * fy)
    bar = abs(fx) < 0.035 or abs(fy) < 0.035
    ring = 0.16 < radius < 0.31 and (cx + cy) % 2 == 0
    core = radius < 0.09
    t = (cx + cy * 3) / 7.0
    base_col = (mix(0.05, 0.95, t), mix(0.65, 0.35, t), mix(0.95, 0.08, t))
    if ring or core:
        return rgba(base_col[0], base_col[1], base_col[2])
    if bar:
        return rgba(base_col[0] * 0.45, base_col[1] * 0.45, base_col[2] * 0.45)
    return rgba(0.015, 0.018, 0.025)


def _cutout_rgba(x: int, y: int, u: float, v: float):
    cell = 64
    cx, cy = x // cell, y // cell
    fx = (x % cell) / cell - 0.5
    fy = (y % cell) / cell - 0.5
    if (cx + cy) % 2 == 0:
        radius = math.sqrt(fx * fx + fy * fy)
        inside = 0.17 < radius < 0.43
    else:
        manhattan = abs(fx) + abs(fy)
        inside = 0.15 < manhattan < 0.44
    if (cx + cy) % 2 == 0:
        color = (0.98, 0.86, 0.68) if cy % 2 == 0 else (0.28, 0.86, 0.82)
    else:
        color = (0.98, 0.56, 0.16) if cy % 2 == 0 else (0.62, 0.86, 0.96)
    # Holes are alpha 0; RGB under them stays colored so bilinear edge pixels
    # are well-defined.
    return rgba(*color, 1.0 if inside else 0.0)


def _blend_rgba(x: int, y: int, u: float, v: float):
    t = clamp01(0.5 + 0.5 * math.sin(TAU * (u * 0.75 + v * 0.25)))
    base = (
        mix(0.12, 1.0, t),
        mix(0.5, 0.42, t),
        mix(0.98, 0.12, t),
    )
    stripes = 0.5 + 0.5 * math.sin((x + y) * TAU / 64.0)
    alpha = 0.3 + 0.38 * stripes
    return rgba(base[0], base[1], base[2], alpha)


TEXTURE_BUILDERS = {
    "checker_base.png": _checker_base,
    "normal_emboss.png": _normal_emboss,
    "orm.png": _orm,
    "emissive_grid.png": _emissive_grid,
    "cutout_rgba.png": _cutout_rgba,
    "blend_rgba.png": _blend_rgba,
}

TEXTURE_COLORSPACE = {
    "checker_base.png": "sRGB",
    "normal_emboss.png": "Non-Color",
    "orm.png": "Non-Color",
    "emissive_grid.png": "sRGB",
    "cutout_rgba.png": "sRGB",
    "blend_rgba.png": "sRGB",
}


def ensure_textures(work_dir: Path) -> None:
    for name, fn in TEXTURE_BUILDERS.items():
        write_png(work_dir / "textures" / name, 256, fn)


# ---------------------------------------------------------------------------
# Blender scene helpers
# ---------------------------------------------------------------------------

WORK_DIR = Path(tempfile.gettempdir())
_LABEL_MATERIAL = None
_OCCLUSION_GROUP = None


def reset_scene() -> None:
    global _LABEL_MATERIAL, _OCCLUSION_GROUP
    _LABEL_MATERIAL = None
    _OCCLUSION_GROUP = None
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 30
    scene.render.fps_base = 1.0
    scene.render.engine = "BLENDER_EEVEE"
    scene.unit_settings.system = "METRIC"


def load_image(name: str) -> bpy.types.Image:
    path = WORK_DIR / "textures" / name
    image = bpy.data.images.load(str(path), check_existing=True)
    image.colorspace_settings.name = TEXTURE_COLORSPACE[name]
    return image


def link_object(obj: bpy.types.Object) -> bpy.types.Object:
    bpy.context.scene.collection.objects.link(obj)
    return obj


def select_only(obj: bpy.types.Object) -> None:
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def apply_scale(obj: bpy.types.Object) -> None:
    select_only(obj)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)


def add_occlusion_group_node(node_tree):
    global _OCCLUSION_GROUP
    if _OCCLUSION_GROUP is None:
        group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        group.interface.new_socket(name="Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
        _OCCLUSION_GROUP = group
    node = node_tree.nodes.new("ShaderNodeGroup")
    node.node_tree = _OCCLUSION_GROUP
    node.name = "glTF Material Output"
    return node


def make_pbr(
    name: str,
    *,
    base=(0.8, 0.8, 0.8),
    metallic: float = 0.0,
    roughness: float = 0.5,
    ior: float = 1.5,
    specular_level: float = 0.5,
    coat: float = 0.0,
    coat_roughness: float = 0.03,
    emission=(0.0, 0.0, 0.0),
    emission_strength: float = 1.0,
    transmission: float = 0.0,
    double_sided: bool = False,
    base_tex: str | None = None,
    normal_tex: str | None = None,
    normal_strength: float = 1.0,
    orm_tex: str | None = None,
    emissive_tex: str | None = None,
    alpha_mode: str = "OPAQUE",
    alpha_cutoff: float = 0.5,
) -> bpy.types.Material:
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.use_backface_culling = not double_sided
    nt = mat.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*base, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["IOR"].default_value = ior
    bsdf.inputs["Specular IOR Level"].default_value = specular_level
    bsdf.inputs["Coat Weight"].default_value = coat
    bsdf.inputs["Coat Roughness"].default_value = coat_roughness
    bsdf.inputs["Emission Color"].default_value = (*emission, 1.0)
    bsdf.inputs["Emission Strength"].default_value = emission_strength
    bsdf.inputs["Transmission Weight"].default_value = transmission

    if base_tex is not None:
        image = load_image(base_tex)
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.name = "BaseColor"
        tex.image = image
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        if alpha_mode == "MASK":
            clip = nt.nodes.new("ShaderNodeMath")
            clip.operation = "GREATER_THAN"
            clip.inputs[1].default_value = alpha_cutoff
            nt.links.new(tex.outputs["Alpha"], clip.inputs[0])
            nt.links.new(clip.outputs[0], bsdf.inputs["Alpha"])
        elif alpha_mode == "BLEND":
            nt.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])

    if normal_tex is not None:
        image = load_image(normal_tex)
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.name = "Normal"
        tex.image = image
        normal = nt.nodes.new("ShaderNodeNormalMap")
        normal.inputs["Strength"].default_value = normal_strength
        nt.links.new(tex.outputs["Color"], normal.inputs["Color"])
        nt.links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])

    if orm_tex is not None:
        image = load_image(orm_tex)
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.name = "ORM"
        tex.image = image
        separate = nt.nodes.new("ShaderNodeSeparateColor")
        nt.links.new(tex.outputs["Color"], separate.inputs[0])
        nt.links.new(separate.outputs[1], bsdf.inputs["Roughness"])
        nt.links.new(separate.outputs[2], bsdf.inputs["Metallic"])
        occ = add_occlusion_group_node(nt)
        nt.links.new(separate.outputs[0], occ.inputs["Occlusion"])

    if emissive_tex is not None:
        image = load_image(emissive_tex)
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.name = "Emissive"
        tex.image = image
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])

    return mat


def make_unlit(name: str, color, *, base_tex: str | None = None) -> bpy.types.Material:
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.use_backface_culling = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    mix_node = nt.nodes.new("ShaderNodeMixShader")
    light_path = nt.nodes.new("ShaderNodeLightPath")
    emission = nt.nodes.new("ShaderNodeEmission")
    emission.inputs["Strength"].default_value = 1.0
    if base_tex is not None:
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = load_image(base_tex)
        nt.links.new(tex.outputs["Color"], emission.inputs["Color"])
    else:
        emission.inputs["Color"].default_value = (*color, 1.0)
    nt.links.new(light_path.outputs["Is Camera Ray"], mix_node.inputs[0])
    nt.links.new(emission.outputs[0], mix_node.inputs[1])
    nt.links.new(emission.outputs[0], mix_node.inputs[2])
    nt.links.new(mix_node.outputs[0], out.inputs["Surface"])
    return mat


def label_material() -> bpy.types.Material:
    global _LABEL_MATERIAL
    if _LABEL_MATERIAL is None:
        _LABEL_MATERIAL = make_unlit("Mat_Label_Unlit", (0.94, 0.93, 0.88))
    return _LABEL_MATERIAL


def assign(obj: bpy.types.Object, mat: bpy.types.Material) -> bpy.types.Object:
    obj.data.materials.clear()
    obj.data.materials.append(mat)
    return obj


def smooth(obj: bpy.types.Object, enabled: bool = True) -> bpy.types.Object:
    for poly in obj.data.polygons:
        poly.use_smooth = enabled
    return obj


def add_text(
    body: str,
    location,
    size: float = 0.12,
    *,
    mat: bpy.types.Material | None = None,
    rotation=(math.pi / 2.0, 0.0, 0.0),
    align_x: str = "CENTER",
    align_y: str = "CENTER",
    name: str | None = None,
) -> bpy.types.Object:
    bpy.ops.object.text_add(location=location, rotation=rotation)
    obj = bpy.context.object
    obj.name = name or f"Label_{body}"
    obj.data.body = body
    obj.data.size = size
    obj.data.align_x = align_x
    obj.data.align_y = align_y
    obj.data.extrude = 0.0
    obj.data.materials.append(mat or label_material())
    select_only(obj)
    bpy.ops.object.convert(target="MESH")
    obj = bpy.context.object
    return obj


def add_uv_sphere(
    name: str,
    location,
    radius: float,
    mat: bpy.types.Material,
    *,
    segments: int = 40,
    rings: int = 20,
    is_smooth: bool = True,
) -> bpy.types.Object:
    bpy.ops.mesh.primitive_uv_sphere_add(
        segments=segments, ring_count=rings, radius=radius, location=location
    )
    obj = bpy.context.object
    obj.name = name
    smooth(obj, is_smooth)
    return assign(obj, mat)


def add_cube(
    name: str,
    location,
    scale,
    mat: bpy.types.Material,
    *,
    rotation=(0.0, 0.0, 0.0),
    bevel: float = 0.0,
    bevel_segments: int = 2,
) -> bpy.types.Object:
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=location, rotation=rotation)
    obj = bpy.context.object
    obj.name = name
    obj.scale = scale
    apply_scale(obj)
    if bevel > 0.0:
        modifier = obj.modifiers.new("Bevel", "BEVEL")
        modifier.width = bevel
        modifier.segments = bevel_segments
        modifier.limit_method = "ANGLE"
        modifier.angle_limit = 30.0 * RAD
    return assign(obj, mat)


def add_card(
    name: str,
    location,
    width: float,
    height: float,
    mat: bpy.types.Material,
    *,
    rotation=(math.pi / 2.0, 0.0, 0.0),
) -> bpy.types.Object:
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=location, rotation=rotation)
    obj = bpy.context.object
    obj.name = name
    obj.scale = (width, height, 1.0)
    apply_scale(obj)
    return assign(obj, mat)


def add_torus(
    name: str,
    location,
    major_radius: float,
    minor_radius: float,
    mat: bpy.types.Material,
    *,
    rotation=(0.0, 0.0, 0.0),
) -> bpy.types.Object:
    bpy.ops.mesh.primitive_torus_add(
        major_radius=major_radius,
        minor_radius=minor_radius,
        major_segments=40,
        minor_segments=14,
        location=location,
        rotation=rotation,
    )
    obj = bpy.context.object
    obj.name = name
    smooth(obj, True)
    return assign(obj, mat)


def add_cylinder(
    name: str,
    location,
    radius: float,
    depth: float,
    mat: bpy.types.Material,
    *,
    vertices: int = 32,
    rotation=(0.0, 0.0, 0.0),
) -> bpy.types.Object:
    # TRIFAN caps avoid ngons so tangent generation succeeds on every mesh.
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=vertices,
        radius=radius,
        depth=depth,
        end_fill_type="TRIFAN",
        location=location,
        rotation=rotation,
    )
    obj = bpy.context.object
    obj.name = name
    return assign(obj, mat)


def add_cone(
    name: str,
    location,
    radius1: float,
    radius2: float,
    depth: float,
    mat: bpy.types.Material,
    *,
    rotation=(0.0, 0.0, 0.0),
    vertices: int = 32,
) -> bpy.types.Object:
    bpy.ops.mesh.primitive_cone_add(
        vertices=vertices,
        radius1=radius1,
        radius2=radius2,
        depth=depth,
        end_fill_type="TRIFAN",
        location=location,
        rotation=rotation,
    )
    obj = bpy.context.object
    obj.name = name
    if radius2 > 0.0:
        smooth(obj, True)
    return assign(obj, mat)


def add_monkey(
    name: str,
    location,
    scale,
    mat: bpy.types.Material,
    *,
    rotation=(0.0, 0.0, 0.0),
    source: bpy.types.Object | None = None,
) -> bpy.types.Object:
    if source is None:
        bpy.ops.mesh.primitive_monkey_add(size=1.0, location=location, rotation=rotation)
        obj = bpy.context.object
        smooth(obj, True)
        assign(obj, mat)
    else:
        obj = bpy.data.objects.new(name, source.data)
        link_object(obj)
        obj.location = location
        obj.rotation_euler = rotation
    obj.name = name
    obj.scale = scale
    return obj


def add_pedestal(
    x: float,
    y: float,
    top: float,
    *,
    radius: float = 0.44,
    label: str,
    base_mat: bpy.types.Material,
    plaque_mat: bpy.types.Material,
    accent_mat: bpy.types.Material | None = None,
    label_size: float = 0.075,
) -> None:
    base = add_cylinder(f"Pedestal_{label.split()[0]}", (x, y, top * 0.5), radius, top, base_mat)
    base.data.materials.clear()
    base.data.materials.append(base_mat)
    # A thin accent ring just below the top rim.
    ring = add_cylinder(
        f"Pedestal_{label.split()[0]}_Trim",
        (x, y, top - 0.055),
        radius + 0.018,
        0.035,
        accent_mat or plaque_mat,
        vertices=32,
    )
    ring.parent = None
    plaque = add_cube(
        f"Pedestal_{label.split()[0]}_Plaque",
        (x, y - radius - 0.012, top - 0.25),
        (radius * 1.95, 0.03, 0.19),
        plaque_mat,
    )
    add_text(
        label,
        (x, y - radius - 0.032, top - 0.25),
        label_size,
        name=f"Label_{label.split()[0]}",
    )


def setup_camera(
    location,
    target,
    lens: float = 32.0,
    name: str = "FeatureCamera",
    *,
    clip_start: float = 0.05,
    clip_end: float = 300.0,
):
    data = bpy.data.cameras.new(name)
    data.lens = lens
    data.sensor_width = 36.0
    data.sensor_fit = "HORIZONTAL"
    data.clip_start = clip_start
    data.clip_end = clip_end
    cam = bpy.data.objects.new(name, data)
    link_object(cam)
    cam.location = location
    direction = Vector(target) - Vector(location)
    cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    bpy.context.scene.camera = cam
    return cam


def add_sun(name: str, toward_light, energy: float, *, angle_deg: float = 2.0):
    data = bpy.data.lights.new(name, "SUN")
    data.energy = energy
    data.angle = angle_deg * RAD
    obj = bpy.data.objects.new(name, data)
    link_object(obj)
    obj.location = Vector(toward_light).normalized() * 10.0
    rays = -Vector(toward_light).normalized()
    obj.rotation_euler = rays.to_track_quat("-Z", "Y").to_euler()
    return obj


def add_point_light(
    name: str,
    location,
    color,
    energy: float,
    cutoff: float,
    *,
    radius: float = 0.08,
):
    data = bpy.data.lights.new(name, "POINT")
    data.energy = energy
    data.color = color
    data.shadow_soft_size = radius
    if cutoff > 0.0:
        data.use_custom_distance = True
        data.cutoff_distance = cutoff
    obj = bpy.data.objects.new(name, data)
    link_object(obj)
    obj.location = location
    return obj


def add_spot_light(
    name: str,
    location,
    target,
    color,
    energy: float,
    cutoff: float,
    inner_deg: float,
    outer_deg: float,
    *,
    radius: float = 0.08,
):
    data = bpy.data.lights.new(name, "SPOT")
    data.energy = energy
    data.color = color
    data.shadow_soft_size = radius
    data.spot_size = 2.0 * outer_deg * RAD
    data.spot_blend = 1.0 - inner_deg / outer_deg
    if cutoff > 0.0:
        data.use_custom_distance = True
        data.cutoff_distance = cutoff
    obj = bpy.data.objects.new(name, data)
    link_object(obj)
    obj.location = location
    direction = Vector(target) - Vector(location)
    obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    return obj


def add_open_shell(
    name: str,
    location,
    radius: float,
    height: float,
    mat: bpy.types.Material,
    *,
    invert_normals: bool = True,
    arc_deg: float = 220.0,
):
    """A curved open sheet (half-pipe) used for backface-culling tests."""
    import bmesh

    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    segments = 18
    half = arc_deg * 0.5 * RAD
    rows = []
    for z in (0.0, height):
        row = []
        for i in range(segments + 1):
            theta = -half + (2.0 * half) * (i / segments)
            # theta=0 points towards -Y (the camera).
            p = (radius * math.sin(theta), -radius * math.cos(theta), z)
            row.append(bm.verts.new(p))
        rows.append(row)
    for i in range(segments):
        a, b = rows[0][i], rows[0][i + 1]
        c, d = rows[1][i + 1], rows[1][i]
        if invert_normals:
            bm.faces.new((a, b, c, d))
        else:
            bm.faces.new((a, d, c, b))
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    link_object(obj)
    obj.location = location
    smooth(obj, True)
    return assign(obj, mat)


def add_floor_and_wall(
    *,
    floor_mat: bpy.types.Material,
    wall_mat: bpy.types.Material,
    floor_size=(15.0, 15.0),
    floor_center=(0.0, 3.0),
    wall_y: float = 4.8,
    wall_width: float = 15.0,
    wall_height: float = 5.2,
) -> None:
    # The object name contains "Ground" so camera auto-fit ignores this helper.
    bpy.ops.mesh.primitive_plane_add(
        size=1.0, location=(floor_center[0], floor_center[1], 0.0)
    )
    floor = bpy.context.object
    floor.name = "Ground_Floor"
    floor.scale = (floor_size[0], floor_size[1], 1.0)
    apply_scale(floor)
    assign(floor, floor_mat)
    add_cube(
        "BackWall",
        (0.0, wall_y, wall_height * 0.5),
        (wall_width, 0.12, wall_height),
        wall_mat,
    )


def add_floor_sign(
    body: str,
    location,
    size: float = 0.2,
    *,
    tilt_deg: float = 58.0,
    name: str | None = None,
) -> bpy.types.Object:
    return add_text(
        body,
        location,
        size,
        rotation=(tilt_deg * RAD, 0.0, 0.0),
        name=name or f"Sign_{body}",
    )


def add_extruded_text(
    body: str,
    location,
    size: float,
    mat: bpy.types.Material,
    *,
    extrude: float = 0.16,
    bevel: float = 0.012,
    name: str | None = None,
) -> bpy.types.Object:
    bpy.ops.object.text_add(location=location, rotation=(math.pi / 2.0, 0.0, 0.0))
    obj = bpy.context.object
    obj.name = name or f"Extruded_{body}"
    obj.data.body = body
    obj.data.size = size
    obj.data.align_x = "CENTER"
    obj.data.align_y = "CENTER"
    obj.data.extrude = extrude
    obj.data.bevel_depth = bevel
    obj.data.bevel_resolution = 2
    obj.data.materials.append(mat)
    select_only(obj)
    bpy.ops.object.convert(target="MESH")
    obj = bpy.context.object
    return obj


def join_objects(objects: list[bpy.types.Object], name: str) -> bpy.types.Object:
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    active = objects[0]
    bpy.context.view_layer.objects.active = active
    bpy.ops.object.join()
    active.name = name
    return active


def empty_pivot(name: str, location) -> bpy.types.Object:
    pivot = bpy.data.objects.new(name, None)
    pivot.empty_display_size = 0.2
    link_object(pivot)
    pivot.location = location
    return pivot


def make_bulb_material_cache():
    cache: dict[tuple, bpy.types.Material] = {}

    def get(name: str, color, strength: float = 6.0) -> bpy.types.Material:
        key = (tuple(round(float(c), 4) for c in color), round(float(strength), 3))
        if key not in cache:
            cache[key] = make_pbr(
                name,
                base=(color[0] * 0.12, color[1] * 0.12, color[2] * 0.12),
                roughness=0.3,
                emission=color,
                emission_strength=strength,
            )
        return cache[key]

    return get


# ---------------------------------------------------------------------------
# materials.glb
# ---------------------------------------------------------------------------


def build_materials() -> Path:
    reset_scene()
    floor_mat = make_pbr("Mat_Ground_Studio", base=(0.115, 0.125, 0.145), roughness=0.8)
    wall_mat = make_pbr("Mat_BackWall", base=(0.055, 0.062, 0.078), roughness=0.9)
    ped_mat = make_pbr("Mat_Pedestal", base=(0.07, 0.078, 0.092), roughness=0.55)
    plaque_mat = make_pbr("Mat_Plaque", base=(0.018, 0.022, 0.03), roughness=0.45)
    riser_mat = make_pbr("Mat_Riser", base=(0.095, 0.105, 0.125), roughness=0.6)
    accent = make_pbr("Mat_Accent", base=(0.95, 0.42, 0.1), roughness=0.35, metallic=0.2)
    add_floor_and_wall(floor_mat=floor_mat, wall_mat=wall_mat)

    setup_camera((0.0, -11.5, 4.6), (0.0, 0.0, 1.3), lens=32.0)
    add_sun("Sun_Key", (-0.58, -0.5, 0.64), 3.6)
    add_point_light("Rim_Warm", (0.0, 2.0, 4.2), (1.0, 0.72, 0.45), 45.0, 9.0)

    add_text("MATERIAL FEATURE TEST", (0.0, 4.72, 4.45), 0.27, name="WallTitle")
    add_text(
        "PNG PBR   |   DEBUG VIEW 1-4   |   GBUFFER CHECK",
        (0.0, 4.72, 4.15),
        0.105,
        name="WallSubtitle",
    )

    # --- M01: 5x5 metallic x roughness matrix (back left) -------------------
    mx, my = -3.55, 1.55
    add_cube("M01_Riser", (mx, my, 0.48), (2.9, 2.65, 0.96), riser_mat)
    add_cube("M01_RiserTop", (mx, my, 0.99), (3.0, 2.75, 0.06), plaque_mat)
    metals = [0.0, 0.25, 0.5, 0.75, 1.0]
    roughs = [0.05, 0.25, 0.5, 0.75, 1.0]
    for row, roughness in enumerate(roughs):
        for col, metallic in enumerate(metals):
            mat = make_pbr(
                f"Mat_M01_M{int(metallic * 100):03d}_R{int(roughness * 100):03d}",
                base=(0.72, 0.74, 0.78),
                metallic=metallic,
                roughness=roughness,
            )
            x = mx + (col - 2) * 0.5
            y = my + (row - 2) * 0.5
            add_uv_sphere(
                f"M01_Sphere_M{col}_R{row}",
                (x, y, 1.02 + 0.195),
                0.19,
                mat,
                segments=28,
                rings=14,
            )
    for col, metallic in enumerate(metals):
        add_text(
            f"{metallic:.2g}" if metallic not in (0.0, 1.0) else ("0" if metallic == 0.0 else "1.0"),
            (mx + (col - 2) * 0.5, my - 1.405, 0.93),
            0.10,
            rotation=(math.pi / 2.0, 0.0, 0.0),
            name=f"M01_Col_{col}",
        )
    add_text("METAL 0 -> 1.0", (mx, my - 1.405, 0.68), 0.095, name="M01_MetalAxis")
    add_text("M01  METAL x ROUGH", (mx, 4.72, 3.4), 0.20, name="M01_Title")

    # --- M02: dielectric F0 / specular factor row ---------------------------
    sx, sy = -0.95, 1.95
    add_cube("M02_Riser", (sx, sy, 0.46), (1.85, 0.85, 0.92), riser_mat)
    add_cube("M02_RiserTop", (sx, sy, 0.955), (1.95, 0.95, 0.05), plaque_mat)
    spec_factors = [0.0, 0.25, 0.5, 0.75, 1.0]
    for i, factor in enumerate(spec_factors):
        mat = make_pbr(
            f"Mat_M02_Spec{int(factor * 100):03d}",
            base=(0.055, 0.065, 0.085),
            roughness=0.1,
            specular_level=factor * 0.5,
        )
        x = sx + (i - 2) * 0.34
        add_uv_sphere(f"M02_Sphere_{i}", (x, sy - 0.05, 0.98 + 0.155), 0.155, mat, segments=36, rings=18)
        label = "0" if factor == 0.0 else ("1.0" if factor == 1.0 else f"{factor:.2f}".lstrip("0"))
        add_text(label, (x, sy - 0.43, 0.6), 0.10, name=f"M02_Value_{i}")
    add_text("SPECULAR FACTOR", (sx, sy - 0.43, 0.36), 0.085, name="M02_Axis")
    add_text("M02  SPECULAR F0", (sx, 4.72, 3.4), 0.20, name="M02_Title")

    # --- M03: clearcoat row --------------------------------------------------
    cx, cy = 1.4, 1.95
    add_cube("M03_Riser", (cx, cy, 0.43), (1.85, 0.85, 0.86), riser_mat)
    add_cube("M03_RiserTop", (cx, cy, 0.895), (1.95, 0.95, 0.05), plaque_mat)
    coats = [(0.3, 0.03), (0.7, 0.18), (1.0, 0.5)]
    for i, (weight, coat_rough) in enumerate(coats):
        mat = make_pbr(
            f"Mat_M03_Coat{int(weight * 100):03d}",
            base=(0.26, 0.035, 0.05),
            roughness=0.42,
            metallic=0.0,
            coat=weight,
            coat_roughness=coat_rough,
        )
        x = cx + (i - 1) * 0.5
        add_uv_sphere(f"M03_Sphere_{i}", (x, cy - 0.04, 0.92 + 0.205), 0.205, mat, segments=40, rings=20)
        add_text(
            f"{weight:.1f} / {coat_rough:.2f}",
            (x, cy - 0.43, 0.62),
            0.09,
            name=f"M03_Value_{i}",
        )
    add_text("COAT WEIGHT / ROUGHNESS", (cx, cy - 0.43, 0.38), 0.075, name="M03_Axis")
    add_text("M03  CLEARCOAT", (cx, 4.72, 3.4), 0.20, name="M03_Title")

    # --- M04: transmission + single/double sided open shells -----------------
    gx, gy = 3.65, 1.95
    add_cube("M04_Riser", (gx, gy, 0.43), (1.95, 0.85, 0.86), riser_mat)
    add_cube("M04_RiserTop", (gx, gy, 0.895), (2.05, 0.95, 0.05), plaque_mat)
    glass_mat = make_pbr(
        "Mat_M04_Transmission",
        base=(0.55, 0.82, 0.96),
        roughness=0.06,
        metallic=0.0,
        transmission=1.0,
        ior=1.45,
    )
    add_uv_sphere("M04_GlassSphere", (gx - 0.6, gy - 0.06, 0.92 + 0.25), 0.25, glass_mat, segments=40, rings=20)
    shell_single_mat = make_pbr("Mat_M04_ShellSingle", base=(0.12, 0.6, 0.55), roughness=0.35, double_sided=False)
    shell_double_mat = make_pbr("Mat_M04_ShellDouble", base=(0.92, 0.42, 0.1), roughness=0.35, double_sided=True)
    add_open_shell("M04_Shell_SingleSided", (gx + 0.08, gy - 0.05, 0.92), 0.2, 0.64, shell_single_mat, invert_normals=True)
    add_open_shell("M04_Shell_DoubleSided", (gx + 0.58, gy - 0.05, 0.92), 0.2, 0.64, shell_double_mat, invert_normals=True)
    add_text("GLASS", (gx - 0.6, gy - 0.43, 0.63), 0.085, name="M04_GlassLabel")
    add_text("1-SIDE", (gx + 0.08, gy - 0.43, 0.63), 0.085, name="M04_SingleLabel")
    add_text("2-SIDE", (gx + 0.58, gy - 0.43, 0.63), 0.085, name="M04_DoubleLabel")
    add_text("M04  GLASS / BACKFACE", (gx, 4.72, 3.4), 0.20, name="M04_Title")

    # --- Front row: 6 material stations --------------------------------------
    front_y = -1.7
    front_x = [-4.2, -2.52, -0.84, 0.84, 2.52, 4.2]
    specs = [
        "M05  TEXTURED PBR",
        "M06  NORMAL MAP",
        "M07  ALPHA MASK",
        "M08  ALPHA BLEND",
        "M09  UNLIT",
        "M10  EMISSIVE x8",
    ]
    for x, label in zip(front_x, specs):
        add_pedestal(
            x,
            front_y,
            0.8,
            label=label,
            base_mat=ped_mat,
            plaque_mat=plaque_mat,
            accent_mat=accent,
            label_size=0.072,
        )

    # M05: textured PBR cube (base color + tangent-space normal + packed ORM)
    tex_pbr = make_pbr(
        "Mat_M05_TexturedPBR",
        base_tex="checker_base.png",
        normal_tex="normal_emboss.png",
        normal_strength=1.25,
        orm_tex="orm.png",
    )
    add_cube(
        "M05_TexturedCube",
        (front_x[0], front_y - 0.03, 1.22),
        (0.66, 0.66, 0.66),
        tex_pbr,
        rotation=(10.0 * RAD, 0.0, 28.0 * RAD),
        bevel=0.045,
    )

    # M06: normal-mapped sphere
    normal_mat = make_pbr(
        "Mat_M06_NormalMap",
        base=(0.3, 0.42, 0.56),
        roughness=0.36,
        metallic=0.0,
        normal_tex="normal_emboss.png",
        normal_strength=1.6,
    )
    add_uv_sphere("M06_NormalSphere", (front_x[1], front_y, 1.22), 0.39, normal_mat, segments=48, rings=24)

    # M07: alpha mask card on a contrasting backboard
    mask_back = make_pbr("Mat_M07_Backboard", base=(0.08, 0.11, 0.16), roughness=0.65)
    add_cube("M07_Backboard", (front_x[2], front_y + 0.25, 1.28), (0.9, 0.04, 0.9), mask_back)
    mask_mat = make_pbr(
        "Mat_M07_AlphaMask",
        base_tex="cutout_rgba.png",
        alpha_mode="MASK",
        alpha_cutoff=0.5,
        roughness=0.35,
        metallic=0.0,
        double_sided=True,
    )
    add_card("M07_MaskCard", (front_x[2], front_y - 0.03, 1.28), 0.84, 0.84, mask_mat)

    # M08: two overlapping alpha-blended panes with gradient alpha
    blend_back = make_pbr("Mat_M08_Backboard", base=(0.025, 0.03, 0.045), roughness=0.7)
    add_cube("M08_Backboard", (front_x[3], front_y + 0.25, 1.26), (0.9, 0.04, 0.94), blend_back)
    blend_mat = make_pbr(
        "Mat_M08_AlphaBlend",
        base_tex="blend_rgba.png",
        alpha_mode="BLEND",
        roughness=0.12,
        metallic=0.0,
        double_sided=True,
    )
    add_card("M08_BlendPaneA", (front_x[3] - 0.13, front_y - 0.1, 1.28), 0.7, 0.76, blend_mat)
    add_card("M08_BlendPaneB", (front_x[3] + 0.13, front_y - 0.02, 1.22), 0.7, 0.76, blend_mat)

    # M09: unlit gold torus
    unlit_mat = make_unlit("Mat_M09_UnlitGold", (1.0, 0.62, 0.08))
    add_torus(
        "M09_UnlitTorus",
        (front_x[4], front_y - 0.02, 1.26),
        0.3,
        0.105,
        unlit_mat,
        rotation=(65.0 * RAD, 0.0, 18.0 * RAD),
    )

    # M10: emissive texture panel, strength 8 -> HDR / bloom
    emis_back = make_pbr("Mat_M10_Backboard", base=(0.015, 0.015, 0.02), roughness=0.6)
    add_cube("M10_Backboard", (front_x[5], front_y + 0.25, 1.28), (0.9, 0.04, 0.9), emis_back)
    emis_mat = make_pbr(
        "Mat_M10_Emissive",
        base=(0.01, 0.01, 0.01),
        roughness=0.45,
        metallic=0.0,
        emissive_tex="emissive_grid.png",
        emission=(1.0, 1.0, 1.0),
        emission_strength=8.0,
    )
    add_card("M10_EmissiveCard", (front_x[5], front_y - 0.03, 1.28), 0.84, 0.84, emis_mat)

    return export_glb("materials")


# ---------------------------------------------------------------------------
# geometry.glb
# ---------------------------------------------------------------------------


def build_geometry() -> Path:
    reset_scene()
    floor_mat = make_pbr("Mat_Ground_Studio", base=(0.115, 0.125, 0.145), roughness=0.8)
    wall_mat = make_pbr("Mat_BackWall", base=(0.055, 0.062, 0.078), roughness=0.9)
    riser_mat = make_pbr("Mat_Riser", base=(0.085, 0.095, 0.115), roughness=0.6)
    plaque_mat = make_pbr("Mat_Plaque", base=(0.018, 0.022, 0.03), roughness=0.45)
    ped_mat = make_pbr("Mat_Pedestal", base=(0.07, 0.078, 0.092), roughness=0.55)
    accent = make_pbr("Mat_Accent", base=(0.95, 0.42, 0.1), roughness=0.35, metallic=0.2)
    neutral_mat = make_pbr("Mat_G01_Neutral", base=(0.58, 0.62, 0.67), roughness=0.34)
    add_floor_and_wall(floor_mat=floor_mat, wall_mat=wall_mat)

    setup_camera((0.0, -10.8, 4.6), (0.0, 0.1, 1.25), lens=32.0)
    add_sun("Sun_Key", (-0.58, -0.5, 0.64), 3.6)
    add_point_light("Fill_Cool", (3.2, -0.8, 3.8), (0.6, 0.76, 1.0), 28.0, 9.0)

    add_text("GEOMETRY FEATURE TEST", (0.0, 4.72, 4.45), 0.27, name="WallTitle")
    add_text(
        "NORMALS  |  MIRRORED SCALE  |  INSTANCING  |  HIERARCHY  |  MULTI-MATERIAL  |  THIN PARTS",
        (0.0, 4.72, 4.15),
        0.088,
        name="WallSubtitle",
    )

    # --- G01: smooth sphere, flat-shaded sphere, flat cube -------------------
    gx1 = -3.7
    add_cube("G01_Plinth", (gx1, 1.65, 0.15), (2.95, 1.55, 0.3), riser_mat)
    add_cube("G01_PlinthTop", (gx1, 1.65, 0.305), (3.03, 1.63, 0.025), plaque_mat)
    add_uv_sphere("G01_SmoothSphere", (gx1 - 0.85, 1.68, 0.815), 0.49, neutral_mat, segments=32, rings=16, is_smooth=True)
    add_uv_sphere("G01_FlatSphere", (gx1, 1.68, 0.815), 0.49, neutral_mat, segments=16, rings=8, is_smooth=False)
    add_cube(
        "G01_FlatCube",
        (gx1 + 0.88, 1.68, 0.72),
        (0.8, 0.8, 0.8),
        neutral_mat,
        rotation=(0.0, 0.0, 25.0 * RAD),
    )
    add_text("SMOOTH", (gx1 - 0.85, 0.862, 0.16), 0.085, name="G01_LabelSmooth")
    add_text("FLAT", (gx1, 0.862, 0.16), 0.085, name="G01_LabelFlat")
    add_text("CUBE", (gx1 + 0.88, 0.862, 0.16), 0.085, name="G01_LabelCube")
    add_text("G01  SMOOTH / FLAT NORMALS", (gx1, 4.72, 3.45), 0.185, name="G01_Title")

    # --- G02: chiral extruded F, original and mirrored on X ------------------
    gx2 = -0.55
    add_cube("G02_Plinth", (gx2, 1.65, 0.13), (2.95, 1.3, 0.26), riser_mat)
    add_cube("G02_PlinthTop", (gx2, 1.65, 0.266), (3.03, 1.38, 0.022), plaque_mat)
    f_mat_a = make_pbr("Mat_G02_Original", base=(0.08, 0.5, 0.55), metallic=0.75, roughness=0.22)
    f_mat_b = make_pbr("Mat_G02_Mirrored", base=(0.95, 0.42, 0.09), metallic=0.75, roughness=0.22)
    add_extruded_text("F", (gx2 - 0.45, 1.62, 1.04), 1.08, f_mat_a, extrude=0.17, name="G02_F_Original")
    mirrored = add_extruded_text(
        "F", (gx2 + 0.45, 1.62, 1.04), 1.08, f_mat_b, extrude=0.17, name="G02_F_Mirrored"
    )
    mirrored.scale.x = -1.0
    add_text("ORIGINAL", (gx2 - 0.45, 0.988, 0.13), 0.085, name="G02_LabelOriginal")
    add_text("SCALE.X = -1", (gx2 + 0.45, 0.988, 0.13), 0.085, name="G02_LabelMirrored")
    add_text("G02  MIRRORED SCALE (-X)", (gx2, 4.72, 3.45), 0.185, name="G02_Title")

    # --- G03: 12 nodes sharing one Suzanne mesh ------------------------------
    gx3 = 2.8
    add_cube("G03_Platform", (gx3, 1.65, 0.2), (3.15, 2.1, 0.4), riser_mat)
    add_cube("G03_PlatformTop", (gx3, 1.65, 0.406), (3.23, 2.18, 0.022), plaque_mat)
    monkey_mat = make_pbr("Mat_G03_Instances", base=(0.1, 0.52, 0.48), metallic=0.65, roughness=0.27)
    source_monkey = add_monkey("G03_Monkey_00", (gx3 - 0.96, 1.12, 0.78), (0.3, 0.3, 0.3), monkey_mat)
    for row in range(3):
        for col in range(4):
            if row == 0 and col == 0:
                continue
            index = row * 4 + col
            x = gx3 + (col - 1.5) * 0.64
            y = 1.65 + (row - 1) * 0.58
            rotation = (0.0, 0.0, ((index % 3) - 1) * 14.0 * RAD)
            scale = 0.28 + 0.025 * ((index * 3) % 4)
            add_monkey(
                f"G03_Monkey_{index:02d}",
                (x, y, 0.42 + 0.34 * scale / 0.3),
                (scale, scale, scale),
                monkey_mat,
                rotation=rotation,
                source=source_monkey,
            )
    add_text("G03  SHARED MESH INSTANCES x12", (gx3, 4.72, 3.45), 0.185, name="G03_Title")

    # --- Front row: nested chain, multi-material cube, thin fence ------------
    front_y = -1.65
    front_specs = [
        (-3.2, "G04  NESTED TRANSFORMS"),
        (0.0, "G05  MULTI-MATERIAL"),
        (3.2, "G06  THIN GEOMETRY"),
    ]
    for x, label in front_specs:
        add_pedestal(
            x,
            front_y,
            0.8,
            radius=0.5,
            label=label,
            base_mat=ped_mat,
            plaque_mat=plaque_mat,
            accent_mat=accent,
            label_size=0.073,
        )

    # G04: parented chain with local offsets + rotations (all bends about Y).
    chain_root = empty_pivot("G04_ChainRoot", (-3.76, front_y, 1.02))
    chain_colors = [
        (0.1, 0.55, 0.55),
        (0.95, 0.42, 0.09),
        (0.85, 0.82, 0.72),
        (0.1, 0.55, 0.55),
        (0.95, 0.42, 0.09),
    ]
    parent = chain_root
    for i, color in enumerate(chain_colors):
        mat = make_pbr(f"Mat_G04_Link{i}", base=color, metallic=0.35, roughness=0.3)
        bpy.ops.mesh.primitive_cube_add(size=1.0)
        link = bpy.context.object
        link.name = f"G04_Link_{i}"
        link.scale = (0.28 - i * 0.012,) * 3
        apply_scale(link)
        modifier = link.modifiers.new("Bevel", "BEVEL")
        modifier.width = 0.02
        modifier.segments = 2
        assign(link, mat)
        link.parent = parent
        link.location = (0.33 if i > 0 else 0.34, 0.0, 0.0)
        link.rotation_euler = (0.0, -23.0 * RAD, 0.0)
        parent = link

    # G05: 27 small cubes joined into one mesh with 4 material slots.
    g05_mats = [
        make_pbr("Mat_G05_Slot0", base=(0.07, 0.5, 0.52), metallic=0.45, roughness=0.28),
        make_pbr("Mat_G05_Slot1", base=(0.95, 0.4, 0.08), metallic=0.45, roughness=0.28),
        make_pbr("Mat_G05_Slot2", base=(0.82, 0.8, 0.72), metallic=0.1, roughness=0.45),
        make_pbr("Mat_G05_Slot3", base=(0.07, 0.085, 0.11), metallic=0.5, roughness=0.35),
    ]
    cubes = []
    order = sorted(
        [(dx, dy, dz) for dx in (-1, 0, 1) for dy in (-1, 0, 1) for dz in (-1, 0, 1)],
        key=lambda p: abs(p[0]) + abs(p[1]) + abs(p[2]),
    )
    for dx, dy, dz in order:
        bpy.ops.mesh.primitive_cube_add(size=0.225, location=(dx * 0.24, dy * 0.24, dz * 0.24))
        cube = bpy.context.object
        slot = (dx + 2 * dy + 3 * dz) % 4
        assign(cube, g05_mats[slot])
        cubes.append(cube)
    g05 = join_objects(cubes, "G05_MultiMaterialCube")
    g05.location = (0.0, front_y, 1.27)
    g05.rotation_euler = (10.0 * RAD, 12.0 * RAD, 26.0 * RAD)

    # G06: thin fence bars merged into one mesh + tiny loose primitives.
    fence_mat = make_pbr("Mat_G06_Thin", base=(0.72, 0.76, 0.8), metallic=0.8, roughness=0.26)
    parts = []
    for i in range(11):
        bpy.ops.mesh.primitive_cube_add(
            size=1.0, location=((i - 5) * 0.075, 0.0, 0.0)
        )
        bar = bpy.context.object
        bar.scale = (0.014, 0.022, 0.74)
        apply_scale(bar)
        assign(bar, fence_mat)
        parts.append(bar)
    for z in (-0.23, 0.23):
        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0.0, 0.0, z))
        rail = bpy.context.object
        rail.scale = (0.86, 0.03, 0.026)
        apply_scale(rail)
        assign(rail, fence_mat)
        parts.append(rail)
    fence = join_objects(parts, "G06_ThinFence")
    select_only(fence)
    bpy.ops.object.origin_set(type="ORIGIN_GEOMETRY", center="BOUNDS")
    fence.location = (3.15, front_y - 0.04, 1.25)
    fence.rotation_euler = (8.0 * RAD, 0.0, 20.0 * RAD)
    tiny_mat = make_pbr("Mat_G06_Tiny", base=(0.98, 0.5, 0.1), metallic=0.2, roughness=0.35)
    for i in range(3):
        add_cube(
            f"G06_TinyCube_{i}",
            (2.72 + i * 0.11, front_y - 0.38, 0.822),
            (0.036, 0.036, 0.036),
            tiny_mat,
            rotation=(0.0, 0.0, 30.0 * RAD * i),
        )

    return export_glb("geometry")


# ---------------------------------------------------------------------------
# lighting.glb
# ---------------------------------------------------------------------------


def build_lighting() -> Path:
    reset_scene()
    floor_mat = make_pbr("Mat_Ground_Dark", base=(0.105, 0.112, 0.13), roughness=0.62)
    wall_mat = make_pbr("Mat_BackWall", base=(0.038, 0.042, 0.055), roughness=0.86)
    panel_mat = make_pbr("Mat_L03_Panel", base=(0.78, 0.78, 0.74), roughness=0.62)
    white_mat = make_pbr("Mat_L04_White", base=(0.78, 0.77, 0.73), roughness=0.5)
    dark_metal = make_pbr("Mat_DarkMetal", base=(0.025, 0.03, 0.04), metallic=0.7, roughness=0.35)
    add_floor_and_wall(
        floor_mat=floor_mat,
        wall_mat=wall_mat,
        floor_size=(19.0, 18.0),
        floor_center=(0.0, 3.5),
        wall_y=5.2,
        wall_width=19.0,
        wall_height=5.6,
    )
    setup_camera((0.0, -12.8, 5.2), (0.0, -0.2, 1.55), lens=26.5)
    add_sun("Sun_Dim", (-0.35, -0.45, 0.82), 0.72)
    bulb_material = make_bulb_material_cache()

    add_text("LOCAL LIGHT FEATURE TEST", (0.0, 5.12, 4.95), 0.26, name="WallTitle")
    add_text(
        "KHR_lights_punctual  |  CLUSTER A/B: --no-clustered-lights",
        (0.0, 5.12, 4.65),
        0.105,
        name="WallSubtitle",
    )

    # --- L03: three colored spot lights on matte back panels -----------------
    spot_specs = [
        ("L03_Spot_Warm", -4.4, (1.0, 0.68, 0.36), 60.0, 13.0, 26.0),
        ("L03_Spot_Cool", -2.5, (0.4, 0.64, 1.0), 55.0, 9.0, 21.0),
        ("L03_Spot_Pink", -0.6, (1.0, 0.3, 0.62), 52.0, 17.0, 32.0),
    ]
    for i, (name, x, color, energy, inner, outer) in enumerate(spot_specs):
        panel_x = x
        add_cube(f"L03_Panel_{i}", (panel_x, 5.02, 2.5), (1.48, 0.1, 1.92), panel_mat)
        add_cube(f"L03_PanelFrame_{i}", (panel_x, 5.085, 2.5), (1.68, 0.08, 2.12), dark_metal)
        spot_pos = (x, 1.1, 4.05)
        spot_target = (panel_x, 5.0, 2.45)
        add_spot_light(name, spot_pos, spot_target, color, energy, 9.5, inner, outer)
        # A slim floor stand + housing so the fixture position is readable.
        add_cylinder(f"{name}_Stand", (x, 1.2, 1.95), 0.022, 3.9, dark_metal, vertices=12)
        housing = add_cylinder(
            f"{name}_Housing", (x, 1.12, 4.05), 0.1, 0.3, dark_metal, vertices=20
        )
        direction = (Vector(spot_target) - Vector(spot_pos)).normalized()
        housing.rotation_euler = direction.to_track_quat("Z", "Y").to_euler()
        add_uv_sphere(
            f"{name}_Bulb",
            (x, 1.0, 4.05),
            0.075,
            bulb_material(f"Mat_Bulb_{name}", color, 6.0),
            segments=20,
            rings=10,
        )
    add_text("L03  SPOT CONES: 13/26   9/21   17/32 deg", (-2.5, 5.12, 4.0), 0.185, name="L03_Title")

    # --- L02: row of colored point lights over neutral spheres ----------------
    point_colors = [
        (1.0, 0.12, 0.07),
        (1.0, 0.42, 0.06),
        (0.72, 0.95, 0.12),
        (0.1, 0.95, 0.3),
        (0.08, 0.62, 1.0),
        (0.42, 0.22, 1.0),
    ]
    point_names = ["Red", "Orange", "Lime", "Green", "Cyan", "Violet"]
    row_y = 0.45
    for i, color in enumerate(point_colors):
        x = -4.5 + i * 1.8
        add_cylinder(f"L02_Pedestal_{i}", (x, row_y, 0.26), 0.3, 0.52, dark_metal)
        add_uv_sphere(
            f"L02_Sphere_{i}",
            (x, row_y, 0.52 + 0.34),
            0.34,
            white_mat,
            segments=40,
            rings=20,
        )
        light_pos = (x, 0.12, 2.3)
        add_point_light(
            f"L02_Point_{point_names[i]}", light_pos, color, 14.0, 5.2, radius=0.05
        )
        add_cylinder(f"L02_Post_{i}", (x, 0.13, 1.15), 0.02, 2.3, dark_metal, vertices=12)
        add_uv_sphere(
            f"L02_Bulb_{i}",
            light_pos,
            0.075,
            bulb_material(f"Mat_Bulb_Point{i}", color, 6.0),
            segments=20,
            rings=10,
        )
    add_text("L02  COLORED POINT LIGHTS x6", (2.7, 5.12, 4.0), 0.185, name="L02_Title")

    # --- L04: point-light range falloff / cutoff at 0.8..4.0 m ---------------
    range_light = (-5.0, -1.35, 1.15)
    range_color = (0.22, 1.0, 0.32)
    add_point_light("L04_RangePoint", range_light, range_color, 26.0, 3.5, radius=0.05)
    add_cylinder("L04_RangePost", (-5.0, -1.35, 0.575), 0.022, 1.15, dark_metal, vertices=12)
    add_uv_sphere(
        "L04_RangeBulb",
        range_light,
        0.08,
        bulb_material("Mat_Bulb_Range", range_color, 6.0),
        segments=20,
        rings=10,
    )
    for i, distance in enumerate((0.8, 1.6, 2.4, 3.2, 4.0)):
        x = range_light[0] + distance
        add_cube(f"L04_Post_{i}", (x, -1.35, 0.42), (0.2, 0.2, 0.84), white_mat)
        add_text(
            f"{distance:.1f} m",
            (x, -1.35 - 0.12, 0.55),
            0.08,
            name=f"L04_RangeLabel_{i}",
        )
    add_floor_sign("L04  POINT RANGE 3.5m  (0.8 .. 4.0 m)", (-3.0, -4.05, 0.72), 0.21)

    # --- L05: 40 overlapping tiny point lights -> cluster overflow -----------
    palette = [
        (1.0, 0.15, 0.1),
        (1.0, 0.55, 0.08),
        (0.95, 0.9, 0.18),
        (0.25, 1.0, 0.4),
        (0.1, 0.85, 0.95),
        (0.25, 0.45, 1.0),
        (0.72, 0.28, 1.0),
        (1.0, 0.25, 0.62),
    ]
    # All 40 lights sit on a narrow helix (radius 0.28 m, height 0.95 m) with
    # range 1.1 m. Their influence spheres therefore overlap the same cluster
    # cells, guaranteeing > kClusterMaxLights (32) in a cell and forcing the
    # sentinel / full-traversal fallback.
    overflow_deck_mat = make_pbr("Mat_L05_Deck", base=(0.3, 0.31, 0.33), roughness=0.6)
    add_cube("L05_Deck", (2.9, -1.3, 0.035), (1.9, 1.9, 0.07), overflow_deck_mat)
    add_cylinder("L05_LightPole", (2.9, -1.3, 0.76), 0.035, 1.4, dark_metal, vertices=16)
    light_index = 0
    for i in range(40):
        angle = i * 2.399963229728653
        z = 0.5 + 0.95 * (i / 39.0)
        x = 2.9 + 0.28 * math.cos(angle)
        y = -1.3 + 0.28 * math.sin(angle)
        color = palette[light_index % len(palette)]
        add_point_light(
            f"L05_Overflow_{light_index:02d}",
            (x, y, z),
            color,
            0.3,
            1.1,
            radius=0.03,
        )
        add_uv_sphere(
            f"L05_Bulb_{light_index:02d}",
            (x, y, z),
            0.03,
            bulb_material(f"Mat_Bulb_Overflow{light_index % len(palette)}", color, 4.0),
            segments=12,
            rings=6,
        )
        light_index += 1
    add_floor_sign("L05  CLUSTER OVERFLOW: 40 LIGHTS IN ONE CELL", (2.9, -4.05, 0.72), 0.2)

    return export_glb("lighting")


# ---------------------------------------------------------------------------
# shadows_post.glb
# ---------------------------------------------------------------------------


def build_shadows_post() -> Path:
    reset_scene()
    floor_mat = make_pbr("Mat_Ground_Corridor", base=(0.145, 0.155, 0.175), roughness=0.76)
    wall_mat = make_pbr("Mat_FarWall", base=(0.035, 0.04, 0.052), roughness=0.9)
    board_mat = make_pbr("Mat_StationBoard", base=(0.022, 0.026, 0.035), roughness=0.58)
    concrete_a = make_pbr("Mat_Concrete_A", base=(0.56, 0.56, 0.57), roughness=0.62)
    concrete_b = make_pbr("Mat_Concrete_B", base=(0.3, 0.31, 0.33), roughness=0.68)
    concrete_c = make_pbr("Mat_Concrete_C", base=(0.72, 0.7, 0.66), roughness=0.6)
    ao_mat = make_pbr("Mat_AO_Gray", base=(0.66, 0.67, 0.69), roughness=0.72)
    thin_mat = make_pbr("Mat_ThinTrim", base=(0.93, 0.9, 0.82), roughness=0.36)
    add_floor_and_wall(
        floor_mat=floor_mat,
        wall_mat=wall_mat,
        floor_size=(24.0, 36.0),
        floor_center=(0.0, 9.0),
        wall_y=27.0,
        wall_width=26.0,
        wall_height=8.0,
    )
    # Positioned so the nearest row (y=-0.55) sits inside cascade 0, the
    # mid corridor in cascade 1 and the far corridor in cascade 2.
    # A 2.5 m near plane pushes the linear cascade split out far enough that
    # the station row lands in cascade 0 (foreground is empty floor anyway).
    setup_camera((0.0, -9.2, 4.8), (0.0, 1.9, 1.5), lens=25.5, clip_start=2.5)
    add_sun("Sun_Shadow", (-0.72, -0.28, 0.63), 4.1)

    add_text("SHADOWS + POST FEATURE TEST", (0.0, 26.9, 7.2), 0.62, name="FarTitle")
    add_text(
        "DEBUG VIEW 6: 3 CASCADE MAPS   |   P01 BLOOM   |   P02 AO   |   P03 ACES   |   P04 TAA",
        (0.0, 26.9, 6.55),
        0.23,
        name="FarSubtitle",
    )

    # --- S01: receding monolith corridor for near/mid/far cascades -----------
    corridor = [
        (3.2, 2.55, "A"),
        (6.5, 3.05, "B"),
        (10.5, 2.5, "A"),
        (15.0, 3.5, "B"),
        (20.0, 2.9, "A"),
    ]
    for i, (y, height, variant) in enumerate(corridor):
        mat = concrete_a if variant == "A" else concrete_b
        for side, x in enumerate((-1.9, 1.45)):
            add_cube(
                f"S01_Pillar_{i}_{side}",
                (x, y, height * 0.5),
                (0.78, 0.78, height),
                mat,
            )
        # Offset cap blocks + a sphere create self-shadowing on the monoliths.
        add_cube(
            f"S01_Cap_{i}",
            (-1.55 + 0.25 * (i % 2), y - 0.05, height + 0.22),
            (0.62, 0.62, 0.44),
            concrete_c if i % 2 == 0 else concrete_b,
            rotation=(0.0, 0.0, (i % 3 - 1) * 12.0 * RAD),
        )
        add_uv_sphere(
            f"S01_TopSphere_{i}",
            (1.45, y - 0.05, height + 0.36),
            0.36,
            concrete_c,
            segments=28,
            rings=14,
        )
        if i in (1, 3):
            # Thin plates in front of the corridor add crisp shadow edges.
            add_cube(
                f"S01_ThinFin_{i}",
                (0.25, y + 0.7, 1.2),
                (0.06, 1.2, 2.0),
                concrete_c,
                rotation=(0.0, 0.0, 18.0 * RAD),
            )

    # --- P01: HDR bloom strength ladder --------------------------------------
    xs = [-5.0, -1.67, 1.67, 5.0]
    board_y = -0.55
    board_z = 1.55
    board_scale = (2.08, 0.12, 2.15)
    for x in xs:
        add_cube(f"StationBoard_{x}", (x, board_y, board_z), board_scale, board_mat)
        add_cube(f"StationPlinth_{x}", (x, board_y - 0.05, 0.01), (2.1, 1.1, 0.02), board_mat)

    p01_x = xs[0]
    bloom_specs = [
        (2.0, (1.0, 1.0, 1.0), "2"),
        (4.0, (0.15, 0.85, 1.0), "4"),
        (8.0, (1.0, 0.42, 0.08), "8"),
        (16.0, (1.0, 0.1, 0.62), "16"),
        (32.0, (0.38, 0.55, 1.0), "32"),
    ]
    for i, (strength, color, label) in enumerate(bloom_specs):
        tx = p01_x + (i - 2) * 0.4
        mat = make_pbr(
            f"Mat_P01_Bloom_{int(strength)}",
            base=(0.01, 0.01, 0.012),
            roughness=0.6,
            emission=color,
            emission_strength=strength,
        )
        add_card(f"P01_Tile_{label}", (tx, board_y - 0.07, 1.9), 0.3, 0.3, mat)
        add_text(label, (tx, board_y - 0.075, 1.58), 0.1, name=f"P01_Value_{label}")
    add_text("P01  BLOOM STRENGTH", (p01_x, board_y - 0.07, 2.32), 0.155, name="P01_Title")
    add_text("HDR EMISSIVE", (p01_x, board_y - 0.075, 1.25), 0.09, name="P01_Note")

    # --- P02: AO crevice sculpture -------------------------------------------
    p02_x = xs[1]
    # Backboard is set further back so the crevice also occludes against it.
    add_cube("P02_Backboard", (p02_x, board_y + 0.62, 1.45), (2.08, 0.1, 2.45), board_mat)
    add_cube("P02_Plinth", (p02_x, board_y + 0.05, 0.16), (2.05, 1.1, 0.32), board_mat)
    top_z = 0.32
    add_cube("P02_BlockLeft", (p02_x - 0.3, board_y + 0.05, top_z + 0.66), (0.44, 0.62, 1.32), ao_mat)
    add_cube("P02_BlockRight", (p02_x + 0.3, board_y + 0.05, top_z + 0.66), (0.44, 0.62, 1.32), ao_mat)
    add_cube("P02_Bridge", (p02_x, board_y + 0.05, top_z + 1.5), (1.08, 0.68, 0.36), ao_mat)
    add_uv_sphere("P02_InnerSphere", (p02_x, board_y - 0.12, top_z + 0.3), 0.27, ao_mat, segments=36, rings=18)
    add_uv_sphere("P02_OuterSphere", (p02_x + 0.76, board_y - 0.2, top_z + 0.27), 0.27, ao_mat, segments=36, rings=18)
    add_cube("P02_StepA", (p02_x - 0.78, board_y - 0.22, top_z + 0.13), (0.36, 0.34, 0.26), ao_mat)
    add_cube("P02_StepB", (p02_x - 0.62, board_y - 0.32, top_z + 0.36), (0.26, 0.24, 0.2), ao_mat)
    add_text("P02  AO CREVICES", (p02_x, board_y + 0.553, 2.55), 0.155, name="P02_Title")
    add_text("GAPS + CONTACT", (p02_x, board_y + 0.553, 1.05), 0.08, name="P02_Note")

    # --- P03: exposure / ACES ramp -------------------------------------------
    p03_x = xs[2]
    gray_values = [0.02, 0.04, 0.08, 0.16, 0.32, 0.5, 0.75, 1.0]
    for i, value in enumerate(gray_values):
        mat = make_pbr(f"Mat_P03_Gray_{i}", base=(value, value, value), roughness=0.48)
        add_card(
            f"P03_GrayTile_{i}",
            (p03_x + (i - 3.5) * 0.235, board_y - 0.07, 2.0),
            0.205,
            0.28,
            mat,
        )
    color_tiles = [
        (0.82, 0.06, 0.035),
        (0.06, 0.66, 0.09),
        (0.06, 0.2, 0.88),
        (0.9, 0.66, 0.05),
        (0.05, 0.66, 0.78),
        (0.78, 0.09, 0.58),
    ]
    for i, color in enumerate(color_tiles):
        mat = make_pbr(f"Mat_P03_Color_{i}", base=color, roughness=0.45)
        add_card(
            f"P03_ColorTile_{i}",
            (p03_x + (i - 2.5) * 0.28, board_y - 0.07, 1.52),
            0.24,
            0.28,
            mat,
        )
    add_text("P03  EXPOSURE / ACES", (p03_x, board_y - 0.07, 2.32), 0.155, name="P03_Title")
    add_text("LINEAR GRAY / SATURATED COLORS", (p03_x, board_y - 0.075, 1.2), 0.077, name="P03_Note")

    # --- P04: thin geometry / TAA fence --------------------------------------
    p04_x = xs[3]
    for i in range(13):
        add_cube(
            f"P04_Bar_{i:02d}",
            (p04_x + (i - 6) * 0.14, board_y - 0.08, 1.56),
            (0.012, 0.026, 1.3),
            thin_mat,
        )
    for z in (1.0, 2.12):
        add_cube(
            f"P04_Rail_{z}",
            (p04_x, board_y - 0.075, z),
            (1.82, 0.022, 0.024),
            thin_mat,
        )
    add_text("P04  THIN GEOMETRY / TAA", (p04_x, board_y - 0.07, 2.32), 0.14, name="P04_Title")
    add_text("12 mm BARS - STATIC SHIMMER CHECK", (p04_x, board_y - 0.075, 1.2), 0.07, name="P04_Note")

    add_floor_sign(
        "S01  SHADOW CASCADES: NEAR -> MID -> FAR (20 m)",
        (0.0, -3.35, 0.66),
        0.2,
        name="S01_Sign",
    )

    return export_glb("shadows_post")


# ---------------------------------------------------------------------------
# animation.glb
# ---------------------------------------------------------------------------


def build_animation() -> Path:
    reset_scene()
    scene = bpy.context.scene
    scene.frame_start = 0
    scene.frame_end = 120
    duration_frames = 120

    floor_mat = make_pbr("Mat_Ground_Studio", base=(0.115, 0.125, 0.145), roughness=0.8)
    wall_mat = make_pbr("Mat_BackWall", base=(0.055, 0.062, 0.078), roughness=0.9)
    panel_mat = make_pbr("Mat_StationPanel", base=(0.032, 0.038, 0.052), roughness=0.66)
    dark_metal = make_pbr("Mat_DarkMetal", base=(0.05, 0.058, 0.075), metallic=0.55, roughness=0.38)
    gold = make_pbr("Mat_A01_Gold", base=(0.9, 0.62, 0.24), metallic=1.0, roughness=0.16)
    gold_ring = make_pbr("Mat_A02_Gold", base=(0.95, 0.68, 0.26), metallic=1.0, roughness=0.2)
    teal_coat = make_pbr(
        "Mat_A03_TealCoat",
        base=(0.06, 0.42, 0.52),
        metallic=0.0,
        roughness=0.32,
        coat=0.85,
        coat_roughness=0.08,
    )
    orange = make_pbr("Mat_A04_Bob", base=(0.95, 0.36, 0.08), metallic=0.65, roughness=0.28)
    add_floor_and_wall(floor_mat=floor_mat, wall_mat=wall_mat)
    setup_camera((0.0, -11.3, 4.4), (0.0, 0.3, 1.5), lens=32.0)
    add_sun("Sun_Key", (-0.58, -0.5, 0.64), 3.6)
    add_point_light("Fill_Cool", (2.4, -2.0, 3.4), (0.62, 0.78, 1.0), 30.0, 8.0)

    add_text("ANIMATION FEATURE TEST", (0.0, 4.72, 4.42), 0.27, name="WallTitle")
    add_text(
        "ONE CLIP: FeatureLoop  |  4.0 s  |  30 fps  |  TRANSLATE / ROTATE / SCALE / NESTED PENDULUM",
        (0.0, 4.72, 4.1),
        0.092,
        name="WallSubtitle",
    )

    station_x = [-4.35, -1.45, 1.45, 4.35]
    station_titles = [
        "A01  TRANSLATE",
        "A02  ROTATE 360",
        "A03  SCALE PULSE",
        "A04  NESTED PENDULUM",
    ]
    for x, title in zip(station_x, station_titles):
        add_cube(f"StationPanel_{x}", (x, 1.25, 1.55), (2.55, 0.12, 2.9), panel_mat)
        add_cube(f"StationBase_{x}", (x, -0.6, 0.03), (2.55, 1.7, 0.06), dark_metal)
        add_text(title, (x, 1.18, 2.74), 0.175, name=f"Title_{title.split()[0]}")

    # --- A01: ping-pong translation over a shelf -----------------------------
    a01_x = station_x[0]
    add_cube("A01_Shelf", (a01_x, -0.75, 0.63), (1.95, 0.52, 0.08), dark_metal)
    a01 = add_uv_sphere("A01_TranslateSphere", (a01_x - 0.8, -0.75, 1.24), 0.26, gold, segments=40, rings=20)

    # --- A02: tilted torus spinning around world Z ---------------------------
    a02_x = station_x[1]
    add_cylinder("A02_Pedestal", (a02_x, -0.65, 0.25), 0.42, 0.5, dark_metal)
    a02 = add_torus(
        "A02_RotateTorus",
        (a02_x, -0.65, 1.45),
        0.31,
        0.105,
        gold_ring,
        rotation=(65.0 * RAD, 0.0, 0.0),
    )

    # --- A03: scale pulse ----------------------------------------------------
    a03_x = station_x[2]
    add_cylinder("A03_Pedestal", (a03_x, -0.65, 0.225), 0.42, 0.45, dark_metal)
    a03 = add_uv_sphere("A03_ScaleSphere", (a03_x, -0.65, 1.3), 0.33, teal_coat, segments=44, rings=22)

    # --- A04: nested pendulum (pivot -> arm + bob) ---------------------------
    a04_x = station_x[3]
    add_cube("A04_TopBeam", (a04_x, -0.68, 2.77), (2.35, 0.16, 0.1), dark_metal)
    add_cylinder("A04_BeamPost", (a04_x - 1.05, -0.68, 1.41), 0.035, 2.72, dark_metal, vertices=16)
    add_cylinder("A04_BeamPostR", (a04_x + 1.05, -0.68, 1.41), 0.035, 2.72, dark_metal, vertices=16)
    pivot = empty_pivot("A04_PendulumPivot", (a04_x, -0.68, 2.72))
    arm = add_cylinder("A04_PendulumArm", (0.0, 0.0, 0.0), 0.026, 1.35, dark_metal, vertices=16)
    arm.parent = pivot
    arm.location = (0.0, 0.0, -0.675)
    bob = add_uv_sphere("A04_PendulumBob", (0.0, 0.0, 0.0), 0.22, orange, segments=36, rings=18)
    bob.parent = pivot
    bob.location = (0.0, 0.0, -1.35)

    # Sample closed-form curves every 5 frames. This keeps the loop seamless,
    # works with any interpolation mode, and gives the exporter clean data.
    for frame in range(0, duration_frames + 1, 5):
        t = frame / duration_frames
        phase = TAU * t

        a01.location.x = a01_x + 0.8 * (1.0 - 2.0 * abs(2.0 * t - 1.0))
        a01.keyframe_insert(data_path="location", index=0, frame=frame)

        a02.rotation_euler[2] = TAU * t
        a02.keyframe_insert(data_path="rotation_euler", index=2, frame=frame)

        scale = 1.0 + 0.34 * math.sin(phase)
        a03.scale = (scale, scale, scale)
        a03.keyframe_insert(data_path="scale", frame=frame)

        pivot.rotation_euler[1] = 38.0 * RAD * math.sin(phase)
        pivot.keyframe_insert(data_path="rotation_euler", index=1, frame=frame)

    scene.frame_set(0)
    return export_glb("animation", animations=True)


# ---------------------------------------------------------------------------
# Export
# ---------------------------------------------------------------------------

EXPORT_KWARGS = dict(
    export_format="GLB",
    export_apply=True,
    export_yup=True,
    export_texcoords=True,
    export_normals=True,
    export_tangents=True,
    export_materials="EXPORT",
    export_image_format="AUTO",
    export_cameras=True,
    export_lights=True,
    export_import_convert_lighting_mode="RAW",
    export_extras=True,
    export_skins=False,
    export_morph=False,
    export_vertex_color="NONE",
    export_attributes=False,
)

OUT_DIR = Path("assets/feature_test")
SCENE_BUILDERS = {}


def export_glb(name: str, *, animations: bool = False) -> Path:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    path = OUT_DIR / f"{name}.glb"
    kwargs = dict(EXPORT_KWARGS)
    kwargs["filepath"] = str(path)
    if animations:
        kwargs.update(
            export_animations=True,
            export_animation_mode="ACTIVE_ACTIONS",
            export_nla_strips_merged_animation_name="FeatureLoop",
            export_force_sampling=True,
            export_frame_step=1,
            export_optimize_animation_size=False,
            export_anim_slide_to_zero=False,
            export_frame_range=True,
        )
        bpy.context.scene.frame_set(bpy.context.scene.frame_start)
    else:
        kwargs["export_animations"] = False
    result = bpy.ops.export_scene.gltf(**kwargs)
    if "FINISHED" not in result:
        raise RuntimeError(f"glTF export failed for {name}: {result}")
    print(f"[feature_scene] wrote {path}")
    return path


SCENE_BUILDERS["materials"] = build_materials
SCENE_BUILDERS["geometry"] = build_geometry
SCENE_BUILDERS["lighting"] = build_lighting
SCENE_BUILDERS["shadows_post"] = build_shadows_post
SCENE_BUILDERS["animation"] = build_animation


def parse_args():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="assets/feature_test", help="output directory for GLBs")
    parser.add_argument("--work-dir", default="", help="directory for generated PNG textures")
    parser.add_argument(
        "--only",
        nargs="*",
        default=[],
        choices=sorted(SCENE_BUILDERS.keys()),
        help="build only the listed scenes",
    )
    parser.add_argument("--save-blend", action="store_true", help="also save .blend files")
    parser.add_argument("--blend-dir", default="build/feature_test_blend")
    return parser.parse_args(argv)


def main() -> None:
    global OUT_DIR, WORK_DIR
    args = parse_args()
    OUT_DIR = Path(args.out).resolve()
    if args.work_dir:
        WORK_DIR = Path(args.work_dir).resolve()
    else:
        WORK_DIR = Path(tempfile.mkdtemp(prefix="vkr_feature_scene_"))
    WORK_DIR.mkdir(parents=True, exist_ok=True)
    ensure_textures(WORK_DIR)
    for name in args.only or list(SCENE_BUILDERS.keys()):
        SCENE_BUILDERS[name]()
        if args.save_blend:
            blend_dir = Path(args.blend_dir)
            blend_dir.mkdir(parents=True, exist_ok=True)
            bpy.ops.wm.save_as_mainfile(filepath=str((blend_dir / f"{name}.blend").resolve()))
    print(f"[feature_scene] done ({', '.join(args.only or list(SCENE_BUILDERS.keys()))})")


if __name__ == "__main__":
    main()
