// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Mill post for Centroid CNC12 controls: 3-axis mills, and a 4th (A) rotary axis as machine
// positions with inverse-time feeds (G93) on the moves that turn it.
//
// Sources (syntax facts only, paraphrased; docs/ip/IP-POLICY.md):
//   [MM] Centroid CNC12 Mill Operator's Manual (centroid-cnc12-mill-operator-manual.pdf, as
//        downloaded from centroidcnc.com in December 2026): 1.9 (the M- and G-code summary),
//        11.2 (program symbols: D, E, F, H, N, O, P, Q, R, S, T, ":" and ";"), 12 (G-codes:
//        12.1-12.4, 12.7-12.9, 12.11, 12.15, 12.16, 12.21, 12.22, 12.28-12.38, 12.39, 12.41,
//        12.43-12.45), 13 (M-functions: 13.2-13.14, 13.19, 13.41), 15.7.4 (Parameter 2) and
//        15.7.41 (Parameter 56).
// No other post processor was used as a source. "Centroid" and "CNC12" name the control the
// output is for (nominative use); OxCAM is not affiliated with Centroid. See
// docs/user/posts/centroid-cnc12.md.
//
// What the control requires, and how this post meets it:
//   - Comments: ";" starts a comment that runs to the end of the line [MM 11.2.13]; parentheses
//     are not comments on CNC12. Comments are written with ";". No "%" lines.
//   - Only one M-function per line [MM 13.2]: every M code has its own block.
//   - G4 and the dwell P of G82 and G89 are in seconds [MM 12.4, 12.28] (Parameter 2 bit 2 off,
//     its default [MM 15.7.4]).
//   - G73/G83 take Q, the peck depth; G73's retract and G83's re-entry gap are the control's
//     Parameters 73 and 83 [MM 12.29, 12.35]. G83's dwell is L, not P, and G73 has none: pecks
//     with a dwell, a reduction or a cumulative depth are posted as moves.
//   - G84 (G74 left hand) taps with F (and S) for a floating holder; with rigid tapping on the
//     control, Q is the lead and is not modal, so it is written on every hole [MM 12.30, 12.36].
//     No G86: bore_stop is posted as moves. No peck tapping, and no G76 or G87 with an angle
//     the post can write (M19 takes none [MM 13.16]): peck taps, fine and back bores are refused.
//   - M6 returns Z home and stops the spindle and coolant itself [MM 13.9]; G43 H applies the
//     length offset [MM 12.16].
//   - Work offsets: G54-G59, and the optional G54 P1-P12 (WCS 7-18) [MM 12.22].
//   - G93: F is the inverse of the move's time in minutes, in every block [MM 12.41] (Parameter
//     56 bit 3 off, its default); G94 returns to units per minute [MM 12.43].
//   - M7 (mist) and M8 (flood) each turn the other off by default [MM 13.10, 13.11]: an operation
//     cannot have both. The manual has no code for air blast or through-spindle coolant.
//   - M10/M11 clamp and release the rotary table [MM 13.13, 13.14] (an option).
//   - Probing moves: M125 (protected positioning) and M115 (until the probe touches), one axis a
//     block, as "Mnnn/<axis><position> P<input> F<feed>" [MM 13.41]. The result is not used: a
//     cycle that sets a work offset is refused (oxcam:fanuc probing).

import { out, number, error } from "oxcam:post";
import { FanucMill, coolantsOf, millVerify } from "oxcam:fanuc";

export const manifest = {
  id: "centroid-cnc12-mill",
  name: "Centroid CNC12 mill (3-axis, 4th axis A with inverse-time feeds)",
  version: "1.0.0",
  engine: 1,
  machines: ["mill3", "mill4_a"],
  extension: "cnc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: ["drill", "dwell", "peck", "chip_break", "tap", "tap_left", "bore", "bore_dwell"],
  multiAxis: "machine",
  verify: millVerify,
  workOffsets: [
    { from: 1, to: 6, code: "G{}", start: 54, name: "Standard" },
    { from: 7, to: 18, code: "G54 P{}", start: 1, name: "Extended (option)" },
  ],
};

export const options = [
  { id: "units", label: "Program units", type: "choice", default: "mm", choices: ["mm", "inch"] },
  { id: "lineNumbers", label: "Line numbers (N)", type: "bool", default: false },
  { id: "programNumber", label: "Program number line (O; not 9100-9999, which are subprograms)",
    type: "bool", default: false },
  { id: "safeStart", label: "Safe start at the top (G17 G40 G49 G80 G90 G94)", type: "bool",
    default: true },
  { id: "optionalStop", label: "Optional stop (M1) before each tool change after the first",
    type: "bool", default: false },
  { id: "homeAtEnd", label: "At the end, return to the reference point (G28)", type: "choice",
    default: "Z", choices: ["Z", "Z, then X and Y"] },
  { id: "rigidTapping", label: "Rigid tapping is on: write the lead (Q) on every tapped hole",
    type: "bool", default: false },
  { id: "rotaryClamp", label: "Release the rotary clamp (M11) to turn A, clamp it again (M10) after",
    type: "bool", default: false },
  { id: "probeInput", type: "number", default: 0, min: -80, max: 80,
    label: "Probe input for probing moves (PLC bit; 0: any probe device, CNC12 5.20 and later)" },
];

// An option's value, or its default above when the caller left it out.
const DEFAULTS = Object.fromEntries(options.map((o) => [o.id, o.default]));
const optionOf = (values, id) => values?.[id] ?? DEFAULTS[id];

const CYCLE_CODES = {
  drill: "G81", dwell: "G82", peck: "G83", chip_break: "G73", tap: "G84", tap_left: "G74",
  bore: "G85", bore_dwell: "G89",
};
// Cycles with a dwell at the bottom, in seconds [MM 12.28].
const BOTTOM_DWELL = new Set(["dwell", "bore_dwell"]);

export default class CentroidCnc12Mill extends FanucMill {
  constructor(context) {
    super(context);
    const opt = (id) => optionOf(this.options, id);
    const inch = opt("units") === "inch";
    this.units = inch ? "in" : "mm";
    this.decimals = inch ? { linear: 4, feed: 2, dwell: 3, rotary: 3, feedPerRev: 4 }
                         : { linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 };
    this.lineNumbers = opt("lineNumbers") ? { start: 10, step: 10, max: 99999 } : null;
    this.commentStyle = "semicolon";
    this.header = [];
    const unitCode = inch ? "G20" : "G21";
    this.fullSafeStart = `G17 ${unitCode} G40 G49 G80 G90 G94`;
    this.safeStart = opt("safeStart") ? this.fullSafeStart : unitCode;
    this.toolChangeBlocks = ["T{tool} M6"];
    this.toolLengthOffset = "G43 H{tool}";
    this.cutterCompOffset = "D{tool}";
    // G28 in incremental mode with Z0: straight to the reference point [MM 12.11].
    this.homeZBlocks = ["G91 G28 Z0.", "G90"];
    this.footer = opt("homeAtEnd") === "Z" ? ["G91 G28 Z0.", "G90", "M30"]
                                           : ["G91 G28 Z0.", "G28 X0. Y0.", "G90", "M30"];
    this.coolantCodes = { flood: "M8", mist: "M7", off: "M9" };
    this.spindleCw = "M3";
    this.spindleCcw = "M4";
    this.spindleStop = "M5";
    this.dwellInMilliseconds = false;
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
    this.clamped = true; // the rotary clamp as the program last left it
  }

  programEnd(program) {
    this.clampRotary();
    super.programEnd(program);
  }

  operationEnd(op) {
    this.clampRotary();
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

  /// M7 and M8 each switch the other off on CNC12: one of them at a time [MM 13.10, 13.11].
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

  // -- Motion ---------------------------------------------------------------------------------

  /// A fine or back bore turns the spindle to the operation's angle. CNC12's M19 is a macro of
  /// the machine's that turns it to a preset position, with no angle [MM 13.16]: refused.
  spindleOrient(i) {
    error("a fine bore or back bore orients the spindle to an angle, and CNC12 has no code for " +
          "that: M19 is a machine macro that turns the spindle to its preset position [MM 13.16]. " +
          "Choose another boring cycle for the operation");
  }

  dwell(i) {
    this.flushPending();
    out.block("G4", "P" + this.seconds.format(i.seconds));
  }

  /// Leaves inverse time before a move whose F is per minute (arcs, cycles).
  feedPerMinute() {
    if (this.inverseTimeMode) {
      this.pending.push("G94");
      this.inverseTimeMode = false;
      this.lastFeed = null;
    }
  }

  arc(i) {
    this.feedPerMinute();
    super.arc(i);
  }

  rapid(i) {
    if (i.axes) this.releaseRotary();
    super.rapid(i);
  }

  linear(i) {
    if (i.axes) this.releaseRotary();
    super.linear(i);
  }

  index(i) {
    this.releaseRotary();
    super.index(i);
    this.clampRotary();
  }

  releaseRotary() {
    if (this.opt("rotaryClamp") && this.clamped) {
      this.flushPending();
      out.block("M11");
      this.clamped = false;
    }
  }

  clampRotary() {
    if (this.opt("rotaryClamp") && !this.clamped) {
      this.flushPending();
      out.block("M10");
      this.clamped = true;
    }
  }

  /// After raw G-code nothing of the control's modes is known: the full safe start, whatever the
  /// option says for the top of the program, and the rotary clamp taken as on, so that the next
  /// rotary move releases it (M11) first.
  forgetModes() {
    const top = this.safeStart;
    this.safeStart = this.fullSafeStart;
    super.forgetModes();
    this.safeStart = top;
    this.clamped = true;
  }

  /// G81-G89 with the dwell in seconds, and with rigid tapping the lead on every tapped hole.
  cycle(i) {
    this.feedPerMinute();
    this.selectPlane();
    const c = i.cycle;
    const code = CYCLE_CODES[c.type];
    if (!code) {
      error(`${c.type} cycles are not in the CNC12 manual: they should have arrived as moves`);
    }
    const tap = c.type === "tap" || c.type === "tap_left";
    const lead = tap && this.opt("rigidTapping")
      ? "Q" + this.formats.lead.format(this.toUnit(c.pitch)) : "";
    // P is stored until G80 like every cycle word [MM 12.28]: G82 and G89 always write theirs.
    const dwell = BOTTOM_DWELL.has(c.type) ? "P" + this.seconds.format(c.dwell ?? 0) : "";
    const signature = [code, this.length(c.bottom), this.length(c.retract), this.length(c.peck),
                       dwell, this.formats.feed.format(this.toUnit(c.feed)), c.pitch].join(" ");
    const words = this.takePending();
    if (signature !== this.activeCycle || lead !== "") {
      // Q is not modal for a rigid tap [MM 12.36]: such a hole is written in full.
      this.activeCycle = signature;
      this.motion = code;
      words.push("G99", code);
      this.axes({ x: i.x, y: i.y }, true, words);
      words.push("Z" + this.length(c.bottom), "R" + this.length(c.retract));
      if (c.type === "peck" || c.type === "chip_break") {
        words.push("Q" + this.length(c.peck));
      }
      words.push(lead, dwell);
      this.lastFeed = null;
      words.push(this.feedWord(c.feed));
    } else {
      this.axes({ x: i.x, y: i.y }, false, words);
    }
    out.block(...words);
    // After the hole the tool sits at the R plane (G99).
    this.position.z = c.retract;
    this.axisWords[2].reset();
    this.axisWords[2].of(this.toUnit(c.retract));
  }

  // -- Probing [MM 13.41] -----------------------------------------------------------------------

  /// One protected move per axis, Z first going up and last going down.
  probePosition(move, cycle) {
    const target = { x: move.x, y: move.y, z: move.z };
    const up = target.z != null && target.z > this.position.z;
    const order = up ? ["z", "x", "y"] : ["x", "y", "z"];
    for (const axis of order) {
      this.probeMove("M125", axis, target[axis], move.feed);
    }
  }

  /// A move until the probe touches: along one axis only.
  probeMeasure(move, cycle) {
    const moving = ["x", "y", "z"].filter((a) => move[a] != null &&
                                                 Math.abs(move[a] - this.position[a]) > 1e-6);
    if (moving.length !== 1) {
      const op = this.program.operations[cycle.operation];
      error(`${op ? op.name : "a probing operation"}: a measuring move along ` +
            `${moving.join(" and ").toUpperCase() || "no axis"}: CNC12's M115 moves one axis`);
    }
    this.probeMove("M115", moving[0], move[moving[0]], move.feed);
    // Where it stops: on the surface, as the model has it.
    const at = move.expected ?? move;
    for (const a of ["x", "y", "z"]) {
      if (at[a] != null) this.position[a] = at[a];
    }
  }

  probeMove(code, axis, value, feed) {
    if (value == null || Math.abs(value - this.position[axis]) <= 1e-6) {
      return;
    }
    const input = this.formats.whole.format(this.opt("probeInput"));
    out.block(`${code} /${axis.toUpperCase()}${this.length(value)}`, `P${input}`,
              "F" + this.formats.feed.format(this.toUnit(feed)));
    this.position[axis] = value;
  }
}
