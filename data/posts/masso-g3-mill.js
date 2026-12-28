// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Mill post for the MASSO G3 controller: 3-axis mills and routers, a 4th axis (A) and 5-axis
// trunnion tables (A and B). MASSO has no tool centre point control: multi-axis toolpaths are
// machine positions with inverse-time feeds (G93), valid only for the tool lengths and machine
// they were posted for, and the program says so.
//
// Sources (syntax facts only, paraphrased; docs/ip/IP-POLICY.md): MASSO's online documentation,
// docs.masso.com.au, as read in December 2026:
//   [G]  Supported G-codes and each code's page (G00-G03, G04, G10, G17-G21, G28, G30, G38.7,
//        G40-G42, G53, G54-G59, G54.1, G80-G83, G90, G91, G93, G94, G98, G99, F, N, S, T,
//        comments, MSG, invalid G-code).
//   [M]  Supported M-codes and each code's page (M00, M01, M03-M09, M30, M64, M65).
//   [R]  Rotary Axis Quick Start; MASSO FAQ: 5 Axis Machining (A and B, no C, no TCP).
//   [T]  Manual Tool Changer, Auto Tool Zero, Mill Tool Calibration Steps (the tool length is
//        applied at M06 from the tool table or the tool setter).
//   [F]  Loading & Running G-Code, Creating New G-Code Files (.nc files).
// No post processor was used as a source, MASSO's or anyone else's. "MASSO" names the control the
// output is for (nominative use); OxCAM is not affiliated with MASSO. See docs/user/posts/masso-g3.md.
//
// What the control requires, and how this post meets it:
//   - A line the control cannot run is skipped without stopping [G: invalid G-code]: the post
//     writes only codes MASSO documents, and refuses what has none.
//   - No program number or "%" is documented: the program starts with its name as a comment and
//     ends with M30. Comments are in parentheses and do not nest.
//   - Tools are T1-T100 (others are lasers, torches and other heads), T before M06, and the
//     spindle stopped with M05 before M06 [M: M06]. The tool length comes from the tool table or
//     the tool setter at M06 [T]: there is no G43.
//   - Work offsets: G54-G59 and G54.1 P1-P100 [G: G54.1].
//   - Arcs: I/J/K are always incremental; R only up to 90 degrees [G: G02]: arcs are written with
//     I/J/K, in any plane, helical.
//   - Dwell: G04 P in milliseconds [G: G04]; G82's P too.
//   - Canned cycles: G81, G82 and G83, with G98/G99 [G]; a new cycle needs G80 before it.
//     G73's retract between pecks is fixed at 1.0 mm on MASSO, where OxCAM's chip break retract
//     is a parameter (and verification reads G73 with another): chip breaks are written as
//     moves. Tapping and boring cycles are not documented: boring is posted as moves, tapping
//     refused.
//   - Cutter compensation (G40-G42, no D: the tool table's diameter) is in MASSO's optional
//     Advanced portfolio [G: G41]: the post writes it only with the option saying the control has
//     it, and X and Y on the first move after G40.
//   - Coolant: M07 mist, M08 flood, M09 both off [M]. Other coolants can be wired to auxiliary
//     outputs, switched by M64/M65 P [M], as the options say.
//   - Rotary axes are A and B; a C axis is written as A or B [R]. G93 needs F on every G01-G03
//     move and none on G00 [G: G93]: rapids stay G00, and arcs and cycles go back to G94 first.

import { out, word, error } from "oxcam:post";
import { FanucMill, coolantsOf, millVerify, verifyDialect } from "oxcam:fanuc";

export const manifest = {
  id: "masso-g3-mill",
  name: "MASSO G3 mill (3-axis, 4th axis A, 5-axis A/B trunnions, no tool centre point control)",
  version: "1.0.0",
  engine: 1,
  machines: ["mill3", "mill4_a", "mill5_table_ac", "mill5_table_bc"],
  extension: "nc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  // G81, G82 and G83 [G]; the rest is moves (chip breaking, boring) or refused (tapping).
  cycles: ["drill", "dwell", "peck"],
  multiAxis: "machine",
  // A trunnion's C axis is written as the letter the machine does not use (programBegin).
  verify: verifyDialect(millVerify, {
    axes: { mill5_table_ac: { B: "C" }, mill5_table_bc: { A: "C" } },
  }),
  workOffsets: [
    { from: 1, to: 6, code: "G{}", start: 54, name: "Standard" },
    { from: 7, to: 106, code: "G54.1 P{}", start: 1, name: "Extended" },
  ],
};

const AUX = { label: "", type: "number", default: 0, min: 0, max: 16 };

export const options = [
  { id: "units", label: "Program units", type: "choice", default: "mm", choices: ["mm", "inch"] },
  { id: "lineNumbers", label: "Line numbers", type: "bool", default: false },
  { id: "optionalStop", label: "Optional stop (M01) before each tool change after the first",
    type: "bool", default: true },
  { id: "toolMessage", type: "bool", default: false,
    label: "Show the next tool on the screen (MSG) before each tool change" },
  { id: "zUpBeforeToolChange", type: "bool", default: false,
    label: "Raise Z to machine Z0 (G53 G00 Z0) before each tool change (multi-head machines)" },
  { id: "homeWith", label: "Raise Z before the table turns with", type: "choice", default: "G28",
    choices: ["G28", "G53"] },
  { id: "endPosition", label: "At the end of the program", type: "choice", default: "Z home",
    choices: ["Z home", "Z then X Y home", "parking position (G30)", "stay"] },
  { id: "unwindRotary", type: "bool", default: false,
    label: "Unwind the rotary axes to 0 within a turn at the end (G91 G28 A0)" },
  { id: "partLoop", type: "choice", default: "end", choices: ["end", "repeat", "count"],
    label: "At the program's end: end (M30), repeat until stopped (M30 L0) or run a count" },
  { id: "partCount", label: "Times to run, when counting (M30 L)", type: "number", default: 1,
    min: 1, max: 999999 },
  { id: "cutterCompensation", type: "bool", default: false,
    label: "The control has cutter compensation (G41/G42, MASSO's Advanced portfolio)" },
  { ...AUX, id: "airOutput", label: "Auxiliary output of the air blast (M64/M65 P; 0: none)" },
  { ...AUX, id: "throughToolOutput",
    label: "Auxiliary output of coolant through the spindle (M64/M65 P; 0: none)" },
  { ...AUX, id: "airThroughSpindleOutput",
    label: "Auxiliary output of air through the spindle (M64/M65 P; 0: none)" },
  { ...AUX, id: "mqlOutput", label: "Auxiliary output of minimum quantity lubrication (0: none)" },
  { ...AUX, id: "vacuumOutput", label: "Auxiliary output of the vacuum or dust collector (0: none)" },
];

// An option's value, or its default above when the caller left it out.
const DEFAULTS = Object.fromEntries(options.map((o) => [o.id, o.default]));
const optionOf = (values, id) => values?.[id] ?? DEFAULTS[id];

const MAX_TOOL = 100; // T1-T100: main spindle tools [M: M06]
const MESSAGE_LENGTH = 34; // MSG shows one line of 34 characters [G: MSG]
const MAX_AUX_OUTPUT = 16; // M64/M65 P1-P16 [M: M64]
// The coolants switched by an auxiliary output, and the option naming it.
const AUX_COOLANTS = { air: "airOutput", through_tool: "throughToolOutput",
                       air_through_spindle: "airThroughSpindleOutput", mql: "mqlOutput",
                       vacuum: "vacuumOutput" };
const COOLANT_NAMES = { air: "air blast", through_tool: "through-spindle", mql: "MQL",
                        air_through_spindle: "air through the spindle", vacuum: "vacuum" };

/// The coolant handling the MASSO posts share: M07 mist and M08 flood, both off with M09, and
/// other coolants on the auxiliary outputs the options name (M64 P on, M65 P off).
function massoCoolant(post, i) {
  const want = coolantsOf(i);
  // What switches a coolant: "flood" or "mist", or the auxiliary output's number. Two coolants
  // may share an output: the codes follow the outputs, not the coolants.
  const switchOf = (c) => {
    if (c === "flood" || c === "mist") {
      return c;
    }
    const value = optionOf(post.options, AUX_COOLANTS[c]) ?? 0;
    const output = Number(value);
    if (output === 0) {
      error(`an operation uses ${COOLANT_NAMES[c] ?? c} coolant, which MASSO has no code for: ` +
            `wire it to an auxiliary output and give its number in the post's options, or ` +
            `choose another coolant for the operation`);
    }
    if (!(Number.isInteger(output) && output >= 1 && output <= MAX_AUX_OUTPUT)) {
      error(`the auxiliary output of the ${COOLANT_NAMES[c] ?? c} coolant is ${value}: MASSO's ` +
            `are numbered 1 to ${MAX_AUX_OUTPUT}`);
    }
    return output;
  };
  const code = (s, on) => {
    if (s === "flood" || s === "mist") {
      return on ? (s === "flood" ? "M08" : "M07") : "M09";
    }
    return `${on ? "M64" : "M65"} P${s}`;
  };
  // After a stop or raw code (the base's coolantsUnsure): the coolants that may still be on,
  // null for any. None is surely on: the wanted ones are turned on again.
  const unsure = post.coolantsUnsure;
  post.coolantsUnsure = undefined;
  const on = post.coolantState ?? [];
  if (unsure === undefined && want.length === on.length && want.every((c) => on.includes(c))) {
    return;
  }
  const unique = (list) => list.filter((s, k) => list.indexOf(s) === k);
  const wanted = unique(want.map(switchOf)); // refuses a coolant with no code first
  const lit = unsure === null ? everySwitch(post)
                              : unique((unsure === undefined ? on : unsure).map(switchOf));
  post.flushPending();
  let left = unsure === undefined ? lit.filter((s) => wanted.includes(s)) : [];
  const offCodes = unique(lit.filter((s) => !wanted.includes(s)).map((s) => code(s, false)));
  // M09 turns off mist and flood both: one still wanted goes on again below.
  if (offCodes.includes("M09")) {
    left = left.filter((s) => s !== "flood" && s !== "mist");
  }
  for (const c of offCodes) out.block(c);
  for (const s of wanted) {
    if (!left.includes(s)) out.block(code(s, true));
  }
  post.coolantState = want;
}

/// Every coolant switch the options give: flood and mist (M09), and the auxiliary outputs.
function everySwitch(post) {
  const outputs = Object.values(AUX_COOLANTS)
                    .map((id) => Number(optionOf(post.options, id) ?? 0))
                    .filter((n) => Number.isInteger(n) && n >= 1 && n <= MAX_AUX_OUTPUT);
  return ["flood", ...outputs.filter((n, k) => outputs.indexOf(n) === k)];
}

/// The program's end as the part loop says: M30, M30 L0 (again until stopped) or M30 L<count>
/// [M: M30].
function massoEnd(options) {
  const loop = optionOf(options, "partLoop");
  if (loop === "repeat") return "M30 L0";
  if (loop === "count") {
    const n = Math.round(Number(optionOf(options, "partCount")));
    if (!(n >= 1)) {
      error("counting runs needs \"Times to run\" of 1 or more");
    }
    return `M30 L${n}`;
  }
  return "M30";
}

/// A message on the MASSO screen: one line of 34 characters [G: MSG].
function massoMessage(text) {
  const clean = out.commentText(text ?? "").trim().slice(0, MESSAGE_LENGTH).trim();
  if (clean !== "") {
    out.block(`MSG ${clean}`);
  }
}

export default class MassoMill extends FanucMill {
  constructor(context) {
    super(context);
    const opt = (id) => optionOf(this.options, id);
    const inch = opt("units") === "inch";
    this.units = inch ? "in" : "mm";
    this.decimals = inch ? { linear: 4, feed: 2, dwell: 3, rotary: 3, feedPerRev: 4 }
                         : { linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 };
    this.trailingPoint = false; // MASSO's examples: X10, F100
    this.lineNumbers = opt("lineNumbers") ? { start: 10, step: 10, max: 99999 } : null;
    this.header = ["({program_name})"];
    // G40 only on a control with cutter compensation: a line it cannot run is skipped whole.
    this.safeStart = `G17 ${inch ? "G20" : "G21"} ${opt("cutterCompensation") ? "G40 " : ""}` +
                     "G80 G90 G94";
    this.toolChangeBlocks = ["T{tool} M06 ({tool_name})"];
    this.toolLengthOffset = ""; // applied at M06 from the tool table or the tool setter
    this.cutterCompOffset = ""; // the tool table's diameter
    this.homeZBlocks = opt("homeWith") === "G53" ? ["G53 G00 Z0"] : ["G91 G28 Z0", "G90"];
    const end = {
      "Z home": ["G91 G28 Z0", "G90"],
      "Z then X Y home": ["G91 G28 Z0", "G28 X0 Y0", "G90"],
      "parking position (G30)": ["G30"],
      "stay": [],
    }[opt("endPosition")];
    if (!end) {
      error(`the end position is one of "Z home", "Z then X Y home", "parking position (G30)" ` +
            `or "stay", not "${opt("endPosition")}"`);
    }
    this.footer = [...end, massoEnd(this.options)];
    this.spindleCw = "M03";
    this.spindleCcw = "M04";
    this.spindleStop = "M05";
  }

  opt(id) {
    return optionOf(this.options, id);
  }

  // -- Program ------------------------------------------------------------------------------

  programBegin(program) {
    const capacity = program.machine?.tool_capacity ?? 0;
    for (const tool of program.tools ?? []) {
      if (!(tool.number >= 1 && tool.number <= MAX_TOOL)) {
        error(`tool ${tool.number} (${tool.name}): MASSO's spindle tools are T1 to T${MAX_TOOL}`);
      }
      if (capacity > 0 && tool.number > capacity) {
        error(`tool ${tool.number} (${tool.name}): the machine holds tools 1 to ${capacity}`);
      }
    }
    super.programBegin(program);
    // MASSO has A and B, no C: a trunnion's C axis is written as the letter it does not use [R].
    const kinematics = program.machine?.kinematics;
    if (kinematics === "mill5_table_ac") {
      this.rotaryWords.C = word("B", this.formats.rotary);
    } else if (kinematics === "mill5_table_bc") {
      this.rotaryWords.C = word("A", this.formats.rotary);
    }
    this.toolsChanged = 0;
    this.spindleStopped = false; // M05 written since the spindle last started
    this.coolantState = [];
    this.simultaneous = false;
    this.forceXY = false; // the first move after G40 states X and Y [G: G40]
    this.cycleSignature = null;
    this.compensating = false; // G41/G42 on
    this.wearOnly = false; // it offsets by the wear alone: the path is the tool's centre
    this.lastCompensated = null; // the last move under G41/G42, for the refusal
    this.keptOnLeadOut = false; // that move was the lead-out line
    this.cutterRadius = 0; // [mm] the operation's tool
    this.rotaryAt = null; // [A, B, C] of the last move that gave them
    this.operationName = null;
    if (program.project || program.setup) {
      this.note([program.project, program.setup].filter((s) => s).join(" - "));
    }
    if (program.post) {
      this.note(`POSTED WITH ${program.post.id} ${program.post.version}` +
                (program.time ? ` ${program.time}` : ""));
    }
  }

  programEnd(program) {
    this.leaveInverseTime(); // the next program does not start in G93
    this.flushPending();
    this.coolant({ coolants: [] });
    if (this.opt("unwindRotary") && program.machine?.kinematics !== "mill3") {
      // Turning the table with the tool where the last cut left it could swing the part into it.
      if (this.opt("endPosition") === "stay") {
        error("unwinding the rotary axes at the end needs Z raised first, and the end position " +
              "is \"stay\": choose an end position that raises Z, or turn unwinding off");
      }
      // G91 G28 A0 turns A to 0 within one revolution [G: G28], with Z home.
      const axes = program.machine?.kinematics === "mill4_a" ? ["A"] : ["A", "B"];
      const unwind = "G91 G28 " + axes.map((a) => `${a}0`).join(" ");
      const last = this.footer[this.footer.length - 1];
      const end = this.footer.slice(0, -1).filter((line) => line !== "G90");
      if (end.includes("G30")) {
        // G30 ends with Z at its own parking height [G: G30]: unwind with Z home, then park.
        this.footer = ["G91 G28 Z0", unwind, "G90", ...end, last];
      } else {
        this.footer = [...end, unwind, "G90", last]; // after the end position's Z home
      }
    }
    super.programEnd(program);
  }


  /// A comment.
  note(text) {
    const clean = out.commentText(text ?? "");
    if (clean !== "") {
      out.comment(clean);
    }
  }

  comment(i) {
    this.note(i.text);
  }

  // -- Operations ---------------------------------------------------------------------------

  operationBegin(op) {
    this.operationName = op.name;
    const cutter = (this.program.tools ?? []).find((t) => t.number === op.tool);
    this.cutterRadius = (cutter?.diameter ?? 0) / 2;
    this.note(op.name);
    this.note(op.comment);
    this.simultaneous = op.orientation === "simultaneous";
    if (this.simultaneous) {
      const tool = (this.program.tools ?? []).find((t) => t.number === op.tool);
      const length = tool ? `${this.length(tool.gauge_length)} ${this.inch ? "IN" : "MM"}` : "?";
      this.note(`NO TCP: VALID ONLY FOR T${op.tool} GAUGE LENGTH ${length}`);
      this.note("AND THE PIVOT OF THE MACHINE IT WAS POSTED FOR");
    }
  }

  operationEnd(op) {
    this.simultaneous = false;
  }

  // -- Tools, spindle, coolant --------------------------------------------------------------

  toolChange(i) {
    if (!(i.tool >= 1 && i.tool <= MAX_TOOL)) {
      error(`tool ${i.tool}: MASSO's spindle tools are T1 to T${MAX_TOOL}`);
    }
    this.flushPending();
    // Always M05 before M06 [M: M06].
    if (!this.spindleStopped) {
      out.block(this.spindleStop);
      this.spindleStopped = true;
      this.rpm = 0;
    }
    if (this.opt("zUpBeforeToolChange")) {
      out.block("G53 G00 Z0");
    }
    if (this.opt("toolMessage")) {
      massoMessage(`T${i.tool} ${i.tool_name ?? ""}`);
    }
    if (this.toolsChanged > 0 && this.opt("optionalStop")) {
      out.block("M01");
    }
    super.toolChange(i);
    this.toolsChanged += 1;
  }

  spindle(i) {
    super.spindle(i);
    this.spindleStopped = !(i.rpm > 0);
  }

  /// MASSO has no spindle orientation: fine and back boring need it.
  spindleOrient(i) {
    error("MASSO has no spindle orientation (M19): fine boring and back boring cannot be " +
          "posted; choose another boring cycle for the operation");
  }

  coolant(i) {
    massoCoolant(this, i);
  }

  /// After M00 or M01 the coolants on may have stopped: the next coolant instruction turns on
  /// those it wants, and off those that may still be on.
  coolantStopped() {
    if (this.coolantsUnsure === undefined) {
      this.coolantsUnsure = this.coolantState;
    }
    this.coolantState = [];
  }

  /// After raw G-code: the base's safe start, and nothing known of this post's own state.
  forgetModes() {
    super.forgetModes();
    this.coolantState = [];
    this.spindleStopped = false;
    this.cycleSignature = null;
    this.compensating = false;
    this.forceXY = false;
    this.rotaryAt = null;
  }

  // -- Motion -------------------------------------------------------------------------------

  /// After G40, the first move states X and Y [G: G40].
  afterCompensation(i) {
    if (!this.forceXY) return i;
    this.forceXY = false;
    this.axisWords[0].reset();
    this.axisWords[1].reset();
    return { ...i, x: i.x ?? this.position.x, y: i.y ?? this.position.y };
  }

  /// Under G41/G42 only X and Y may move: Z, A or B moves give unpredictable motion
  /// [G: G41, plane and axes].
  inPlane(i) {
    if (!this.compensating) return;
    // As written: a difference that rounds away moves nothing, one that rounds up does.
    const zMoves = i.z != null && this.length(i.z) !== this.length(this.position.z);
    const angle = (v) => this.formats.rotary.format(v);
    const rotary = [i.a, i.b, i.c];
    const turns = i.axes && this.rotaryAt &&
                  rotary.some((v, k) => v != null && angle(v) !== angle(this.rotaryAt[k] ?? v));
    if (zMoves || turns) {
      const axis = zMoves ? "Z" : "a rotary axis";
      error(`${this.operationName ?? "an operation"}: with cutter compensation in the control ` +
            `(G41/G42) MASSO moves only X and Y, and a move changes ${axis} (a ramp, a tab or ` +
            "a helix): compute the compensation in OxCAM for this operation");
    }
  }

  /// Where the rotary axes are, for inPlane.
  rotaryFrom(i) {
    if (i.axes) this.rotaryAt = [i.a, i.b, i.c];
  }

  rapid(i) {
    super.rapid(this.afterCompensation(i));
    this.rotaryFrom(i);
  }

  linear(i) {
    if (i.pitch > 0) {
      error("MASSO's G32 threading is for lathes: a thread on the mill is posted as moves");
    }
    this.inPlane(i);
    this.lastCompensated = "a cutting move";
    this.keptOnLeadOut = i.feed_class === "lead_out";
    super.linear(this.afterCompensation(i));
    this.rotaryFrom(i);
  }

  /// The XY length of a line from where the tool is, in the output unit, between the coordinates
  /// as written: rounding can make the line shorter.
  writtenLength(i) {
    const written = (mm) => Number.parseFloat(this.length(mm));
    return Math.hypot(written(i.x ?? this.position.x) - written(this.position.x),
                      written(i.y ?? this.position.y) - written(this.position.y));
  }

  /// What the tool table's diameter offsets the path by [mm]: the cutter's radius, or nothing
  /// known here when it holds only the wear.
  offsetRadius() {
    return this.wearOnly ? 0 : this.cutterRadius;
  }

  noLeadOut(what) {
    const longer = this.wearOnly ? "" : " longer than the cutter's radius";
    const radius = this.wearOnly ? ""
                                 : ` (${this.length(this.cutterRadius)} ${this.units})`;
    error(`${this.operationName ?? "an operation"}: MASSO cancels cutter compensation (G40) and ` +
          `then needs a straight lead-out in X and Y${longer}${radius}, and the compensated cut ` +
          `ends with ${what}: set the operation's "Lead line length"${longer}, or ` +
          "compute the compensation in OxCAM");
  }

  arc(i) {
    if (this.compensating && i.plane) {
      error(`${this.operationName ?? "an operation"}: with cutter compensation in the control ` +
            `(G41/G42) MASSO moves only X and Y, and an arc is in the ${i.plane} plane: compute ` +
            "the compensation in OxCAM for this operation");
    }
    this.inPlane(i);
    this.lastCompensated = "an arc";
    this.keptOnLeadOut = false;
    super.arc(i);
    this.rotaryFrom(i);
  }

  index(i) {
    super.index(i);
    this.rotaryFrom(i);
  }

  compensationOn(i) {
    if (!this.opt("cutterCompensation")) {
      error("an operation compensates the cutter in the control (G41/G42), which is part of " +
            "MASSO's Advanced portfolio: turn on the post's \"cutter compensation\" option if " +
            "the control has it, or compute the compensation in OxCAM");
    }
    this.wearOnly = i.wear_only === true;
    // The lead-out must be longer than the cutter's radius: no diameter, no check.
    if (!this.wearOnly && !(Number.isFinite(this.cutterRadius) && this.cutterRadius > 0)) {
      error(`${this.operationName ?? "an operation"}: cutter compensation in the control (G41/G42) ` +
            "needs the cutter's diameter, to check the lead-out against MASSO's, and the tool has " +
            "none: set the tool's diameter, or compute the compensation in OxCAM");
    }
    // MASSO turns compensation on along a straight lead-in in X and Y longer than the cutter's
    // radius [G: G41, lead-in/lead-out]: G41/G42 goes in the next move's block.
    const next = this.program.peek();
    const lead = next?.op === "linear" ? this.writtenLength(next) : null;
    if (lead === null || !(lead > this.toUnit(this.offsetRadius()))) {
      const what = lead === null ? "an arc" : `a line of ${this.formats.linear.format(lead)} ` +
                                              this.units;
      const longer = this.wearOnly ? "" : " longer than the cutter's radius";
      const radius = this.wearOnly ? ""
                                   : ` (${this.length(this.cutterRadius)} ${this.units})`;
      error(`${this.operationName ?? "an operation"}: MASSO turns cutter compensation on (G41/G42) ` +
            `along a straight lead-in in X and Y${longer}${radius}, and the compensated cut starts ` +
            `with ${what}: set the operation's "Lead line length"${longer}, or compute the ` +
            "compensation in OxCAM");
    }
    super.compensationOn(i);
    this.compensating = true;
  }

  /// Compensation ends on the lead-out line: MASSO cancels it, then moves out on a straight line in
  /// X and Y longer than the cutter's radius [G: G41, lead-in/lead-out; after G40]. G40 goes in
  /// that line's block, with X and Y both.
  compensationOff(i) {
    const next = this.program.peek();
    if (next?.op !== "linear") {
      if (this.keptOnLeadOut) {
        // The lead-out line was cut under compensation: there is no room for it to come off.
        error(`${this.operationName ?? "an operation"}: MASSO cancels cutter compensation (G40) ` +
              "along the lead-out line, and that would cut the part here: choose another start " +
              "point, or compute the compensation in OxCAM");
      }
      this.noLeadOut(this.lastCompensated); // no lead-out line
    }
    const length = this.writtenLength(next);
    if (!(length > this.toUnit(this.offsetRadius()))) {
      this.noLeadOut(`a line of ${this.formats.linear.format(length)} ${this.units}`);
    }
    super.compensationOff(i);
    this.compensating = false;
    this.forceXY = true; // afterCompensation states X and Y
  }

  cycle(i) {
    this.leaveInverseTime();
    // A new cycle needs G80 first [G: G81].
    const signature = JSON.stringify(i.cycle);
    if (this.cycleSignature !== null && signature !== this.cycleSignature) {
      this.endCycle();
    }
    this.cycleSignature = signature;
    super.cycle(i);
  }

  cycleCancel(i) {
    super.cycleCancel(i);
    this.cycleSignature = null;
  }

  endCycle() {
    if (this.cycleSignature !== null) {
      this.flushPending();
      out.block("G80");
      this.activeCycle = null;
      this.motion = null;
      this.cycleSignature = null;
    }
  }

  // -- Probing --------------------------------------------------------------------------------

  /// MASSO's G-code probing: G38.7 finds the centre of a bore from inside [G: G38.7], and
  /// G10 L2.1 / L20.1 writes the work offset from where the probe stands [G: G10]. Other probing
  /// cycles are done from MASSO's probing screen.
  probe(i) {
    const op = this.program.operations[i.operation];
    const name = op ? op.name : "a probing operation";
    // Not a pocket: G38.7 searches X and Y both, and a slot open across the axis not measured
    // runs to a soft limit and alarms.
    if (i.check || i.feature !== "bore") {
      error(`${name}: MASSO's G-code probing finds the centre of a bore (G38.7, which touches ` +
            "in X and in Y) and sets a work offset there; it cannot " +
            (i.check ? "check a feature" : `probe a ${i.feature.replaceAll("_", " ")}`) +
            ". Probe from MASSO's probing screen instead");
    }
    const axes = i.axes.split("");
    for (const a of axes) {
      if (Math.abs(i.nominal[a.toLowerCase()]) > 1e-9) {
        error(`${name}: the work offset is set with the ${i.feature}'s centre at ` +
              `${a}${this.length(i.nominal[a.toLowerCase()])}; with MASSO it must be at ${a}0`);
      }
    }
    this.endCycle();
    this.leaveInverseTime();
    this.selectPlane();
    this.flushPending();
    this.startProbing(i);
    this.flushPending(); // what probeOn() left for the next block: before the probe moves
    this.note(`PROBE ${i.feature.toUpperCase()} CENTRE: SET ${this.workOffsetCode(i.work_offset)} ` +
              i.axes);
    // Into the feature at the positioning feed (MASSO has no protected move), then G38.7, which
    // probes -X, +X, -Y, +Y and stops at the centre.
    let measured = false;
    let exit = null; // the last move after the touches: up out of the bore
    for (const move of i.moves) {
      if (move.kind === "measure") {
        if (!measured) {
          out.block("G38.7", "F" + this.formats.feed.format(this.toUnit(i.measure_feed)));
          measured = true;
        }
        continue;
      }
      if (measured) {
        exit = move; // G38.7 ends at the centre: the moves between the touches are its own
        continue;
      }
      const words = [this.motionWord("G1")];
      this.axes(move, false, words);
      words.push(this.feedWord(move.feed));
      out.block(...words);
    }
    const n = i.work_offset;
    const code = n <= 6 ? `G10 L2.1 P${n}` : `G10 L20.1 P${n - 6}`;
    out.block(code, ...axes.map((a) => `${a}0`));
    // X and Y are where G38.7 stopped. Out of the bore straight up, to the height the cycle
    // ends at, at the positioning feed.
    this.motion = null;
    this.axisWords.forEach((w) => w.reset());
    this.lastFeed = null;
    if (exit && exit.z != null) {
      const words = [this.motionWord("G1")];
      this.axes({ z: exit.z }, false, words);
      words.push(this.feedWord(exit.feed));
      out.block(...words);
    }
  }

  homeZ(i) {
    this.leaveInverseTime();
    this.flushPending();
    super.homeZ(i);
  }
}
