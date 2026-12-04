"""Imports Mami Tomoe from the Sketchfab glTF (source/mami_tomoe.glb) into source/Mami.blend for the Soulgem cook.

Model: "Mami Tomoe - 3D Model" by idgeyoga, CC-BY-4.0
(https://sketchfab.com/3d-models/mami-tomoe-3d-model-dc3ad0990d1a40c8a516311bcc3dfd32). Credit the author wherever
the game ships.

Run headless (writes the .blend and the textures next to it), then author_clips.py on the result:
    blender -b --factory-startup --python Tools/Soulgem/Assets/Player/mami-tomoe/author_import.py

Same exporter as Sayaka, so the steps are shared: ../idgeyoga_import.py. Here only what is Mami's: her clips are
renamed "armature|attack_01" -> "Mami_Attack01" (the game clips author_clips.py derives are mami_*), she is sized
standing in Mami_Idle to SPEC.target_height, and her textures go to ../textures/Mami_<material>.png.
Cook with --pivot object --scale 1.
"""

import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ next to the assets
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import idgeyoga_import  # noqa: E402  (needs the path above)

SPEC = idgeyoga_import.ImportSpec(
    name="Mami",
    clip_prefix="Mami_",
    target_height=1.72,  # m, standing in Mami_Idle, feet to the top of the hat (Sayaka 1.70, Madoka ~1.76)
    glb=os.path.join(HERE, "source", "mami_tomoe.glb"),
    out=os.path.join(HERE, "source", "Mami.blend"),
    textures=os.path.join(HERE, "textures"),
)

if __name__ == "__main__":  # blender --python runs it as __main__; verify_import.py imports SPEC
    idgeyoga_import.run(idgeyoga_import.parse_args(SPEC))
