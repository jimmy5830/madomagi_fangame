"""Checks that author_import.py's rig rework leaves every clip's deformation unchanged.

The reference is the importer's own result: the bind-pose rest plus the static pose values it leaves on the rig
(standard glTF skinning, pose x inverse bind). author_import.py then rewrites the rig: those static values move into
the rest pose and the clips (rebase_rest), and the model is scaled, grounded and flattened (normalize). Both steps
must be invisible except for normalize's one known similarity transform. Every clip is posed at SAMPLES frames and
the deformed vertices compared after each step:

    blender -b --factory-startup --python-exit-code 1 --python Tools/Soulgem/Assets/Player/sayaka-miki/verify_import.py

Exits non-zero if any vertex moves more than TOLERANCE (relative to the model's height).
"""

import os
import sys

import bpy
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True  # no __pycache__ next to the asset
import author_import as ai  # noqa: E402  (needs the path above)

SAMPLES = 5           # poses per clip, evenly spaced over its frame range
TOLERANCE = 1e-4      # of the model's height (1.70 m -> 0.17 mm)


def deformed(armature, meshes):
    """{clip: (SAMPLES, vertices, 3)} world-space vertex positions."""
    scene = bpy.context.scene
    out = {}
    for action in sorted(bpy.data.actions, key=lambda a: a.name):
        ai.assign_clip(armature, action.name)
        start, end = action.frame_range
        poses = []
        for k in range(SAMPLES):
            frame = start + (end - start) * k / (SAMPLES - 1)
            scene.frame_set(int(frame), subframe=frame - int(frame))
            depsgraph = bpy.context.evaluated_depsgraph_get()
            points = []
            for obj in meshes:
                evaluated = obj.evaluated_get(depsgraph)
                mesh = evaluated.to_mesh()
                co = np.empty(len(mesh.vertices) * 3)
                mesh.vertices.foreach_get("co", co)
                m = np.array(evaluated.matrix_world)
                points.append(co.reshape(-1, 3) @ m[:3, :3].T + m[:3, 3])
                evaluated.to_mesh_clear()
            poses.append(np.concatenate(points))
        out[action.name] = np.stack(poses)
    armature.animation_data.action = None
    return out


def compare(step, expected, actual, height):
    worst, name = max((float(np.abs(expected[n] - actual[n]).max()), n) for n in expected)
    ok = worst <= TOLERANCE * height
    print(f"[verify_import] {step}: {len(expected)} clips x {SAMPLES} poses, worst vertex difference "
          f"{worst / height * 100:.5f}% of height ({name}) -> {'OK' if ok else 'FAILED'}", flush=True)
    return ok


def main():
    armature, meshes, root = ai.import_glb(os.path.join(HERE, "source", "sayaka_miki.glb"))
    static = ai.read_static_pose(armature)  # before posing anything: clips overwrite the keyed channels
    reference = deformed(armature, meshes)
    extent = np.concatenate([p.reshape(-1, 3) for p in reference.values()])
    height = float(np.ptp(extent[:, 2]))

    ai.set_pose(armature, static)
    ai.rebase_rest(armature, meshes, static)
    ok = compare("rebase_rest", reference, deformed(armature, meshes), height)

    applied = ai.normalize(armature, meshes, root)
    scale = float(np.cbrt(np.linalg.det(applied[:3, :3])))
    moved = {n: p @ applied[:3, :3].T + applied[:3, 3] for n, p in reference.items()}
    ok &= compare("normalize", moved, deformed(armature, meshes), height * scale)
    if not ok:
        sys.exit(1)


main()
