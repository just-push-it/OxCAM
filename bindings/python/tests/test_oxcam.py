# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Smoke tests of the Python bindings: python test_oxcam.py <fixture dir> <data dir>."""

import ast
import os
import struct
import sys
import tempfile
import zlib

import oxcam


def check(condition, message):
    if not condition:
        raise AssertionError(message)
    print("ok:", message)


def png_pixels(png):
    """Width, height and RGB rows of an 8-bit RGB PNG, as render writes it."""
    if not png.startswith(b"\x89PNG\r\n\x1a\n"):
        raise AssertionError("not a PNG")
    at, idat, width, height = 8, b"", 0, 0
    while at < len(png):
        length, kind = struct.unpack(">I4s", png[at:at + 8])
        body = png[at + 8:at + 8 + length]
        if kind == b"IHDR":
            width, height, depth, colour = struct.unpack(">IIBB", body[:10])
            if depth != 8 or colour != 2:
                raise AssertionError("not an 8-bit RGB PNG")
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    raw, stride, rows, prev = zlib.decompress(idat), width * 3, [], bytearray(width * 3)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 3] if i >= 3 else 0
            b = prev[i]
            c = prev[i - 3] if i >= 3 else 0
            if kind == 1:
                line[i] = (line[i] + a) & 0xFF
            elif kind == 2:
                line[i] = (line[i] + b) & 0xFF
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xFF
            elif kind == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        rows.append(line)
        prev = line
    return width, height, rows


def drawn_percent(rows):
    """Percent of pixels unlike their row's background (its left edge), as oxcam-png-check."""
    drawn = total = 0
    for row in rows:
        for x in range(0, len(row), 3):
            drawn += max(abs(row[x + k] - row[k]) for k in range(3)) > 8
            total += 1
    return 100.0 * drawn / total


def main(fixtures, data):
    sample = os.path.join(fixtures, "sample_project.ocam")
    check(oxcam.__version__.count(".") == 2, f"version {oxcam.__version__}")

    doc = oxcam.Document.open(sample)
    setups = doc.setups
    check(len(setups) == 1 and len(setups[0]["operations"]) == 3, "sample project has 3 operations")
    check(len(doc.tools) == 2, "sample project has 2 tools")

    toolpaths = doc.toolpaths()
    check(all("toolpath" in t and t["stats"]["moves"] > 0 for t in toolpaths), "every operation generates")

    report = doc.simulate(resolution=0.25)
    check(report["comparison"]["gouge_volume"] == 0.0, "simulation finds no gouges")
    check(abs(report["final_volume"] - report["part_volume"]) < 0.005 * report["part_volume"],
          "simulated stock matches the part")

    gcode = doc.post()
    check(gcode.startswith("%") and "M30" in gcode, "built-in post produces a program")
    check(doc.post(post="fanuc-generic-mill") == gcode, "the mill post by id gives the same")
    # Each family on its own line, so that new posts merge without touching the others.
    expected_posts = set()
    expected_posts |= {"fanuc-generic-mill", "fanuc-generic-mill-4axis", "fanuc-generic-lathe"}
    expected_posts |= {"haas-lathe", "haas-classic-mill"}
    expected_posts |= {"centroid-cnc12-mill", "centroid-cnc12-lathe"}
    expected_posts |= {"masso-g3-mill", "masso-g3-lathe"}
    check(expected_posts <= set(oxcam.builtin_posts()), "built-in posts are listed")
    check(os.path.isfile(os.path.join(oxcam.data_directory(), "posts", "fanuc-generic-mill.js")),
          "the module finds the data folder the built-in posts are read from")
    haas = doc.post(post="haas-classic-mill")
    check(haas.startswith("%\nO0") and "M30" in haas, "the Haas-style post by id")

    # A picture of the project, without a window. Where render must work (a CI job with a
    # display), being unavailable fails the test.
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "top.png")
        try:
            png = doc.render(path=path, width=320, height=200, view="top", toolpaths="Pocket")
        except oxcam.RenderUnavailable as e:
            check(e.code in ("NoDisplay", "NoOpenGL", "Unsupported"), f"render unavailable: {e.code}")
            if os.environ.get("OXCAM_TEST_REQUIRE_RENDER") == "1":
                raise AssertionError(f"render must work here: {e.code}: {e}")
            check(not os.path.exists(path), "an unavailable render writes nothing")
        else:
            width, height, rows = png_pixels(png)
            check((width, height) == (320, 200), "render gives a 320 x 200 PNG")
            check(drawn_percent(rows) > 1.0, "the picture is not blank")
            with open(path, "rb") as f:
                check(f.read() == png, "render writes the same picture to path")
            try:
                doc.render(view="sideways")
            except oxcam.Error as e:
                check("view" in str(e), "render refuses an unknown view")
            else:
                raise AssertionError("render drew an unknown view")

    # What a post receives.
    program = doc.nc_program()
    check(program["format"] == "oxcam-ncprogram" and program["version"] == 12
          and program["instructions"] and program["operations"] and program["tools"],
          "NC program dict, version 12")

    # A JavaScript post file with an option.
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "stop-post.js")
        with open(path, "w", encoding="utf-8") as f:
            f.write("""
import { out } from "oxcam:post";
import { FanucMill } from "oxcam:fanuc";
export const manifest = { id: "stop-post", name: "Stop post", version: "1", engine: 1,
                          machines: ["mill3"] };
export const options = [{ id: "optionalStop", label: "Optional stop", type: "bool",
                          default: false }];
export default class extends FanucMill {
  toolChange(i) {
    if (this.options.optionalStop) out.block("M01");
    super.toolChange(i);
  }
}
""")
        check(doc.post(post=path) == gcode, "a JavaScript post file runs")
        stopped = doc.post(post=path, options={"optionalStop": True})
        check(" M01" in stopped and stopped != gcode, "post options reach the post")
        try:
            doc.post(post=path, options={"nope": 1})
        except oxcam.Error as e:
            check("nope" in str(e), "unknown post options raise oxcam.Error")
        else:
            raise AssertionError("an unknown option did not raise")

    # Turning: the shaft project posts with the lathe post.
    shaft = oxcam.Document.open(os.path.join(fixtures, "shaft_project.ocam"))
    lathe_gcode = shaft.post()
    check("G96" in lathe_gcode and "G32" in lathe_gcode, "lathe post: constant surface speed and threads")

    # 4th axis: machine positions with inverse-time feeds.
    rotary = oxcam.Document.open(os.path.join(fixtures, "rotary_project.ocam"))
    rotary_gcode = rotary.post()
    check("G93" in rotary_gcode and " A" in rotary_gcode, "4-axis post: A words, inverse time")
    check(oxcam.backplot(rotary_gcode)["stats"]["cut_length"] > 0, "4-axis program back-plots")

    # 5 axes with tool centre point control.
    five = oxcam.Document.open(os.path.join(fixtures, "dome5_project.ocam"))
    five_text = five.post()
    check("G43.4" in five_text and "G49" in five_text and " C" in five_text,
          "tool centre point control and A/C motion")

    # Editing (ADR-0010): a project from a STEP file to G-code, by commands.
    plate = oxcam.Document.new(name="Plate", model=os.path.join(fixtures, "hole_levels.step"))
    plate.edit("setup.add", name="Op 1",
               stock={"shape": "box", "size": "offset_from_part", "offset_side": 2})
    drill = plate.edit("tool.add", type="drill", diameter=6.0, name="6 mm drill")
    check(drill["presets"][0]["name"] == "Default", "a new tool has the GUI's Default preset")
    holes = plate.query("model.holes", setup="Op 1")["holes"]
    six = next(h["id"] for h in holes if abs(h["diameter"] - 6.0) < 1e-6)
    op = plate.edit("operation.add", setup="Op 1", type="drill", name="Drill 6",
                    geometry={"same_size_as": six}, parameters={"cycle": "peck"})
    check(len(op["geometry"]) == 6 and op["tool"]["name"] == "6 mm drill",
          "operation.add picks the holes of the size and the drill")
    # Coolant (DL-0116): the machine's options, and the operation's own.
    coolant = plate.edit("setup.machine_coolant", setup="Op 1",
                         coolants=["flood", "through_tool"],
                         groups=[{"name": "Flood + TSC", "coolants": ["flood", "through_tool"]}])
    names = [o["name"] for o in coolant["options"]]
    check(names == ["Off", "Flood", "Through spindle", "Flood + TSC"],
          f"the machine's coolant options: {names}")
    op = plate.edit("operation.set", operation="Drill 6",
                    preset_overrides={"coolant": "flood+through_tool"})
    check(op["coolant"]["name"] == "Flood + TSC", f"the operation's coolant: {op['coolant']}")
    op = plate.edit("operation.set", operation="Drill 6", preset_overrides={"coolant": None})
    check(op["coolant"]["coolant"] == "flood", "null takes the preset's coolant again")
    try:
        plate.edit("operation.set", operation="Drill 6", parameters={"nope": 1})
    except oxcam.CommandError as e:
        check(isinstance(e, oxcam.Error) and e.error["path"] == "/parameters/nope",
              "a refused edit raises oxcam.CommandError with the structured error")
    else:
        raise AssertionError("an unknown parameter was accepted")
    try:
        plate.edit("toollib.add", tool={})
    except oxcam.CommandError as e:
        check("ToolLibrary" in str(e), f"a library command is pointed to ToolLibrary: {e}")
    else:
        raise AssertionError("Document.edit ran a tool library command")
    result = plate.batch([("project.set", {"notes": "by Python"}),
                          {"command": "operation.set",
                           "args": {"operation": "Drill 6", "comment": "through"}}],
                         label="two edits")
    check(len(result["results"]) == 2, "a batch runs its commands")
    check(plate.undo()["undone"] == "two edits", "a batch is one undo step")
    plate.redo()
    check("G83" in plate.post(), "the edited project posts")
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "plate.ocam")
        plate.save(path)
        check(not plate.modified, "save marks the project saved")
        again = oxcam.Document.open(path)
        check(again.setups[0]["operations"][0]["name"] == "Drill 6", "the saved project reopens")
        # Not over a file it did not write: another program's save since, or another file.
        again.edit("project.set", name="Saved elsewhere")
        again.save()
        plate.edit("project.set", name="Plate, later")
        try:
            plate.save()
        except oxcam.CommandError as e:
            check("changed on disk" in str(e), "the refusal says the file changed")
        else:
            raise AssertionError("saved over a file another program saved since")
        other = os.path.join(tmp, "other.ocam")
        again.save(other)
        try:
            plate.save(other)
        except oxcam.CommandError as e:
            check("exists" in str(e), "the refusal says the file exists")
        else:
            raise AssertionError("saved over another file")
        plate.save(path, overwrite=True)
        check(oxcam.Document.open(path).name == "Plate, later", "overwrite replaces it")

    lib = oxcam.load_tool_library(os.path.join(data, "tool-libraries", "sample-metric.ocamtools"))
    check(len(lib["tools"]) == 8 and not lib["problems"], "sample tool library loads")

    # A tool library edited by the tool-library commands.
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "shop.ocamtools")
        shop = oxcam.ToolLibrary.new(path, name="Shop")
        check(shop.name == "Shop" and not shop.data["tools"], "a new tool library is empty")
        added = shop.edit("toollib.add", type="flat_end_mill", diameter=6.0, name="6 mm end mill")
        check(added["number"] == 1, "toollib.add numbers the first tool T1")
        shop.edit("toollib.set", tool="T1", number=3)
        with open(path, "rb") as f:
            saved = f.read()
        try:
            shop.edit("toollib.remove", tool="T1")
        except oxcam.CommandError as e:
            check(e.error["command"] == "toollib.remove", "the refusal names its command")
        else:
            raise AssertionError("removing a tool the library has not was accepted")
        with open(path, "rb") as f:
            check(f.read() == saved, "a refused edit leaves the file as it was")
        again = oxcam.ToolLibrary.open(path)
        check([t["number"] for t in again.data["tools"]] == [3], "the edit is saved to the file")

    try:
        oxcam.Document.open(os.path.join(fixtures, "missing.ocam"))
    except oxcam.Error as e:
        check("missing" in str(e) or e, "missing files raise oxcam.Error")
    else:
        raise AssertionError("opening a missing file did not raise")
    check_stub()
    print("all Python binding checks passed")


def check_stub():
    """The type stub parses, names what the module has, and has an overload per command."""
    path = os.path.join(os.path.dirname(oxcam.__file__), "_oxcam.pyi")
    with open(path, encoding="utf-8") as f:
        tree = ast.parse(f.read(), path)
    compile(tree, path, "exec")  # what parsing alone lets through (a parameter named twice)
    check(os.path.exists(os.path.join(os.path.dirname(path), "py.typed")), "py.typed is written")

    def public(names):
        return {n for n in names if not n.startswith("_")}

    top = public(n.name for n in tree.body if isinstance(n, (ast.ClassDef, ast.FunctionDef)))
    check(top == public(dir(oxcam)) - {"annotations"}, f"the stub's names are the module's: {top}")
    literals = {}
    for cls in (n for n in tree.body if isinstance(n, ast.ClassDef)):
        methods = [n for n in cls.body if isinstance(n, ast.FunctionDef)]
        if hasattr(oxcam, cls.name) and cls.name in ("Document", "ToolLibrary"):
            check(public(m.name for m in methods) == public(dir(getattr(oxcam, cls.name))),
                  f"the stub's {cls.name} has the module's methods")
        for m in methods:
            # ast.parse does not catch a parameter named twice (the compiler does).
            names = [a.arg for a in m.args.args + m.args.kwonlyargs]
            check(len(names) == len(set(names)), f"{cls.name}.{m.name} names a parameter once")
            first = m.args.args[1] if len(m.args.args) > 1 else None
            if first is not None and isinstance(first.annotation, ast.Subscript) \
                    and getattr(first.annotation.value, "id", "") == "Literal":
                literals.setdefault((cls.name, m.name), set()).add(first.annotation.slice.value)
    kinds = {}
    for c in oxcam.commands()["commands"]:
        kinds.setdefault(c["kind"], set()).add(c["name"])
    check(literals[("Document", "edit")] == kinds["project_edit"], "an edit overload per edit")
    check(literals[("Document", "query")] == kinds["query"], "a query overload per query")
    library = literals[("ToolLibrary", "edit")]
    check(library <= kinds["library_command"] and len(library) >= len(kinds["library_command"]) - 1,
          "a ToolLibrary.edit overload per library command")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
