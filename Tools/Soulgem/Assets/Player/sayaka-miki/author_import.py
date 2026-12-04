"""Imports Sayaka Miki from the Sketchfab glTF (source/sayaka_miki.glb) into source/Sayaka.blend for the Soulgem cook.

Model: "Sayaka Miki - 3D Model" by idgeyoga, CC-BY-4.0
(https://sketchfab.com/3d-models/sayaka-miki-3d-model-58add5ba8bc94979b1fcf3f30436a82d). Credit the author wherever
the game ships.

Run headless (writes the .blend and the textures next to it):
    blender -b --factory-startup --python Tools/Soulgem/Assets/Player/sayaka-miki/author_import.py

The .glb stays the original; this script is the only step between it and Sayaka.blend, so re-running it reproduces
the .blend exactly. The steps are shared with Mami (same exporter): ../idgeyoga_import.py. Here only what is
Sayaka's: her clips are renamed "armature|attack_01" -> "S_Attack01" (S_ = Sayaka, like Madoka's M_ clips), she is
sized standing in S_Idle to SPEC.target_height, and her textures go to ../textures/Sayaka_<material>.png.
Cook with --pivot object --scale 1.
"""

import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ next to the assets
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import idgeyoga_import  # noqa: E402  (needs the path above)

SPEC = idgeyoga_import.ImportSpec(
    name="Sayaka",
    clip_prefix="S_",
    target_height=1.70,  # m, standing in S_Idle, feet to top of the hair (Madoka is cooked to ~1.76 m)
    glb=os.path.join(HERE, "source", "sayaka_miki.glb"),
    out=os.path.join(HERE, "source", "Sayaka.blend"),
    textures=os.path.join(HERE, "textures"),
)

if __name__ == "__main__":  # blender --python runs it as __main__; verify_import.py imports SPEC
    idgeyoga_import.run(idgeyoga_import.parse_args(SPEC))
