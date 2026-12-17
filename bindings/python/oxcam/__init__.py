# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""OxCAM: open-source CAM, from Python.

    import oxcam
    doc = oxcam.Document.new(name="Plate", model="plate.step")
    doc.edit("setup.add", name="Op 1")
    hole = doc.query("model.holes", setup="Op 1")["holes"][0]["id"]
    doc.edit("operation.add", setup="Op 1", type="drill", geometry={"same_size_as": hole})
    doc.save("plate.ocam")                       # edits change memory only until saved

    doc = oxcam.Document.open("part.ocam")
    report = doc.simulate()
    gcode = doc.post()                           # the machine's built-in post
    gcode = doc.post(post="my-post.js",          # or a JavaScript post file (ADR-0006)
                     options={"optionalStop": True})
    program = doc.nc_program()                   # what a post receives, as a dict
    png = doc.render(view="top", path="part.png")  # a picture of the 3D view, as PNG bytes

    lib = oxcam.ToolLibrary.new("shop.ocamtools", name="Shop")   # or ToolLibrary.open(path)
    lib.edit("toollib.add", type="flat_end_mill", diameter=6)    # saved with each edit

Results are plain dicts and lists in the shapes of OxCAM's JSON formats.
"""

import os as _os

if _os.name == "nt":
    # The extension links OpenCASCADE, oneTBB and friends dynamically: look for their DLLs next
    # to the package, in an installed ../../bin, or in OXCAM_DLL_DIR.
    _here = _os.path.dirname(_os.path.abspath(__file__))
    for _d in (_os.environ.get("OXCAM_DLL_DIR"), _here, _os.path.join(_here, "..", "..", "bin")):
        if _d and _os.path.isdir(_d):
            _os.add_dll_directory(_os.path.abspath(_d))

from ._oxcam import (  # noqa: E402
    CommandError,
    Document,
    Error,
    RenderUnavailable,
    ToolLibrary,
    __version__,
    backplot,
    builtin_posts,
    data_directory,
    commands,
    load_tool_library,
)

__all__ = [
    "CommandError",
    "Document",
    "Error",
    "RenderUnavailable",
    "ToolLibrary",
    "__version__",
    "backplot",
    "builtin_posts",
    "data_directory",
    "commands",
    "load_tool_library",
]
