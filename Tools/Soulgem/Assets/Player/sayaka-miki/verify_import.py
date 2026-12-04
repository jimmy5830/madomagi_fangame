"""Checks that author_import.py's rig rework leaves every clip's deformation unchanged (idgeyoga_import.verify):

    blender -b --factory-startup --python-exit-code 1 --python Tools/Soulgem/Assets/Player/sayaka-miki/verify_import.py

Writes nothing; exits non-zero if any vertex moves more than the tolerance (relative to the model's height).
"""

import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ next to the asset
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from author_import import SPEC, idgeyoga_import  # noqa: E402  (needs the path above)

idgeyoga_import.verify(SPEC)
