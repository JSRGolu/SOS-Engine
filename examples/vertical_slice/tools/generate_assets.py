#!/usr/bin/env python3
"""
Deterministic asset generator for SOS Engine v2 vertical-slice game.
Generates:
  - assets/models/hero_rigged.glb   (skinned humanoid, Root/Torso/Arm_R/Hand_R socket, Idle & Run clips)
  - assets/models/ruins_arch.glb    (static PBR stone archway with glowing rune inlay)
  - assets/models/supply_crate.glb  (1x1x1m PBR supply crate for Jolt ConvexHull dynamics)
  - assets/audio/jump_pad.ogg       (Ogg Vorbis spatial jump pad launch SFX)
  - assets/audio/beacon_chime.ogg   (Ogg Vorbis spatial beacon chime SFX)
  - assets/audio/ambient_wind.ogg   (Ogg Vorbis ambient outpost breeze loop)
"""

import json
import math
import os
import random
import struct
import subprocess
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = ROOT / "assets"
MODELS_DIR = ASSETS_DIR / "models"
AUDIO_DIR = ASSETS_DIR / "audio"


class BinBuf:
    def __init__(self):
        self.data = bytearray()

    def pad4(self):
        while len(self.data) % 4 != 0:
            self.data.append(0)

    def add_floats(self, vals):
        self.pad4()
        off = len(self.data)
        self.data.extend(struct.pack("<" + "f" * len(vals), *vals))
        return off, len(self.data) - off

    def add_u16(self, vals):
        self.pad4()
        off = len(self.data)
        self.data.extend(struct.pack("<" + "H" * len(vals), *vals))
        return off, len(self.data) - off

    def add_u8(self, vals):
        self.pad4()
        off = len(self.data)
        self.data.extend(bytes(vals))
        return off, len(self.data) - off


def write_glb(path: Path, gltf_dict: dict, bin_bytes: bytearray):
    json_bytes = json.dumps(gltf_dict, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4 != 0:
        json_bytes += b" "
    bin_pad = bytearray(bin_bytes)
    while len(bin_pad) % 4 != 0:
        bin_pad.append(0)

    total_len = 12 + 8 + len(json_bytes) + (8 + len(bin_pad) if bin_pad else 0)
    out = bytearray()
    out += struct.pack("<III", 0x46546C67, 2, total_len)
    out += struct.pack("<II", len(json_bytes), 0x4E4F534A)
    out += json_bytes
    if bin_pad:
        out += struct.pack("<II", len(bin_pad), 0x004E4942)
        out += bin_pad
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(out)


def append_box(verts, norms, uvs, indices, joints, weights, center, half, joint_idx=0):
    cx, cy, cz = center
    hx, hy, hz = half
    faces = [
        # normal, 4 corners (CCW from outside)
        ((0, 0, 1), [(-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz)]),
        ((0, 0, -1), [(hx, -hy, -hz), (-hx, -hy, -hz), (-hx, hy, -hz), (hx, hy, -hz)]),
        ((1, 0, 0), [(hx, -hy, hz), (hx, -hy, -hz), (hx, hy, -hz), (hx, hy, hz)]),
        ((-1, 0, 0), [(-hx, -hy, -hz), (-hx, -hy, hz), (-hx, hy, hz), (-hx, hy, -hz)]),
        ((0, 1, 0), [(-hx, hy, hz), (hx, hy, hz), (hx, hy, -hz), (-hx, hy, -hz)]),
        ((0, -1, 0), [(-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz), (-hx, -hy, hz)]),
    ]
    face_uvs = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
    for n, corners in faces:
        base = len(verts) // 3
        for (x, y, z), (u, v) in zip(corners, face_uvs):
            verts.extend([cx + x, cy + y, cz + z])
            norms.extend([float(n[0]), float(n[1]), float(n[2])])
            uvs.extend([u, v])
            if joints is not None:
                joints.extend([joint_idx, 0, 0, 0])
                weights.extend([1.0, 0.0, 0.0, 0.0])
        indices.extend([base, base + 1, base + 2, base, base + 2, base + 3])


def min_max_vec3(flat_verts):
    xs = flat_verts[0::3]
    ys = flat_verts[1::3]
    zs = flat_verts[2::3]
    return [min(xs), min(ys), min(zs)], [max(xs), max(ys), max(zs)]


def quat_from_euler_x(rad: float):
    half = 0.5 * rad
    return [math.sin(half), 0.0, 0.0, math.cos(half)]


def quat_from_euler_y(rad: float):
    half = 0.5 * rad
    return [0.0, math.sin(half), 0.0, math.cos(half)]


def quat_from_euler_z(rad: float):
    half = 0.5 * rad
    return [0.0, 0.0, math.sin(half), math.cos(half)]


def inv_translation_mat4(tx: float, ty: float, tz: float):
    # Column-major 4x4 matrix translating by (-tx, -ty, -tz)
    return [
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        -tx, -ty, -tz, 1.0,
    ]


def build_hero_rigged_glb(out_path: Path):
    """
    Rigged humanoid explorer with 8 joints:
      0: Root  (world 0, 0, 0)
      1: Torso (child of Root, local 0, 0.90, 0 -> world 0, 0.90, 0)
      2: Head  (child of Torso, local 0, 0.55, 0 -> world 0, 1.45, 0)
      3: Arm_L (child of Torso, local -0.36, 0.30, 0 -> world -0.36, 1.20, 0)
      4: Arm_R (child of Torso, local +0.36, 0.30, 0 -> world +0.36, 1.20, 0)
      5: Hand_R(child of Arm_R, local 0, -0.44, 0.08 -> world +0.36, 0.76, 0.08)
      6: Leg_L (child of Root, local -0.15, 0.75, 0 -> world -0.15, 0.75, 0)
      7: Leg_R (child of Root, local +0.15, 0.75, 0 -> world +0.15, 0.75, 0)
    Note: Mesh node is node 0; joints are nodes 1..8.
    """
    # Split into 2 primitives so armor & visor/accent have distinct PBR materials:
    # Primitive 0: Armor & limbs (teal-blue & dark slate)
    p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w = [], [], [], [], [], []
    # Primitive 1: Glowing cyan visor & Hand_R beacon core
    p1_v, p1_n, p1_uv, p1_i, p1_j, p1_w = [], [], [], [], [], []

    # Torso chest + waist (joint 1: Torso at y=0.90)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.0, 1.02, 0.0), (0.24, 0.28, 0.14), joint_idx=1)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.0, 0.78, 0.0), (0.20, 0.10, 0.12), joint_idx=1)
    # Backpack (joint 1: Torso)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.0, 1.05, -0.18), (0.16, 0.20, 0.08), joint_idx=1)
    # Head helmet (joint 2: Head at y=1.45)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.0, 1.50, 0.0), (0.17, 0.17, 0.17), joint_idx=2)
    # Arms (joint 3: Arm_L, joint 4: Arm_R)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (-0.36, 1.00, 0.0), (0.09, 0.24, 0.09), joint_idx=3)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.36, 1.00, 0.0), (0.09, 0.24, 0.09), joint_idx=4)
    # Hand_R gauntlet (joint 5: Hand_R at (0.36, 0.76, 0.08))
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.36, 0.76, 0.08), (0.08, 0.08, 0.10), joint_idx=5)
    # Legs (joint 6: Leg_L, joint 7: Leg_R)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (-0.15, 0.38, 0.0), (0.10, 0.38, 0.11), joint_idx=6)
    append_box(p0_v, p0_n, p0_uv, p0_i, p0_j, p0_w, (0.15, 0.38, 0.0), (0.10, 0.38, 0.11), joint_idx=7)

    # Emissive visor + backpack core + Hand_R scanner emitter
    append_box(p1_v, p1_n, p1_uv, p1_i, p1_j, p1_w, (0.0, 1.52, 0.16), (0.13, 0.055, 0.03), joint_idx=2)
    append_box(p1_v, p1_n, p1_uv, p1_i, p1_j, p1_w, (0.0, 1.08, -0.25), (0.07, 0.09, 0.025), joint_idx=1)
    append_box(p1_v, p1_n, p1_uv, p1_i, p1_j, p1_w, (0.36, 0.76, 0.18), (0.045, 0.045, 0.045), joint_idx=5)

    bin_buf = BinBuf()
    # Primitive 0 buffers
    p0_bv_v = bin_buf.add_floats(p0_v)
    p0_bv_n = bin_buf.add_floats(p0_n)
    p0_bv_uv = bin_buf.add_floats(p0_uv)
    p0_bv_j = bin_buf.add_u8(p0_j)
    p0_bv_w = bin_buf.add_floats(p0_w)
    p0_bv_i = bin_buf.add_u16(p0_i)

    # Primitive 1 buffers
    p1_bv_v = bin_buf.add_floats(p1_v)
    p1_bv_n = bin_buf.add_floats(p1_n)
    p1_bv_uv = bin_buf.add_floats(p1_uv)
    p1_bv_j = bin_buf.add_u8(p1_j)
    p1_bv_w = bin_buf.add_floats(p1_w)
    p1_bv_i = bin_buf.add_u16(p1_i)

    # Inverse bind matrices for 8 joints
    ibm = (
        inv_translation_mat4(0.0, 0.0, 0.0)
        + inv_translation_mat4(0.0, 0.90, 0.0)
        + inv_translation_mat4(0.0, 1.45, 0.0)
        + inv_translation_mat4(-0.36, 1.20, 0.0)
        + inv_translation_mat4(0.36, 1.20, 0.0)
        + inv_translation_mat4(0.36, 0.76, 0.08)
        + inv_translation_mat4(-0.15, 0.75, 0.0)
        + inv_translation_mat4(0.15, 0.75, 0.0)
    )
    bv_ibm = bin_buf.add_floats(ibm)

    # Clip 0: "Idle" (duration 1.6s, 5 keyframes)
    idle_t = [0.0, 0.4, 0.8, 1.2, 1.6]
    idle_torso_pos = [
        0.0, 0.90, 0.0,
        0.0, 0.925, 0.0,
        0.0, 0.95, 0.0,
        0.0, 0.925, 0.0,
        0.0, 0.90, 0.0,
    ]
    idle_arm_r_rot = []
    idle_hand_r_pos = []
    for k in range(5):
        ang = 0.08 * math.sin(2.0 * math.pi * k / 4.0)
        idle_arm_r_rot.extend(quat_from_euler_x(ang))
        idle_hand_r_pos.extend([0.0, -0.44 + 0.02 * math.sin(2.0 * math.pi * k / 4.0), 0.08])

    bv_idle_t = bin_buf.add_floats(idle_t)
    bv_idle_torso_pos = bin_buf.add_floats(idle_torso_pos)
    bv_idle_arm_r_rot = bin_buf.add_floats(idle_arm_r_rot)
    bv_idle_hand_r_pos = bin_buf.add_floats(idle_hand_r_pos)

    # Clip 1: "Run" (duration 0.6s, 5 keyframes)
    run_t = [0.0, 0.15, 0.30, 0.45, 0.60]
    run_torso_pos = [
        0.0, 0.86, 0.0,
        0.0, 0.98, 0.0,
        0.0, 0.86, 0.0,
        0.0, 0.98, 0.0,
        0.0, 0.86, 0.0,
    ]
    run_torso_rot = quat_from_euler_x(-0.18) * 5
    run_arm_r_rot = []
    run_arm_l_rot = []
    run_leg_l_rot = []
    run_leg_r_rot = []
    run_hand_r_pos = []
    for k in range(5):
        phase = 2.0 * math.pi * k / 4.0
        swing = 0.85 * math.sin(phase)
        run_arm_r_rot.extend(quat_from_euler_x(swing))
        run_arm_l_rot.extend(quat_from_euler_x(-swing))
        run_leg_l_rot.extend(quat_from_euler_x(0.80 * math.sin(phase)))
        run_leg_r_rot.extend(quat_from_euler_x(-0.80 * math.sin(phase)))
        run_hand_r_pos.extend([0.04 * math.cos(phase), -0.40, 0.24 + 0.08 * math.sin(phase)])

    bv_run_t = bin_buf.add_floats(run_t)
    bv_run_torso_pos = bin_buf.add_floats(run_torso_pos)
    bv_run_torso_rot = bin_buf.add_floats(run_torso_rot)
    bv_run_arm_r_rot = bin_buf.add_floats(run_arm_r_rot)
    bv_run_arm_l_rot = bin_buf.add_floats(run_arm_l_rot)
    bv_run_leg_l_rot = bin_buf.add_floats(run_leg_l_rot)
    bv_run_leg_r_rot = bin_buf.add_floats(run_leg_r_rot)
    bv_run_hand_r_pos = bin_buf.add_floats(run_hand_r_pos)

    p0_min, p0_max = min_max_vec3(p0_v)
    p1_min, p1_max = min_max_vec3(p1_v)

    bvs = [
        p0_bv_v, p0_bv_n, p0_bv_uv, p0_bv_j, p0_bv_w, p0_bv_i,
        p1_bv_v, p1_bv_n, p1_bv_uv, p1_bv_j, p1_bv_w, p1_bv_i,
        bv_ibm,
        bv_idle_t, bv_idle_torso_pos, bv_idle_arm_r_rot, bv_idle_hand_r_pos,
        bv_run_t, bv_run_torso_pos, bv_run_torso_rot,
        bv_run_arm_r_rot, bv_run_arm_l_rot, bv_run_leg_l_rot, bv_run_leg_r_rot, bv_run_hand_r_pos,
    ]
    buffer_views = [{"buffer": 0, "byteOffset": off, "byteLength": ln} for (off, ln) in bvs]

    p0_vc = len(p0_v) // 3
    p1_vc = len(p1_v) // 3
    accessors = [
        # 0..5: prim 0
        {"bufferView": 0, "componentType": 5126, "count": p0_vc, "type": "VEC3", "min": p0_min, "max": p0_max},
        {"bufferView": 1, "componentType": 5126, "count": p0_vc, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": p0_vc, "type": "VEC2"},
        {"bufferView": 3, "componentType": 5121, "count": p0_vc, "type": "VEC4"},
        {"bufferView": 4, "componentType": 5126, "count": p0_vc, "type": "VEC4"},
        {"bufferView": 5, "componentType": 5123, "count": len(p0_i), "type": "SCALAR"},
        # 6..11: prim 1
        {"bufferView": 6, "componentType": 5126, "count": p1_vc, "type": "VEC3", "min": p1_min, "max": p1_max},
        {"bufferView": 7, "componentType": 5126, "count": p1_vc, "type": "VEC3"},
        {"bufferView": 8, "componentType": 5126, "count": p1_vc, "type": "VEC2"},
        {"bufferView": 9, "componentType": 5121, "count": p1_vc, "type": "VEC4"},
        {"bufferView": 10, "componentType": 5126, "count": p1_vc, "type": "VEC4"},
        {"bufferView": 11, "componentType": 5123, "count": len(p1_i), "type": "SCALAR"},
        # 12: IBM
        {"bufferView": 12, "componentType": 5126, "count": 8, "type": "MAT4"},
        # 13..16: Idle
        {"bufferView": 13, "componentType": 5126, "count": 5, "type": "SCALAR", "min": [0.0], "max": [1.6]},
        {"bufferView": 14, "componentType": 5126, "count": 5, "type": "VEC3"},
        {"bufferView": 15, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 16, "componentType": 5126, "count": 5, "type": "VEC3"},
        # 17..24: Run
        {"bufferView": 17, "componentType": 5126, "count": 5, "type": "SCALAR", "min": [0.0], "max": [0.6]},
        {"bufferView": 18, "componentType": 5126, "count": 5, "type": "VEC3"},
        {"bufferView": 19, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 20, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 21, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 22, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 23, "componentType": 5126, "count": 5, "type": "VEC4"},
        {"bufferView": 24, "componentType": 5126, "count": 5, "type": "VEC3"},
    ]

    gltf = {
        "asset": {"version": "2.0", "generator": "SOS-Engine vertical_slice generate_assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, 1]}],
        "buffers": [{"byteLength": len(bin_buf.data)}],
        "bufferViews": buffer_views,
        "accessors": accessors,
        "materials": [
            {
                "name": "HeroArmor",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.18, 0.48, 0.82, 1.0],
                    "metallicFactor": 0.25,
                    "roughnessFactor": 0.45,
                },
            },
            {
                "name": "HeroVisorGlow",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.22, 0.92, 1.0, 1.0],
                    "metallicFactor": 0.1,
                    "roughnessFactor": 0.2,
                },
                "emissiveFactor": [0.35, 0.95, 1.0],
            },
        ],
        "meshes": [
            {
                "name": "HeroMesh",
                "primitives": [
                    {
                        "attributes": {
                            "POSITION": 0,
                            "NORMAL": 1,
                            "TEXCOORD_0": 2,
                            "JOINTS_0": 3,
                            "WEIGHTS_0": 4,
                        },
                        "indices": 5,
                        "material": 0,
                    },
                    {
                        "attributes": {
                            "POSITION": 6,
                            "NORMAL": 7,
                            "TEXCOORD_0": 8,
                            "JOINTS_0": 9,
                            "WEIGHTS_0": 10,
                        },
                        "indices": 11,
                        "material": 1,
                    },
                ],
            }
        ],
        "skins": [{"name": "HeroSkin", "joints": [1, 2, 3, 4, 5, 6, 7, 8], "inverseBindMatrices": 12}],
        "nodes": [
            {"name": "HeroModel", "mesh": 0, "skin": 0},
            {"name": "Root", "translation": [0.0, 0.0, 0.0], "children": [2, 7, 8]},
            {"name": "Torso", "translation": [0.0, 0.90, 0.0], "children": [3, 4, 5]},
            {"name": "Head", "translation": [0.0, 0.55, 0.0]},
            {"name": "Arm_L", "translation": [-0.36, 0.30, 0.0]},
            {"name": "Arm_R", "translation": [0.36, 0.30, 0.0], "children": [6]},
            {"name": "Hand_R", "translation": [0.0, -0.44, 0.08]},
            {"name": "Leg_L", "translation": [-0.15, 0.75, 0.0]},
            {"name": "Leg_R", "translation": [0.15, 0.75, 0.0]},
        ],
        "animations": [
            {
                "name": "Idle",
                "samplers": [
                    {"input": 13, "output": 14, "interpolation": "LINEAR"},
                    {"input": 13, "output": 15, "interpolation": "LINEAR"},
                    {"input": 13, "output": 16, "interpolation": "LINEAR"},
                ],
                "channels": [
                    {"sampler": 0, "target": {"node": 2, "path": "translation"}},
                    {"sampler": 1, "target": {"node": 5, "path": "rotation"}},
                    {"sampler": 2, "target": {"node": 6, "path": "translation"}},
                ],
            },
            {
                "name": "Run",
                "samplers": [
                    {"input": 17, "output": 18, "interpolation": "LINEAR"},
                    {"input": 17, "output": 19, "interpolation": "LINEAR"},
                    {"input": 17, "output": 20, "interpolation": "LINEAR"},
                    {"input": 17, "output": 21, "interpolation": "LINEAR"},
                    {"input": 17, "output": 22, "interpolation": "LINEAR"},
                    {"input": 17, "output": 23, "interpolation": "LINEAR"},
                    {"input": 17, "output": 24, "interpolation": "LINEAR"},
                ],
                "channels": [
                    {"sampler": 0, "target": {"node": 2, "path": "translation"}},
                    {"sampler": 1, "target": {"node": 2, "path": "rotation"}},
                    {"sampler": 2, "target": {"node": 5, "path": "rotation"}},
                    {"sampler": 3, "target": {"node": 4, "path": "rotation"}},
                    {"sampler": 4, "target": {"node": 7, "path": "rotation"}},
                    {"sampler": 5, "target": {"node": 8, "path": "rotation"}},
                    {"sampler": 6, "target": {"node": 6, "path": "translation"}},
                ],
            },
        ],
    }
    write_glb(out_path, gltf, bin_buf.data)


def build_ruins_arch_glb(out_path: Path):
    # Stone archway: 5.6m wide, 4.4m tall, base at y=0
    p0_v, p0_n, p0_uv, p0_i = [], [], [], []
    p1_v, p1_n, p1_uv, p1_i = [], [], [], []

    # Left & right pillar plinths + columns + capitals + top lintel
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (-2.2, 0.25, 0.0), (0.65, 0.25, 0.65))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (2.2, 0.25, 0.0), (0.65, 0.25, 0.65))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (-2.2, 2.0, 0.0), (0.48, 1.50, 0.48))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (2.2, 2.0, 0.0), (0.48, 1.50, 0.48))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (-2.2, 3.65, 0.0), (0.62, 0.18, 0.62))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (2.2, 3.65, 0.0), (0.62, 0.18, 0.62))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (0.0, 4.10, 0.0), (3.00, 0.30, 0.64))
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (0.0, 4.48, 0.0), (2.40, 0.12, 0.46))

    # Glowing bronze/cyan rune inlay strips on pillars & keystone
    append_box(p1_v, p1_n, p1_uv, p1_i, None, None, (-2.2, 2.1, 0.49), (0.12, 0.90, 0.03))
    append_box(p1_v, p1_n, p1_uv, p1_i, None, None, (2.2, 2.1, 0.49), (0.12, 0.90, 0.03))
    append_box(p1_v, p1_n, p1_uv, p1_i, None, None, (0.0, 4.10, 0.65), (0.55, 0.16, 0.04))

    bin_buf = BinBuf()
    b0_v = bin_buf.add_floats(p0_v)
    b0_n = bin_buf.add_floats(p0_n)
    b0_uv = bin_buf.add_floats(p0_uv)
    b0_i = bin_buf.add_u16(p0_i)

    b1_v = bin_buf.add_floats(p1_v)
    b1_n = bin_buf.add_floats(p1_n)
    b1_uv = bin_buf.add_floats(p1_uv)
    b1_i = bin_buf.add_u16(p1_i)

    p0_min, p0_max = min_max_vec3(p0_v)
    p1_min, p1_max = min_max_vec3(p1_v)
    vc0, vc1 = len(p0_v) // 3, len(p1_v) // 3

    gltf = {
        "asset": {"version": "2.0", "generator": "SOS-Engine vertical_slice generate_assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "buffers": [{"byteLength": len(bin_buf.data)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": o, "byteLength": l}
            for (o, l) in [b0_v, b0_n, b0_uv, b0_i, b1_v, b1_n, b1_uv, b1_i]
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": vc0, "type": "VEC3", "min": p0_min, "max": p0_max},
            {"bufferView": 1, "componentType": 5126, "count": vc0, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": vc0, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(p0_i), "type": "SCALAR"},
            {"bufferView": 4, "componentType": 5126, "count": vc1, "type": "VEC3", "min": p1_min, "max": p1_max},
            {"bufferView": 5, "componentType": 5126, "count": vc1, "type": "VEC3"},
            {"bufferView": 6, "componentType": 5126, "count": vc1, "type": "VEC2"},
            {"bufferView": 7, "componentType": 5123, "count": len(p1_i), "type": "SCALAR"},
        ],
        "materials": [
            {
                "name": "WeatheredLimestone",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.64, 0.62, 0.56, 1.0],
                    "metallicFactor": 0.05,
                    "roughnessFactor": 0.86,
                },
            },
            {
                "name": "RuneInlay",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.20, 0.78, 0.88, 1.0],
                    "metallicFactor": 0.45,
                    "roughnessFactor": 0.30,
                },
                "emissiveFactor": [0.16, 0.68, 0.78],
            },
        ],
        "meshes": [
            {
                "name": "RuinsArch",
                "primitives": [
                    {"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0},
                    {"attributes": {"POSITION": 4, "NORMAL": 5, "TEXCOORD_0": 6}, "indices": 7, "material": 1},
                ],
            }
        ],
        "nodes": [{"name": "RuinsArchRoot", "mesh": 0}],
    }
    write_glb(out_path, gltf, bin_buf.data)


def build_supply_crate_glb(out_path: Path):
    # 1.0 x 1.0 x 1.0 m crate centered at origin [-0.5, 0.5]^3
    p0_v, p0_n, p0_uv, p0_i = [], [], [], []
    p1_v, p1_n, p1_uv, p1_i = [], [], [], []

    # Wooden core
    append_box(p0_v, p0_n, p0_uv, p0_i, None, None, (0.0, 0.0, 0.0), (0.46, 0.46, 0.46))

    # Metallic reinforcement frame edges (top/bottom caps + corner ribs)
    for sy in (-0.45, 0.45):
        append_box(p1_v, p1_n, p1_uv, p1_i, None, None, (0.0, sy, 0.0), (0.50, 0.05, 0.50))
    for sx in (-0.44, 0.44):
        for sz in (-0.44, 0.44):
            append_box(p1_v, p1_n, p1_uv, p1_i, None, None, (sx, 0.0, sz), (0.06, 0.45, 0.06))

    bin_buf = BinBuf()
    b0_v = bin_buf.add_floats(p0_v)
    b0_n = bin_buf.add_floats(p0_n)
    b0_uv = bin_buf.add_floats(p0_uv)
    b0_i = bin_buf.add_u16(p0_i)

    b1_v = bin_buf.add_floats(p1_v)
    b1_n = bin_buf.add_floats(p1_n)
    b1_uv = bin_buf.add_floats(p1_uv)
    b1_i = bin_buf.add_u16(p1_i)

    p0_min, p0_max = min_max_vec3(p0_v)
    p1_min, p1_max = min_max_vec3(p1_v)
    vc0, vc1 = len(p0_v) // 3, len(p1_v) // 3

    gltf = {
        "asset": {"version": "2.0", "generator": "SOS-Engine vertical_slice generate_assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "buffers": [{"byteLength": len(bin_buf.data)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": o, "byteLength": l}
            for (o, l) in [b0_v, b0_n, b0_uv, b0_i, b1_v, b1_n, b1_uv, b1_i]
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": vc0, "type": "VEC3", "min": p0_min, "max": p0_max},
            {"bufferView": 1, "componentType": 5126, "count": vc0, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": vc0, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(p0_i), "type": "SCALAR"},
            {"bufferView": 4, "componentType": 5126, "count": vc1, "type": "VEC3", "min": p1_min, "max": p1_max},
            {"bufferView": 5, "componentType": 5126, "count": vc1, "type": "VEC3"},
            {"bufferView": 6, "componentType": 5126, "count": vc1, "type": "VEC2"},
            {"bufferView": 7, "componentType": 5123, "count": len(p1_i), "type": "SCALAR"},
        ],
        "materials": [
            {
                "name": "CrateTimber",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.62, 0.43, 0.24, 1.0],
                    "metallicFactor": 0.05,
                    "roughnessFactor": 0.78,
                },
            },
            {
                "name": "CrateSteelTrim",
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.32, 0.36, 0.40, 1.0],
                    "metallicFactor": 0.85,
                    "roughnessFactor": 0.35,
                },
            },
        ],
        "meshes": [
            {
                "name": "SupplyCrate",
                "primitives": [
                    {"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0},
                    {"attributes": {"POSITION": 4, "NORMAL": 5, "TEXCOORD_0": 6}, "indices": 7, "material": 1},
                ],
            }
        ],
        "nodes": [{"name": "SupplyCrateRoot", "mesh": 0}],
    }
    write_glb(out_path, gltf, bin_buf.data)


def encode_ogg_from_samples(samples_float, sample_rate: int, out_ogg: Path):
    out_ogg.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        wav_path = Path(tf.name)
    try:
        pcm = bytearray()
        for s in samples_float:
            clamped = max(-1.0, min(1.0, s))
            pcm.extend(struct.pack("<h", int(round(clamped * 32767.0))))
        with wave.open(str(wav_path), "wb") as wf:
            wf.setnchannels(1)
            wf.setsampwidth(2)
            wf.setframerate(sample_rate)
            wf.writeframes(pcm)
        subprocess.run(
            ["/usr/bin/oggenc", "-Q", "-q", "4", "-o", str(out_ogg), str(wav_path)],
            check=True,
        )
    finally:
        if wav_path.exists():
            wav_path.unlink()


def generate_audio():
    sr = 48000

    # 1. jump_pad.ogg: 0.55s rising sci-fi launch sweep + sub thump
    dur1 = 0.55
    n1 = int(sr * dur1)
    s1 = []
    phase = 0.0
    for i in range(n1):
        t = i / sr
        freq = 160.0 + 760.0 * (t / dur1) ** 1.3
        phase += 2.0 * math.pi * freq / sr
        env = min(1.0, t / 0.015) * math.exp(-3.8 * t)
        thump = math.sin(2.0 * math.pi * 95.0 * t) * math.exp(-18.0 * t)
        val = 0.55 * env * (0.7 * math.sin(phase) + 0.3 * math.sin(2.0 * phase)) + 0.35 * thump
        s1.append(val)
    encode_ogg_from_samples(s1, sr, AUDIO_DIR / "jump_pad.ogg")

    # 2. beacon_chime.ogg: 0.85s crystalline C-major arpeggio chime
    dur2 = 0.85
    n2 = int(sr * dur2)
    notes = [(523.25, 0.0), (659.25, 0.08), (783.99, 0.16), (1046.50, 0.24)]
    s2 = []
    for i in range(n2):
        t = i / sr
        v = 0.0
        for f, onset in notes:
            if t >= onset:
                dt = t - onset
                env = min(1.0, dt / 0.008) * math.exp(-4.5 * dt)
                v += env * (0.7 * math.sin(2.0 * math.pi * f * dt) + 0.25 * math.sin(4.0 * math.pi * f * dt))
        s2.append(0.32 * v)
    encode_ogg_from_samples(s2, sr, AUDIO_DIR / "beacon_chime.ogg")

    # 3. ambient_wind.ogg: 2.5s seamless loopable filtered breeze + soft harmonic drone
    dur3 = 2.5
    n3 = int(sr * dur3)
    rng = random.Random(42)
    raw_noise = [rng.uniform(-1.0, 1.0) for _ in range(n3)]
    # Smooth low-pass filter twice for soft wind noise, wrapped cleanly for looping
    lp = [0.0] * n3
    acc = 0.0
    for idx in range(n3 * 2):
        x = raw_noise[idx % n3]
        acc = acc * 0.965 + x * 0.035
        lp[idx % n3] = acc
    s3 = []
    for i in range(n3):
        t = i / sr
        # Integer cycles in 2.5s so loop boundary is seamless
        mod = 0.55 + 0.45 * math.sin(2.0 * math.pi * 0.4 * t)
        drone = 0.06 * math.sin(2.0 * math.pi * 110.0 * t) + 0.04 * math.sin(2.0 * math.pi * 164.8 * t)
        s3.append(0.65 * mod * lp[i] + drone)
    encode_ogg_from_samples(s3, sr, AUDIO_DIR / "ambient_wind.ogg")


def main():
    build_hero_rigged_glb(MODELS_DIR / "hero_rigged.glb")
    build_ruins_arch_glb(MODELS_DIR / "ruins_arch.glb")
    build_supply_crate_glb(MODELS_DIR / "supply_crate.glb")
    generate_audio()
    print("Generated vertical_slice GLB models and OGG audio assets:")
    for p in sorted(list(MODELS_DIR.glob("*.glb")) + list(AUDIO_DIR.glob("*.ogg"))):
        print(f"  {p.relative_to(ROOT)} ({p.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
