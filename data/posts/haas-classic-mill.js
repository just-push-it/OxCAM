// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Mill post for Haas-style controls, written for the classic control and suited to the newer
// one: 3-axis, a 4th axis (A) and 5-axis trunnion tables, WITHOUT tool centre point control.
// Rotary moves are machine positions with inverse-time feeds (G93): a program with simultaneous
// rotary motion is valid only for the tool lengths and machine it was posted for, and it says so.
//
// Sources (syntax facts only, paraphrased; docs/ip/IP-POLICY.md):
//   [OM] Haas Mill Operator's Manual 96-8000 Rev Y, December 2009 (classic control): program
//        format and comments, tooling (Tnn M06), the G-code reference (G02/G03, G04, G28, G53,
//        G54-G59, G73, G81-G85, G93/G94, G98/G99, G110-G129, G154, G187), the M-code reference
//        (M00-M09, M10-M13, M30, M83/M84, M88/M89) and the 4th/5th axis notes (pp. 123-125).
//   [PM] Haas Mill Programming, Productivity Inc / Haas Factory Outlet, revised 05/25 (Next
//        Generation Control): work offsets, program structure (a safe-start block after each
//        tool change, G53 G49 Z0 retract), G93.
//   [AP] Haas application note AP-602 X1 "G84 Tapping", April 2016: G84's words (F, S, J, L, R,
//        X, Y, Z; no peck depth) and peck tapping by commanding G84 again at the same X/Y with a
//        deeper Z, which needs Setting 133 (Repeat Rigid Tap) on.
//   [OL] Haas Mill Operator's Manual 96-8000 Rev L, June 2005 (classic control), pp. 130-135:
//        G73 and G83 with I, J and K (first peck, reduction, minimum), G73 with Q and K (back
//        to the R plane once the pecks add up to K), P in seconds, Settings 22 and 52.
// No other post processor was used as a source. "Haas" names the control the output is for
// (nominative use); OxCAM is not affiliated with Haas Automation. See docs/user/posts/haas-classic-mill.md.
//
// What the control requires, and how this post meets it:
//   - Programs begin and end with "%" and are numbered Onnnnn (O09xxx is left to macros): the
//     header is "%" and "O01000 (NAME)".
//   - Comments are in parentheses, at most 80 characters: comments are cut to fit.
//   - One M code per block: every M code has its own block.
//   - G28 cancels tool length compensation: after a Z return before the table turns, the next
//     approach applies G43 again.
//   - A G04 / cycle P with a decimal point is in seconds; G73 and G83 keep P for later holes:
//     dwells are written in seconds, and G73/G83 always state theirs (P0. when none).
//   - G73 and G83 take I (first peck), J (each peck that much shallower) and K (the minimum
//     peck) instead of Q; G73 with Q and K returns to the R plane each time its pecks add up to
//     K [OL]. Setting 22 is G73's chip break retract and G83's re-entry gap; the chip break
//     retract is taken to be OxCAM's default (0.5 mm), and other distances are posted as moves.
//   - G89 bores in, dwells P seconds and feeds out; G86 bores in, stops the spindle and rapids
//     out [OL]. G76 (fine boring) orients the spindle at the control's own angle, which the post
//     cannot see: fine boring is posted as moves, the spindle oriented by M19 at its angle.
//   - Simultaneous 4/5-axis motion needs G93, with F (1/min) in every block; rapid moves are not
//     allowed in it, and a feed move makes the axes arrive together [OM p. 124]: every move of a
//     simultaneous toolpath is a G93 G1 move, its positioning moves at the feed the user set.
//   - Brakes: M10/M11 (4th axis) and M12/M13 (5th axis) engage/release. The brakes should be on
//     for other cutting; M11/M13 just before G93 avoid a pause each block: released before a
//     simultaneous toolpath and engaged after it, when the option is on.
//   - Extended work offsets: G154 P1-P99 (P1-P20 are also G110-G129): offsets 7-105, declared in
//     the manifest (the Fanuc base writes them).
//   - Through-spindle coolant: M88 is commanded before the spindle speed.
//   - Coolant codes: M08/M09 flood, M83/M84 auto air gun (air blast), M88/M89 through-spindle
//     coolant, M73/M74 tool air blast (air through the spindle); no code for mist, MQL or vacuum.
//     A set of coolants goes on in the order of the NC program's `coolants` (DL-0116).
//   - G84 takes no peck depth [AP]: a peck tap is G84 (G74 left-hand) written once per peck at the
//     same X/Y, each a peck deeper from the R plane, as the simulation expands it. The control
//     taps a hole again only with Setting 133 on, which the post cannot see: peck tapping is
//     refused unless the "Repeat rigid tap" option says the setting is on.

import { out, word, number, error, warning } from "oxcam:post";
import { FanucMill, coolantsOf, millVerify, verifyDialect } from "oxcam:fanuc";

export const manifest = {
  id: "haas-classic-mill",
  name: "Haas-style mill, classic control (3-, 4- and 5-axis, no tool centre point control)",
  version: "1.0.0",
  control: "Haas-style, classic control",
  description:
    "Three-, four- and five-axis trunnion mills without tool centre point control: G93 machine positions, G154 work offsets, G187, rotary brakes.",
  engine: 1,
  machines: ["mill3", "mill4_a", "mill5_table_ac", "mill5_table_bc"],
  extension: "nc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: ["drill", "dwell", "peck", "chip_break", "tap", "tap_left", "tap_peck", "tap_left_peck",
           "bore", "bore_dwell", "bore_stop"],
  // G73/G83 I, J, K and P [OM]; G73 with Q and K for a cumulative depth. Not both at once (K is
  // the minimum peck with I and J), and not another chip break retract than Setting 22's.
  cycleFeatures: ["peck_reduction", "cumulative_peck", "peck_dwell"],
  multiAxis: "machine",
  // Read back as a Fanuc-style mill, with G154 (extended work offsets) and G187 (smoothness)
  // moving nothing.
  verify: verifyDialect(millVerify, { codes: { "154": "ignore", "187": "ignore" } }),
  // G54-G59, then G154 P1-P99 (P1-P20 are also G110-G129); the machine's work offset count
  // limits what a setup can choose.
  workOffsets: [
    { from: 1, to: 6, code: "G{}", start: 54, name: "Standard" },
    { from: 7, to: 105, code: "G154 P{}", start: 1, name: "Extended" },
  ],
};

export const options = [
  { id: "units", label: "Program units", type: "choice", default: "mm", choices: ["mm", "inch"] },
  { id: "lineNumbers", label: "Line numbers", type: "bool", default: false },
  { id: "optionalStop", label: "Optional stop (M01) before each tool change after the first",
    type: "bool", default: true },
  { id: "safeStartAfterToolChange", label: "Safe start (G00 G90 G40 G49) after each tool change",
    type: "bool", default: true },
  { id: "homeWith", label: "Return Z (and Y at the end) with", type: "choice", default: "G28",
    choices: ["G28", "G53"] },
  { id: "homeYAtEnd", label: "Return Y at the end of the program", type: "bool", default: true },
  { id: "mistCoolant", label: "Mist coolant (the control has no mist code)", type: "choice",
    default: "refuse", choices: ["refuse", "shower M07", "flood M08"] },
  { id: "fifthAxisLetter", label: "Letter of an A/C trunnion's rotary (C) axis", type: "choice",
    default: "C", choices: ["C", "B"] },
  { id: "rotaryBrakes", label: "Release the rotary brakes (M11/M13) for simultaneous toolpaths",
    type: "bool", default: true },
  { id: "repeatRigidTap",
    label: "Setting 133 (Repeat Rigid Tap) is on: peck tap by repeating G84/G74 a peck deeper",
    type: "bool", default: false },
  { id: "positioningFeed", label: "Positioning feed of simultaneous toolpaths (mm/min)",
    type: "number", default: 12700, min: 1, max: 100000, limit: "max_feed" },
  // Not on the hole operations: canned cycles have no contour to smooth.
  { id: "smoothness", label: "Smoothness (G187)", type: "choice", default: "control default",
    choices: ["control default", "rough", "medium", "finish"], scope: "operation", holes: false },
  { id: "cornerRounding", label: "Max corner rounding (G187 E, program units; 0: the control's)",
    type: "number", default: 0, min: 0, max: 100, scope: "operation", holes: false },
];

// An option's value, or its default above when the caller left it out.
const DEFAULTS = Object.fromEntries(options.map((o) => [o.id, o.default]));
const optionOf = (values, id) => values?.[id] ?? DEFAULTS[id];

const CYCLE_CODES = {
  drill: "G81", dwell: "G82", peck: "G83", chip_break: "G73", tap: "G84", tap_left: "G74",
  tap_peck: "G84", tap_left_peck: "G74", bore: "G85", bore_dwell: "G89", bore_stop: "G86",
};
const SMOOTHNESS = { rough: "P1", medium: "P2", finish: "P3" };
const COMMENT_LENGTH = 78; // inside the parentheses: 80 characters in all
// Air blast is the automatic air gun; air through the spindle the tool air blast (TAB). The
// control has no code for mist (see the option), MQL or vacuum.
const COOLANT_ON = { flood: "M08", air: "M83", through_tool: "M88", air_through_spindle: "M73" };
const COOLANT_OFF = { flood: "M09", mist: "M09", air: "M84", through_tool: "M89",
                      air_through_spindle: "M74" };
const DEGREE = Math.PI / 180;
// The largest number an F word takes [OL p. 35].
const LARGEST_F = { mm: 83800, in: 8380 };

/// The part's point under the tool: machine position `p` ([x, y, z], from the table's centre, where
/// the rotary axes cross) with the table turned back by `turned` ({ A, B, C }, degrees). The table
/// carries C on A or B, right-handed (machine::tableRotation).
function onPart(p, turned) {
  let [x, y, z] = p;
  const turn = (u, v, degrees) => {
    const c = Math.cos(degrees * DEGREE);
    const s = Math.sin(degrees * DEGREE);
    return [c * u + s * v, c * v - s * u];
  };
  if (turned.A) [y, z] = turn(y, z, turned.A);
  if (turned.B) [z, x] = turn(z, x, turned.B);
  if (turned.C) [x, y] = turn(x, y, turned.C);
  return [x, y, z];
}

/// A run of positioning moves on one straight line in the machine's axes (DL-0139). Every point
/// taken is within its axis's tolerance of the line from the run's start to its last point, and the
/// points go one way along it: one block to the last one goes through them all.
class StraightRun {
  /// `from`: the axes at the start; `tolerances`: one for each.
  constructor(from, tolerances) {
    this.from = from;
    this.tolerances = tolerances;
    this.lead = -1; // the axis the line is followed along: the one that moves most
    this.along = 0; // how far the lead axis has gone
    this.slopes = null; // of each axis against the lead one: [least, most] the points so far allow
  }

  /// Takes the next point into the run; false (and the run as it was) when it is off the line.
  take(point) {
    const moved = point.map((v, k) => v - this.from[k]);
    let lead = this.lead;
    if (lead < 0) {
      const steps = moved.map((d, k) => Math.abs(d) / this.tolerances[k]);
      const most = Math.max(...steps);
      if (most <= 1) {
        return true; // it has not left the start
      }
      lead = steps.indexOf(most);
    }
    const along = moved[lead];
    if (along * this.along < 0 || Math.abs(along) < Math.abs(this.along) || along === 0) {
      return false; // it turns back
    }
    const slopes = moved.map((d, k) => {
      const [least, most] = this.slopes ? this.slopes[k] : [-Infinity, Infinity];
      const slope = d / along;
      if (slope < least || slope > most) {
        return null; // the line to this point misses one before it
      }
      const slack = this.tolerances[k] / Math.abs(along);
      return [Math.max(least, slope - slack), Math.min(most, slope + slack)];
    });
    if (slopes.includes(null)) {
      return false;
    }
    this.lead = lead;
    this.along = along;
    this.slopes = slopes;
    return true;
  }
}

export default class HaasClassicMill extends FanucMill {
  constructor(context) {
    super(context);
    const opt = (id) => optionOf(this.options, id);
    const inch = opt("units") === "inch";
    this.units = inch ? "in" : "mm";
    this.decimals = inch ? { linear: 4, feed: 2, dwell: 3, rotary: 3, feedPerRev: 4 }
                         : { linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 };
    this.lineNumbers = opt("lineNumbers") ? { start: 10, step: 10, max: 99999 } : null;
    this.header = ["%", "O{program_number5} ({program_name})"];
    this.safeStart = `G00 G17 ${inch ? "G20" : "G21"} G40 G49 G80 G90 G94`;
    this.toolChangeBlocks = ["T{tool} M06 ({tool_name})"];
    this.toolLengthOffset = "G43 H{tool}";
    this.cutterCompOffset = "D{tool}";
    const g53 = opt("homeWith") === "G53";
    const homeY = opt("homeYAtEnd");
    this.homeZBlocks = g53 ? ["G00 G53 G49 Z0."] : ["G91 G28 Z0.", "G90"];
    const end = g53 ? ["G00 G53 G49 Z0.", ...(homeY ? ["G53 Y0."] : [])]
                    : ["G91 G28 Z0.", ...(homeY ? ["G28 Y0."] : []), "G90"];
    this.footer = [...end, "M30", "%"];
    this.spindleCw = "M03";
    this.spindleCcw = "M04";
    this.spindleStop = "M05";
  }

  opt(id) {
    return optionOf(this.options, id);
  }

  // -- Program ------------------------------------------------------------------------------

  programBegin(program) {
    const n = program.number;
    if (!(Number.isInteger(n) && n >= 1 && n <= 99999)) {
      error(`the program number ${n} does not fit Onnnnn (1 to 99999)`);
    }
    if (n >= 9000 && n <= 9999) {
      warning(`program O0${n}: O09xxx numbers are best left to macro programs`);
    }
    const capacity = program.machine?.tool_capacity ?? 0;
    for (const tool of program.tools ?? []) {
      if (capacity > 0 && tool.number > capacity) {
        error(`tool ${tool.number} (${tool.name}): the machine holds tools 1 to ${capacity}`);
      }
    }
    super.programBegin(program);
    this.seconds = number({ decimals: 3, point: "always" });
    // A Haas trunnion may name its platter axis B: the machine's C words become B words.
    if (this.opt("fifthAxisLetter") === "B" && program.machine?.kinematics === "mill5_table_ac") {
      this.rotaryWords.C = word("B", this.formats.rotary);
    }
    this.toolsChanged = 0;
    this.tool = 0;
    this.coolantState = []; // the coolants on, in their order
    this.lengthCancelled = false; // G28 or G53 G49 cancelled G43
    this.simultaneous = false;
    this.brakesReleased = []; // the engage codes of the brakes released
    this.turned = { A: 0, B: 0, C: 0 }; // [deg] where the rotary axes are
    this.straight = null; // the StraightRun of the positioning moves not written yet
    this.slowedBy = new Set(); // the axes whose max rate slowed a positioning move
    // The positioning feed [mm/min], no more than the machine's max feed. A default above that is
    // not the user's number, so only another value is said to be set back.
    const maxFeed = program.machine?.max_feed > 0 ? program.machine.max_feed : Infinity;
    this.positioningFeed = Math.min(this.opt("positioningFeed"), maxFeed);
    this.feedSetBack = this.opt("positioningFeed") > maxFeed + 0.001 &&
                       this.opt("positioningFeed") !== DEFAULTS.positioningFeed;
    this.positioned = false; // a positioning move was written
    this.smoothing = this.smoothingOf(null);
    if (program.project || program.setup) {
      this.note([program.project, program.setup].filter((s) => s).join(" - "));
    }
    if (program.post) {
      this.note(`POSTED WITH ${program.post.id} ${program.post.version}` +
                (program.time ? ` ${program.time}` : ""));
    }
  }

  programEnd(program) {
    this.engageBrakes();
    this.coolant({ coolant: "off" });
    super.programEnd(program);
    if (this.feedSetBack && this.positioned) {
      const feed = Math.round(this.positioningFeed * 1000) / 1000;
      warning(`Positioning feed set back to the machine's max feed, ${feed} mm/min`);
    }
    if (this.slowedBy.size > 0) {
      const rate = (a) => "XYZ".includes(a) ? `${Math.round(this.maxRate(a) * 10) / 10} mm/min`
                                            : `${Math.round(this.maxRate(a) / 6) / 10} deg/s`;
      const rates = [...this.slowedBy].map(
        (a, k) => `${a}'s ${k === 0 ? "max rate, " : ""}${rate(a)}`);
      warning(`Returns are slowed to ${rates.join(" and ")}`);
    }
  }

  /// The program number in five digits; names cut to fit a comment.
  expand(template, tool, toolName) {
    return super.expand(
      template.replaceAll("{program_number5}", String(this.program.number).padStart(5, "0"))
        .replaceAll("{program_name}", out.commentText(this.program.name).slice(0, 60)),
      tool, (toolName ?? "").slice(0, 60));
  }

  /// A comment that fits the control's 80 characters.
  note(text) {
    const clean = out.commentText(text ?? "").slice(0, COMMENT_LENGTH);
    if (clean !== "") {
      out.comment(clean);
    }
  }

  comment(i) {
    this.note(i.text);
  }

  // -- Operations ---------------------------------------------------------------------------

  /// "level/corner" of an operation's G187 options (null: the control's defaults).
  smoothingOf(op) {
    return `${optionOf(op?.options, "smoothness")}/${optionOf(op?.options, "cornerRounding")}`;
  }

  operationBegin(op) {
    this.note(op.name);
    this.note(op.comment);
    // Smoothness and corner rounding as the user set them for the operation (G187).
    const smoothing = this.smoothingOf(op);
    if (smoothing !== this.smoothing) {
      const level = optionOf(op.options, "smoothness");
      const corner = optionOf(op.options, "cornerRounding");
      out.block("G187", SMOOTHNESS[level] ?? "",
                corner > 0 ? "E" + this.formats.linear.format(corner) : "");
      this.smoothing = smoothing;
    }
    this.simultaneous = op.orientation === "simultaneous";
    if (this.simultaneous) {
      const tool = (this.program.tools ?? []).find((t) => t.number === op.tool);
      const length = tool ? `${this.length(tool.gauge_length)} ${this.inch ? "IN" : "MM"}` : "?";
      this.note(`NO TCP: VALID ONLY FOR T${op.tool} GAUGE LENGTH ${length}`);
      this.note("AND THE PIVOT OF THE MACHINE IT WAS POSTED FOR");
    }
  }

  operationEnd(op) {
    this.engageBrakes();
    this.simultaneous = false;
  }

  /// Releases the brakes of the rotary axes a simultaneous move turns (M11 4th, M13 5th).
  releaseBrakes(i) {
    if (!this.opt("rotaryBrakes") || this.brakesReleased.length > 0 || !i.axes) {
      return;
    }
    this.flushPending();
    const codes = [["M11", "M10"], ["M13", "M12"]];
    for (let k = 0; k < Math.min(i.axes.length, 2); ++k) {
      out.block(codes[k][0]);
      this.brakesReleased.push(codes[k][1]);
    }
  }

  engageBrakes() {
    for (const code of this.brakesReleased) {
      out.block(code);
    }
    this.brakesReleased = [];
  }

  // -- Tools, offsets, spindle, coolant -----------------------------------------------------

  toolChange(i) {
    if (this.toolsChanged > 0 && this.opt("optionalStop")) {
      this.flushPending();
      out.block("M01");
    }
    super.toolChange(i);
    this.toolsChanged += 1;
    this.tool = i.tool;
    this.lengthCancelled = false;
    if (this.opt("safeStartAfterToolChange")) {
      out.block("G00 G90 G40 G49");
      this.motion = "G0";
    }
  }

  spindle(i) {
    // Through-spindle coolant goes on before the spindle speed: look ahead to the coolant of
    // this approach.
    if (i.rpm > 0) {
      for (let k = 1; k <= 4; ++k) {
        const next = this.program.peek(k);
        if (!next || next.op === "linear" || next.op === "arc" || next.op === "cycle") {
          break;
        }
        if (next.op === "coolant") {
          if (coolantsOf(next).includes("through_tool")) {
            this.coolant(next);
          }
          break;
        }
      }
    }
    super.spindle(i);
  }

  /// The code that turns coolant `c` on; refuses one the control has no code for.
  coolantOnCode(c) {
    if (c === "mist") {
      const mist = this.opt("mistCoolant");
      if (mist === "refuse") {
        error("an operation uses mist coolant, which the control has no code for: set the " +
              "post's \"Mist coolant\" option, or choose another coolant for the operation");
      }
      return mist === "shower M07" ? "M07" : "M08";
    }
    const code = COOLANT_ON[c];
    if (!code) {
      error(`an operation uses ${c} coolant, which the control has no code for: choose another ` +
            "coolant for the operation");
    }
    return code;
  }

  /// Turns off, each with its own code, the coolants on that are not wanted, then on those
  /// wanted that are not on, in their order (DL-0116).
  coolant(i) {
    const want = coolantsOf(i);
    const codes = want.map((c) => this.coolantOnCode(c));
    const on = this.coolantState;
    // After a stop or raw code (the base's coolantsUnsure), what may still be on; null: any.
    const unsure = this.coolantsUnsure;
    this.coolantsUnsure = undefined;
    const mayBeOn = unsure === undefined ? on : unsure ?? Object.keys(COOLANT_OFF);
    if (unsure === undefined && want.length === on.length && want.every((c) => on.includes(c))) {
      return;
    }
    this.flushPending();
    const offCodes = [];
    for (const c of mayBeOn) {
      if (!want.includes(c) && !offCodes.includes(COOLANT_OFF[c])) offCodes.push(COOLANT_OFF[c]);
    }
    for (const code of offCodes) out.block(code);
    const onCodes = [];
    want.forEach((c, k) => {
      if (!on.includes(c) && !onCodes.includes(codes[k])) onCodes.push(codes[k]);
    });
    for (const code of onCodes) out.block(code);
    this.coolantState = want;
  }

  // -- Motion ---------------------------------------------------------------------------------

  rapid(i) {
    if (this.simultaneous && i.axes) {
      // A move of a simultaneous toolpath: a G93 feed move at the positioning feed. Moves that go
      // on along one straight line in the machine's axes are one block, to the end of the last.
      this.releaseBrakes(i);
      this.straight ??= this.newRun();
      this.straight.take(this.axesAt(i));
      const next = this.program.peek();
      if (next?.op === "rapid" && next.axes === i.axes && this.straight.take(this.axesAt(next))) {
        return;
      }
      this.straight = null;
      const seconds = this.positioningTime(i);
      if (this.plane !== "XY") this.selectPlane();
      const moves = [];
      this.axes(i, false, moves);
      this.rotary(i, false, moves);
      const words = this.takePending();
      if (moves.length === 0 && words.length === 0) {
        return;
      }
      words.push(this.feedMode({ inverse_time: 1 }), this.motionWord("G1"), ...moves);
      this.lastFeed = null;
      // Not rounded up: the move takes its time, or longer.
      const f = Math.floor(Math.min(60 / seconds, LARGEST_F[this.units]) * 1000 + 0.001) / 1000;
      words.push("F" + this.formats.inverseTime.format(Math.max(f, 0.001)));
      this.positioned = true;
      out.block(...words);
      return;
    }
    if (this.lengthCancelled && i.z != null) {
      // After a Z return (G28 / G53 G49) the approach applies tool length compensation again.
      if (this.plane !== "XY") this.selectPlane();
      const words = this.takePending();
      words.unshift(this.motionWord("G0"));
      words.push(this.expand(this.toolLengthOffset, this.tool, ""));
      this.axes(i, false, words);
      this.rotary(i, false, words);
      out.block(...words);
      this.lengthCancelled = false;
      return;
    }
    super.rapid(i);
  }

  rotary(i, force, words) {
    super.rotary(i, force, words);
    for (const letter of i.axes ?? "") {
      this.turned[letter] = i[letter.toLowerCase()];
    }
  }

  /// The machine's axes at the end of a positioning move: [x, y, z, a, b, c]; an axis the move does
  /// not name stays where it is.
  axesAt(i) {
    const at = this.position;
    const angle = (letter) => i.axes.includes(letter) ? i[letter.toLowerCase()]
                                                      : this.turned[letter];
    return [i.x ?? at.x, i.y ?? at.y, i.z ?? at.z, angle("A"), angle("B"), angle("C")];
  }

  /// A run from where the machine stands. The points between its ends may be off the line by what
  /// the program rounds its words by: half its last decimal.
  newRun() {
    const linear = 0.5 * 10 ** -this.decimals.linear * (this.inch ? 25.4 : 1);
    const rotary = 0.5 * 10 ** -this.decimals.rotary;
    const { x, y, z } = this.position;
    const { A, B, C } = this.turned;
    return new StraightRun([x, y, z, A, B, C], [linear, linear, linear, rotary, rotary, rotary]);
  }

  /// The max rate of an axis of the machine [mm/min or deg/min]; Infinity when it has none.
  maxRate(letter) {
    const axis = this.program.machine?.axes?.find((a) => a.name === letter);
    return axis?.max_rate > 0 ? axis.max_rate : Infinity;
  }

  /// How long a positioning move takes [s], the longest of: the tool tip's path over the part, as
  /// cutting moves are timed, at the positioning feed; each linear axis at the machine's max feed;
  /// each axis, linear or rotary, at its max rate. The control stops at a G1 move an axis is too slow
  /// for.
  positioningTime(i) {
    const from = [this.position.x, this.position.y, this.position.z,
                  this.turned.A, this.turned.B, this.turned.C];
    const to = this.axesAt(i);
    // The tip's path over the part is a curve where the table turns: its length in steps of 1 degree.
    const turn = Math.max(...[3, 4, 5].map((k) => Math.abs(to[k] - from[k])));
    const steps = Math.max(1, Math.ceil(turn));
    let length = 0;
    let last = null;
    for (let k = 0; k <= steps; ++k) {
      const at = from.map((v, n) => v + (to[n] - v) * k / steps);
      const tip = onPart(at.slice(0, 3), { A: at[3], B: at[4], C: at[5] });
      if (last) length += Math.hypot(tip[0] - last[0], tip[1] - last[1], tip[2] - last[2]);
      last = tip;
    }
    const maxFeed = this.program.machine?.max_feed > 0 ? this.program.machine.max_feed : Infinity;
    const travel = Math.max(...[0, 1, 2].map((k) => Math.abs(to[k] - from[k])));
    let minutes = Math.max(length / this.positioningFeed, travel / maxFeed);
    let slowest = null;
    ["X", "Y", "Z", "A", "B", "C"].forEach((letter, k) => {
      const moving = Math.abs(to[k] - from[k]) / this.maxRate(letter);
      if (moving > minutes * (1 + 1e-9)) {
        minutes = moving;
        slowest = letter;
      }
    });
    if (slowest) this.slowedBy.add(slowest);
    return minutes * 60;
  }

  linear(i) {
    if (this.simultaneous && i.axes) {
      this.releaseBrakes(i);
    }
    super.linear(i);
  }

  dwell(i) {
    this.flushPending();
    out.block("G4", "P" + this.seconds.format(i.seconds));
  }

  // -- G-code inserts -------------------------------------------------------------------------

  /// M00 or M01 with its message (cut to the control's 80 characters) before it. M00, and M01
  /// with the optional stop switch on, stop the spindle and the coolant: the program turns them
  /// on again before the next cut.
  stop(i) {
    this.flushPending();
    if (i.message) {
      this.note(i.message);
    }
    out.block(i.optional ? "M01" : "M00");
    if (this.coolantsUnsure === undefined) {
      this.coolantsUnsure = this.coolantState; // on, or stopped with the switch on
    }
    this.coolantState = [];
  }

  /// After raw G-code: the base's safe start, and any coolant turned off before the next one
  /// (the base's coolantsUnsure is null).
  forgetModes() {
    super.forgetModes();
    this.coolantState = [];
  }

  toolLength(i) {
    super.toolLength(i);
    this.lengthCancelled = false;
  }

  cycle(i) {
    this.leaveInverseTime();
    this.selectPlane();
    const c = i.cycle;
    const code = CYCLE_CODES[c.type] ?? "G81";
    // Dwell in seconds; G73, G83 and G89 always state theirs, since P carries over to later
    // cycles.
    const dwell = ["dwell", "peck", "chip_break", "bore_dwell"].includes(c.type)
      ? "P" + this.seconds.format(c.dwell > 0 ? c.dwell : 0) : "";
    const signature = [code, this.length(c.bottom), this.length(c.retract), this.length(c.peck),
                       this.length(c.peck_reduction), this.length(c.min_peck),
                       this.length(c.cumulative_depth), dwell,
                       this.formats.feed.format(this.toUnit(c.feed)), c.pitch].join(" ");
    const hole = { x: i.x, y: i.y };
    const words = this.takePending();
    if (c.type === "tap_peck" || c.type === "tap_left_peck") {
      this.peckTap(i, code, words);
      return;
    }
    if (signature !== this.activeCycle) {
      this.activeCycle = signature;
      this.motion = code;
      words.push("G99", code);
      this.axes(hole, true, words);
      words.push("Z" + this.length(c.bottom), "R" + this.length(c.retract));
      if ((c.type === "peck" || c.type === "chip_break") && c.peck_reduction > 0) {
        words.push("I" + this.length(c.peck), "J" + this.length(c.peck_reduction),
                   "K" + this.length(c.min_peck));
      } else if (c.type === "peck" || c.type === "chip_break") {
        words.push("Q" + this.length(c.peck));
        if (c.type === "chip_break" && c.cumulative_depth > 0) {
          words.push("K" + this.length(c.cumulative_depth));
        }
      }
      words.push(dwell);
      this.lastFeed = null;
      words.push(this.cycleFeedWord(c));
    } else {
      this.axes(hole, false, words);
    }
    out.block(...words);
    // After the hole the tool sits at the R plane (G99).
    this.position.z = c.retract;
    this.axisWords[2].reset();
    this.axisWords[2].of(this.toUnit(c.retract));
  }

  /// A peck tap [AP]: G84 (G74) to the first peck's depth, then the same X/Y again for each peck
  /// down to the bottom, every peck measured from the R plane as the simulation takes it. The
  /// next hole starts its own cycle block.
  peckTap(i, code, words) {
    const c = i.cycle;
    if (!this.opt("repeatRigidTap")) {
      error("peck tapping repeats G84/G74 at each hole, which the control does only with Setting " +
            "133 (Repeat Rigid Tap) on: turn it on, then the post's \"Repeat rigid tap\" " +
            "option; or choose the rigid tapping cycle for the operation");
    }
    const step = c.peck > 0 ? c.peck : c.retract - c.bottom;
    let reached = c.retract;
    let first = true;
    for (let guard = 0; reached > c.bottom + 1e-9 && guard < 100000; ++guard) {
      const next = Math.max(c.bottom, reached - step);
      const block = first ? words : [];
      if (first) {
        this.motion = code;
        block.push("G99", code);
      }
      this.axes({ x: i.x, y: i.y }, true, block); // X and Y on every peck [AP]
      block.push("Z" + this.length(next));
      if (first) {
        block.push("R" + this.length(c.retract));
        this.lastFeed = null;
        block.push(this.cycleFeedWord(c));
      }
      out.block(...block);
      reached = next;
      first = false;
    }
    this.activeCycle = null; // the next hole is written in full
    this.position.z = c.retract;
    this.axisWords[2].reset();
    this.axisWords[2].of(this.toUnit(c.retract));
  }

  homeZ(i) {
    super.homeZ(i);
    this.lengthCancelled = true;
  }
}
