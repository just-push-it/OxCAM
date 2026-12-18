// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lathe post for the MASSO G3 controller in lathe mode: X and Z, diameter programming, G96/G97,
// feed per revolution, G32 threads. MASSO's lathe has no C axis, spindle indexing or live
// tooling, and documents no lathe canned cycles: drilling is posted as moves, and tapping, live
// tooling and the sub-spindle are refused.
//
// Sources (syntax facts only, paraphrased; docs/ip/IP-POLICY.md): MASSO's online documentation,
// docs.masso.com.au, as read in December 2026:
//   [G]  Supported G-codes and each code's page (G00-G04, G18, G20, G21, G28, G30, G32, G90,
//        G94-G97, F, N, S, T, comments, invalid G-code).
//   [M]  Supported M-codes and each code's page (M00, M01, M03-M09, M10, M11, M30).
//   [L]  Lathe Quick Start (X and Z only, no C axis or live tooling; diameters; the machine's
//        coordinates and the rear-mounted tool convention; tools changed with M06), Lathe Tool
//        Calibration Steps (the tool table holds each tool's X and Z), Chuck Clamp.
//   [F]  Loading & Running G-Code (.nc files).
// No post processor was used as a source, MASSO's or anyone else's. "MASSO" names the control the
// output is for (nominative use); OxCAM is not affiliated with MASSO. See docs/user/posts/masso-g3.md.
//
// What the control requires, and how this post meets it:
//   - A line the control cannot run is skipped without stopping [G: invalid G-code]: the post
//     writes only codes MASSO documents, and refuses what has none.
//   - X is a diameter, and programs are written as for a rear-mounted tool: MASSO turns X round
//     for a front-mounted one by its tool table [L].
//   - Tools are T1-T100, changed with T before M06 and the spindle stopped with M05 [M: M06]; the
//     tool table applies each tool's X and Z [L].
//   - G96 takes the speed limit in D [G: G96]. G95 (feed per revolution) does not follow the
//     speed G96 sets: it uses the S given before G96 [G: G95]. The post writes the operation's
//     reference speed (G97 S) before G96, so the feed per minute is the one OxCAM computed.
//   - G32 cuts along Z only, with F the pitch; no taper [G: G32]: a thread whose X changes is
//     refused.
//   - Cutter compensation is in the XY plane only [G: G41]: nose radius compensation in the
//     control is refused.
//   - Coolant: M07 mist, M08 flood, M09 both off [M]. The chuck: M10 closes it, M11 opens it
//     [M], for a bar pull. M30 L repeats the program [M: M30].
//   - The end: X, then Z, to machine home with G91 G28 [G: G28], or the parking position (G30).

import { out, error } from "oxcam:post";
import { FanucLathe, coolantsOf, latheVerify, verifyDialect } from "oxcam:fanuc";

export const manifest = {
  id: "masso-g3-lathe",
  name: "MASSO G3 lathe (X and Z, diameter programming)",
  version: "1.0.0",
  engine: 1,
  machines: ["lathe2"],
  extension: "nc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: [], // no lathe canned cycles: holes are moves, tapping is refused
  multiAxis: "tcp",
  // G94 and G95 feed per minute and per revolution [G: G94, G95], as the post writes them.
  verify: verifyDialect(latheVerify, { codes: { "94": "feed_per_minute", "95": "feed_per_rev" } }),
  workOffsets: [{ from: 1, to: 6, code: "G{}", start: 54, name: "Standard" }],
};

export const options = [
  { id: "units", label: "Program units", type: "choice", default: "mm", choices: ["mm", "inch"] },
  { id: "lineNumbers", label: "Line numbers", type: "bool", default: false },
  { id: "optionalStop", label: "Optional stop (M01) before each tool change after the first",
    type: "bool", default: true },
  { id: "endPosition", label: "At the end of the program", type: "choice", default: "X then Z home",
    choices: ["X then Z home", "parking position (G30)", "stay"] },
  { id: "partLoop", type: "choice", default: "end", choices: ["end", "repeat", "count"],
    label: "At the program's end: end (M30), repeat until stopped (M30 L0) or run a count" },
  { id: "partCount", label: "Times to run, when counting (M30 L)", type: "number", default: 1,
    min: 1, max: 999999 },
  { id: "airOutput", label: "Auxiliary output of the air blast (M64/M65 P; 0: none)",
    type: "number", default: 0, min: 0, max: 16 },
];

const DEFAULTS = Object.fromEntries(options.map((o) => [o.id, o.default]));
const optionOf = (values, id) => values?.[id] ?? DEFAULTS[id];

const MAX_TOOL = 100; // T1-T100 [M: M06]

export default class MassoLathe extends FanucLathe {
  constructor(context) {
    super(context);
    const opt = (id) => optionOf(this.options, id);
    const inch = opt("units") === "inch";
    this.units = inch ? "in" : "mm";
    this.decimals = inch ? { linear: 4, feed: 2, dwell: 3, rotary: 3, feedPerRev: 4 }
                         : { linear: 3, feed: 0, dwell: 3, rotary: 3, feedPerRev: 3 };
    this.trailingPoint = false;
    this.lineNumbers = opt("lineNumbers") ? { start: 10, step: 10, max: 99999 } : null;
    this.header = ["({program_name})"];
    this.safeStart = `G18 ${inch ? "G20" : "G21"} G90 G95`;
    this.feedPerMinute = "G94";
    this.feedPerRevolution = "G95";
    this.toolChangeBlocks = ["T{tool} M06 ({tool_name})"];
    this.chuckOpen = "M11";
    this.chuckClose = "M10";
    const end = {
      "X then Z home": ["G91 G28 X0", "G28 Z0", "G90"],
      "parking position (G30)": ["G30"],
      "stay": [],
    }[opt("endPosition")];
    if (!end) {
      error(`the end position is one of "X then Z home", "parking position (G30)" or "stay", ` +
            `not "${opt("endPosition")}"`);
    }
    this.homeZBlocks = ["G91 G28 X0", "G28 Z0", "G90"];
    const loop = opt("partLoop");
    let m30 = "M30";
    if (loop === "repeat") {
      m30 = "M30 L0";
    } else if (loop === "count") {
      const n = Math.round(Number(opt("partCount")));
      if (!(n >= 1)) error("counting runs needs \"Times to run\" of 1 or more");
      m30 = `M30 L${n}`;
    } else if (loop !== "end") {
      error(`the part loop is "end", "repeat" or "count", not "${loop}"`);
    }
    this.footer = [...end, m30];
    // The base's macro part loop is not MASSO's: the footer above says it.
    this.partLoop = "end";
  }

  opt(id) {
    return optionOf(this.options, id);
  }

  programBegin(program) {
    const capacity = program.machine?.tool_capacity ?? 0;
    for (const tool of program.tools ?? []) {
      if (!(tool.number >= 1 && tool.number <= MAX_TOOL)) {
        error(`tool ${tool.number} (${tool.name}): MASSO's tools are T1 to T${MAX_TOOL}`);
      }
      if (capacity > 0 && tool.number > capacity) {
        error(`tool ${tool.number} (${tool.name}): the machine holds tools 1 to ${capacity}`);
      }
    }
    super.programBegin(program);
    this.toolsChanged = 0;
    this.spindleStopped = false;
    this.coolantState = [];
    this.cssReference = 0; // the S G95 uses while G96 is on
    if (program.project || program.setup) {
      this.note([program.project, program.setup].filter((s) => s).join(" - "));
    }
    if (program.post) {
      this.note(`POSTED WITH ${program.post.id} ${program.post.version}` +
                (program.time ? ` ${program.time}` : ""));
    }
  }

  programEnd(program) {
    this.coolant({ coolants: [] });
    super.programEnd(program);
  }

  note(text) {
    const clean = out.commentText(text ?? "");
    if (clean !== "") {
      out.comment(clean);
    }
  }

  comment(i) {
    this.note(i.text);
  }

  operationBegin(op) {
    if (op.spindle === "sub") {
      this.notOnMasso("a sub-spindle");
    }
    this.note(op.name);
    this.note(op.comment);
  }

  notOnMasso(what) {
    error(`MASSO's lathe controls X and Z only, without ${what}: post this operation for ` +
          "another machine");
  }

  toolChange(i) {
    if (!(i.tool >= 1 && i.tool <= MAX_TOOL)) {
      error(`tool ${i.tool}: MASSO's tools are T1 to T${MAX_TOOL}`);
    }
    this.flushPending();
    if (!this.spindleStopped) {
      out.block("M05"); // always M05 before M06 [M: M06]
      this.spindleStopped = true;
    }
    if (this.toolsChanged > 0 && this.opt("optionalStop")) {
      out.block("M01");
    }
    super.toolChange(i);
    this.toolsChanged += 1;
  }

  spindle(i) {
    if (i.spindle === "sub") {
      this.notOnMasso("a sub-spindle");
    }
    if (this.stoppedFeeds && i.rpm > 0) {
      out.block(this.feedPerRevolution);
      this.feedPerRev = true;
      this.stoppedFeeds = false;
      this.lastFeed = null;
    }
    this.rpm = i.rpm;
    this.lastFeed = null;
    const whole = this.formats.whole;
    const direction = i.reverse ? this.spindleCcw : this.spindleCw;
    if (i.rpm <= 0) {
      out.block(this.spindleStop);
    } else if ((i.surface_speed ?? 0) > 0) {
      // G95 uses the S given before G96 [G: G95]: the reference speed, then CSS with its limit.
      const vc = this.units === "in" ? i.surface_speed / 0.3048 : i.surface_speed;
      out.block("G97", `S${whole.format(i.rpm)}`);
      out.block("G96", (i.max_rpm ?? 0) > 0 ? `D${whole.format(i.max_rpm)}` : "",
                `S${whole.format(vc)}`);
      out.block(direction);
    } else {
      out.block("G97", `S${whole.format(i.rpm)}`, direction);
    }
    this.spindleStopped = !(i.rpm > 0);
  }

  coolant(i) {
    const want = coolantsOf(i);
    const code = (c, on) => {
      if (c === "flood") return on ? "M08" : "M09";
      if (c === "mist") return on ? "M07" : "M09";
      const value = c === "air" ? this.opt("airOutput") : 0;
      const output = Number(value ?? 0);
      if (output === 0) {
        error(`an operation uses ${c.replaceAll("_", " ")} coolant, which MASSO has no code ` +
              "for: choose another coolant for the operation" +
              (c === "air" ? ", or give the air blast's auxiliary output in the options" : ""));
      }
      if (!(Number.isInteger(output) && output >= 1 && output <= 16)) { // P1-P16 [M: M64]
        error(`the auxiliary output of the air blast is ${value}: MASSO's are numbered 1 to 16`);
      }
      return `${on ? "M64" : "M65"} P${output}`;
    };
    // After a stop or raw code (the base's coolantsUnsure): the coolants that may still be on,
    // null for any. None is surely on: the wanted ones are turned on again.
    const unsure = this.coolantsUnsure;
    this.coolantsUnsure = undefined;
    const known = () => {
      const air = Number(this.opt("airOutput") ?? 0);
      return Number.isInteger(air) && air >= 1 && air <= 16 ? ["flood", "air"] : ["flood"];
    };
    const on = unsure === undefined ? this.coolantState : (unsure ?? known());
    if (unsure === undefined && want.length === on.length && want.every((c) => on.includes(c))) {
      return;
    }
    const codes = want.map((c) => code(c, true));
    this.flushPending();
    let left = unsure === undefined ? on.filter((c) => want.includes(c)) : [];
    const offCodes = [];
    for (const c of on) {
      if (!want.includes(c) && !offCodes.includes(code(c, false))) offCodes.push(code(c, false));
    }
    if (offCodes.includes("M09")) {
      left = left.filter((c) => c !== "flood" && c !== "mist"); // M09 turns both off
    }
    for (const c of offCodes) out.block(c);
    const onCodes = [];
    want.forEach((c, k) => {
      if (!left.includes(c) && !onCodes.includes(codes[k])) onCodes.push(codes[k]);
    });
    for (const c of onCodes) out.block(c);
    this.coolantState = want;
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
    this.cssReference = 0;
    // The safe start's G95: a move with the spindle stopped selects G94 again.
    this.feedPerRev = true;
    this.stoppedFeeds = false;
  }

  linear(i) {
    if (i.pitch > 0 && i.x != null && Math.abs(i.x - this.position.x) > 1e-6) {
      error("MASSO's G32 cuts threads along Z only, without taper: a thread whose diameter " +
            "changes (a taper, or a pull-out at its end) cannot be posted");
    }
    super.linear(i);
  }

  compensationOn(i) {
    error("MASSO compensates the cutter in the XY plane only: compute the tool nose radius " +
          "compensation in OxCAM for this operation");
  }

  liveTool(i) {
    if (i.rpm > 0) this.notOnMasso("live tooling or a C axis");
  }

  liveTap(i) {
    this.notOnMasso("live tooling");
  }

  polar(i) {
    this.notOnMasso("a C axis");
  }

  wrap(i) {
    this.notOnMasso("a C axis");
  }

  spindleOrient(i) {
    this.notOnMasso("spindle indexing");
  }

  barFeeder(i) {
    error("MASSO documents no bar feeder codes: post bar work for another control");
  }

  subAxis(i) {
    this.notOnMasso("a sub-spindle");
  }

  spindleSync(i) {
    this.notOnMasso("a sub-spindle");
  }

  probe(i) {
    error("MASSO's lathe has no probing: post probing operations for another machine");
  }
}
