// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lathe post for Centroid CNC12 controls: 2-axis lathes, X as a diameter (or a radius), G96/G97
// with a G50 limit, feed per revolution, G32 threads, G83 peck drilling and G84 tapping on the
// spindle's axis, and the C axis on and off (M51, M50). The manual has no code for a driven
// tool: live tooling needs your machine's codes in the options.
//
// Sources (syntax facts only, paraphrased; docs/ip/IP-POLICY.md):
//   [LM] Centroid CNC12 Lathe Operator's Manual (centroid-cnc12-lathe-operator-manual.pdf, as
//        downloaded from centroidcnc.com in December 2026): 8.2 (program symbols: E/F, N, O, P,
//        Q, R, S, T as Tttoo, U, W, ":" and ";"), 9 (G-codes: the table, 9.1-9.4, 9.6-9.8,
//        9.10, 9.13, 9.15, 9.16, 9.19, 9.30-9.32, 9.36-9.38), 10 (M-functions: 10.2-10.14,
//        10.18, 10.19, 10.21, 10.22), 11.7.46 (Parameter 55) and 11.20 (the lathe C axis).
// No other post processor was used as a source. "Centroid" and "CNC12" name the control the
// output is for (nominative use); OxCAM is not affiliated with Centroid. See
// docs/user/posts/centroid-cnc12.md.
//
// What the control requires, and how this post meets it:
//   - Comments: ";" to the end of the line [LM 8.2.13]; no "%" lines.
//   - Only one M-function per line [LM 10.2]: every M code has its own block.
//   - On the lathe G90 and G92 are turning and threading cycles, not absolute positioning [LM 9]:
//     the program is absolute X/Z throughout and never writes them.
//   - T is Tttoo: the tool and its offset row, a tool change when tt changes [LM 8.2.9]: T0101.
//   - X is a diameter in diameter mode (Parameter 55 = 0, the default), a radius in radius mode;
//     I is always a radius [LM 9.3.2, 11.7.46]: the "X mode" option says which.
//   - G4 P is in seconds [LM 9.4].
//   - G83 X Z R Q drills in pecks, its re-entry gap the control's Parameter 83 [LM 9.31]. G84 taps
//     right-hand, or left-hand after M29 P1 (M29 goes back to right-hand) [LM 9.32, 10.18]; with
//     rigid tapping on the control, Q is the lead on the tapping line. Other cycles are moves.
//   - G28 U0 / G28 W0: X and Z straight to the reference point, where tools change [LM 9.10].
//   - M30 ends the program and restarts it [LM 10.19].
//   - M7 (mist) and M8 (flood) each turn the other off by default [LM 10.10, 10.11].
//   - M10/M11 clamp and release the chuck [LM 10.13, 10.14], for a bar pull.
//   - M51/M50 enable and disable the C axis [LM 10.21, 10.22, 11.20]. The driven tool has no
//     standard code: it is refused until you set "Live tool on" and "off" for your machine.

import { out, number, error } from "oxcam:post";
import { FanucLathe, coolantsOf, latheVerify } from "oxcam:fanuc";

export const manifest = {
  id: "centroid-cnc12-lathe",
  name: "Centroid CNC12 lathe (2-axis, diameter programming, C axis M51/M50)",
  version: "1.0.0",
  engine: 1,
  machines: ["lathe2"],
  extension: "cnc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: ["peck", "tap", "tap_left"],
  multiAxis: "tcp",
  verify: latheVerify,
  workOffsets: [
    { from: 1, to: 6, code: "G{}", start: 54, name: "Standard" },
    { from: 7, to: 18, code: "G54 P{}", start: 1, name: "Extended (option)" },
  ],
};

export const options = [
  { id: "units", label: "Program units", type: "choice", default: "mm", choices: ["mm", "inch"] },
  { id: "xMode", label: "X in the program (Parameter 55)", type: "choice", default: "diameter",
    choices: ["diameter", "radius"] },
  { id: "lineNumbers", label: "Line numbers (N)", type: "bool", default: false },
  { id: "programNumber", label: "Program number line (O; not 9100-9999, which are subprograms)",
    type: "bool", default: false },
  { id: "optionalStop", label: "Optional stop (M1) before each tool change after the first",
    type: "bool", default: false },
  { id: "rigidTapping", label: "Rigid tapping is on: write the lead (Q) on the tapping line",
    type: "bool", default: false },
  // The C axis has standard codes; the driven tool has none in the manual.
  { id: "cAxisOn", label: "C axis on", type: "text", default: "M51" },
  { id: "cAxisOff", label: "C axis off", type: "text", default: "M50" },
  { id: "liveToolOn", label: "Live tool on ({rpm} is the speed; your machine's code)", type: "text",
    default: "" },
  { id: "liveToolOff", label: "Live tool off (your machine's code)", type: "text", default: "" },
  { id: "liveTapAxial", type: "text", default: "",
    label: "Live tap along Z (your machine's blocks, | between them; {rpm} {lead} {x} {y} {z} {c} {r})" },
  { id: "liveTapRadial", type: "text", default: "",
    label: "Live tap across the part (your machine's blocks, | between them; the same values)" },
  { id: "liveTapAxialLeft", type: "text", default: "",
    label: "Live tap along Z, left hand (your machine's blocks, | between them; the same values)" },
  { id: "liveTapRadialLeft", type: "text", default: "",
    label: "Live tap across the part, left hand (your machine's blocks, | between them; the same values)" },
  { id: "polarOn", label: "Polar interpolation on (your machine's blocks, | between them)",
    type: "text", default: "" },
  { id: "polarOff", label: "Polar interpolation off (your machine's blocks, | between them)",
    type: "text", default: "" },
  { id: "polarY", label: "Letter for Y in polar interpolation", type: "text", default: "Y" },
  { id: "polarXDiameter", label: "X is a diameter in polar interpolation", type: "bool",
    default: true },
  { id: "wrapOn", type: "text", default: "",
    label: "Cylindrical interpolation on (your machine's blocks, | between them; {r} radius, {d} diameter)" },
  { id: "wrapOff", label: "Cylindrical interpolation off (your machine's blocks, | between them)",
    type: "text", default: "" },
  { id: "wrapLetter", label: "Letter for the way around, in cylindrical interpolation", type: "text",
    default: "C" },
  { id: "wrapDegrees", label: "That letter is in degrees (otherwise a length on the cylinder)",
    type: "bool", default: true },
  { id: "chuckOpen", label: "Chuck open, for a bar pull (blocks, | between them)", type: "text",
    default: "M11" },
  { id: "chuckClose", label: "Chuck close, for a bar pull (blocks, | between them)", type: "text",
    default: "M10" },
  { id: "barFeederOn", type: "text", default: "",
    label: "Bar feeder on, while the chuck is open (your machine's blocks, | between them)" },
  { id: "barFeederOff", type: "text", default: "",
    label: "Bar feeder off (your machine's blocks, | between them)" },
];

// An option's value, or its default above when the caller left it out.
const DEFAULTS = Object.fromEntries(options.map((o) => [o.id, o.default]));
const optionOf = (values, id) => values?.[id] ?? DEFAULTS[id];

export default class CentroidCnc12Lathe extends FanucLathe {
  constructor(context) {
    // The base reads the live tool, polar, wrap and chuck codes from the options: give it this
    // post's defaults for those the caller left out.
    super({ ...context, options: { ...DEFAULTS, ...(context.options ?? {}) } });
    const opt = (id) => optionOf(this.options, id);
    const inch = opt("units") === "inch";
    this.units = inch ? "in" : "mm";
    this.decimals = inch ? { linear: 4, feed: 2, dwell: 3, rotary: 3, feedPerRev: 4 }
                         : { linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 };
    this.lineNumbers = opt("lineNumbers") ? { start: 10, step: 10, max: 99999 } : null;
    this.commentStyle = "semicolon";
    this.header = [];
    this.safeStart = `G18 ${inch ? "G20" : "G21"} G40 G80 G99`;
    this.toolChangeBlocks = ["T{tool2}{tool2}"];
    this.homeZBlocks = ["G28 U0.", "G28 W0."];
    this.footer = ["G28 U0.", "G28 W0.", "M30"];
    this.coolantCodes = { flood: "M8", mist: "M7", off: "M9" };
    this.spindleCw = "M3";
    this.spindleCcw = "M4";
    this.spindleStop = "M5";
    this.dwellInMilliseconds = false;
    this.radiusX = opt("xMode") === "radius";
  }

  opt(id) {
    return optionOf(this.options, id);
  }

  // -- Program ------------------------------------------------------------------------------

  programBegin(program) {
    if (this.opt("programNumber")) {
      const n = program.number;
      if (!(Number.isInteger(n) && n >= 1 && n <= 9099)) {
        error(`the program number ${n}: CNC12 takes O1 to O9099 for a program (O9100-O9999 ` +
              "are extracted as subprograms): change it, or turn off the program number line");
      }
      out.line(`O${String(n).padStart(4, "0")}`);
    }
    // The base sets these in its programBegin; the comments below come first.
    out.commentStyle = this.commentStyle;
    out.upperComments = this.upperComments;
    out.comment(program.name);
    if (program.project || program.setup) {
      out.comment([program.project, program.setup].filter((s) => s).join(" - "));
    }
    if (program.post) {
      out.comment(`POSTED WITH ${program.post.id} ${program.post.version}` +
                  (program.time ? ` ${program.time}` : ""));
    }
    super.programBegin(program);
    this.seconds = number({ decimals: 3, point: "always" });
    this.toolsChanged = 0;
    this.liveTapRpm = 0; // a live tool for tapping is on: its taps are the user's blocks
    this.cAngle = 0; // [deg] where the last block left the C axis
  }

  // -- Tools, spindle, coolant ----------------------------------------------------------------

  toolChange(i) {
    this.flushPending();
    if (this.toolsChanged > 0 && this.opt("optionalStop")) {
      out.block("M1");
    }
    out.comment(`T${i.tool} ${i.tool_name ?? ""}`);
    super.toolChange(i);
    this.toolsChanged += 1;
  }

  /// M7 and M8 each switch the other off on CNC12: one of them at a time [LM 10.10, 10.11].
  coolant(i) {
    const want = coolantsOf(i);
    if (want.includes("flood") && want.includes("mist")) {
      error("an operation has flood and mist coolant together: on CNC12 M7 and M8 each turn the " +
            "other off, so choose one of them for the operation");
    }
    const missing = want.filter((c) => !this.coolantCodes[c]);
    if (missing.length > 0) {
      error(`an operation uses ${missing.join(" and ")} coolant, which the CNC12 manual has no ` +
            "code for (M7 mist, M8 flood): choose another coolant for the operation");
    }
    this.flushPending();
    super.coolant(i);
  }

  /// The CNC12 manual has no code for a driven tool: milling and drilling with one need the
  /// user's "Live tool on" and "off"; a tap, the user's live-tap blocks (see cycle).
  liveTool(i) {
    if (i.rpm > 0 && !i.tapping && !this.liveToolOff) {
      error(`${this.program.post.name}: the CNC12 manual has no code for a driven tool: set ` +
            `"Live tool on" and "Live tool off" in the post's options for your machine`);
    }
    super.liveTool(i);
    this.liveTapRpm = i.rpm > 0 && i.tapping ? i.rpm : 0;
  }

  rotary(i, force, words) {
    super.rotary(i, force, words);
    if (i.axes?.includes("C") && i.c != null) {
      this.cAngle = i.c;
    }
  }

  // -- Motion ---------------------------------------------------------------------------------

  /// X as a radius in radius mode (Parameter 55 = 1); I is a radius either way [LM 11.7.46].
  axes(target, forceXY, words) {
    if (!this.radiusX || target.x == null || this.polarMode) {
      super.axes(target, forceXY, words);
      return;
    }
    super.axes({ ...target, x: target.x / 2 }, forceXY, words);
    this.position.x = target.x;
  }

  /// After raw G-code: no driven tool is known to be on, so a tap is the main spindle's G84 until
  /// the next live tool instruction says otherwise.
  forgetModes() {
    super.forgetModes();
    this.liveTapRpm = 0;
  }

  /// The user's live-tap blocks take X as the program does: the base writes {x} (and a radial
  /// tap's {r}) as a diameter, so radius mode halves them [LM 9.3.2].
  liveTap(i) {
    if (!this.radiusX) {
      super.liveTap(i);
      return;
    }
    super.liveTap({ ...i, x: i.x / 2, r_plane: i.radial ? i.r_plane / 2 : i.r_plane });
  }

  dwell(i) {
    this.flushPending();
    out.block("G4", "P" + this.seconds.format(i.seconds));
  }

  /// G83 and G84 on the spindle's axis, from the R plane the tool is brought to [LM 9.31, 9.32].
  cycle(i) {
    if (this.onSub && this.subZ === "mirror") {
      super.cycle(i); // refused there
      return;
    }
    const c = i.cycle;
    const left = c.type === "tap_left";
    const code = c.type === "peck" ? "G83" : "G84";
    if (c.type !== "peck" && c.type !== "tap" && !left) {
      error(`${c.type} cycles are not in the CNC12 lathe manual: they should have arrived as moves`);
    }
    if (this.liveTapRpm > 0 && c.type !== "peck") {
      // G84 reverses the main spindle, not a driven tool: the user's live-tap blocks, or refused.
      this.liveTap({ x: i.x, y: i.y, z: c.bottom, c: this.cAngle, rpm: this.liveTapRpm,
                     pitch: c.pitch, r_plane: c.retract, radial: false, left_hand: left });
      this.position.x = i.x;
      this.position.z = c.retract;
      return;
    }
    this.selectPlane();
    const approach = this.takePending();
    approach.unshift(this.motionWord("G0"));
    this.axes({ z: c.retract }, false, approach);
    if (approach.length > 1) {
      out.block(...approach);
    }
    if (left) {
      out.block("M29 P1");
    }
    const words = [code];
    this.motion = code;
    this.axes({ x: i.x, y: i.y }, true, words);
    words.push("Z" + this.length(c.bottom), "R" + this.length(c.retract));
    if (c.type === "peck") {
      words.push("Q" + this.length(c.peck));
    } else if (this.opt("rigidTapping")) {
      words.push("Q" + this.formats.lead.format(this.toUnit(c.pitch)));
    }
    this.lastFeed = null;
    words.push(this.feedWord(c.feed));
    out.block(...words);
    if (left) {
      out.block("M29");
    }
    this.position.z = c.retract;
    this.axisWords[2].reset();
    this.axisWords[2].of(this.toUnit(c.retract));
  }
}
