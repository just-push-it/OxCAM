// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OxCAM's setup sheet (ADR-0012, docs/setup-sheets). A cover with the project and the program's
// totals, then one page per setup: its program, machine, work offset, stock and workholding, two
// pictures of the setup, the tools and the operations. Laid out with tables only, so the PDF
// (Qt's HTML subset) and the HTML file look alike. Copy it in Libraries > Setup Sheets to make
// your own.
//
// Speeds and feeds are written with their `text`: the value as the editors show it (ADR-0004).

import { escape, picture } from "oxcam:sheet";

export const manifest = {
  id: "default",
  name: "Setup sheet",
  version: "1.0.0",
  description: "The project, then each setup: machine, work offset, stock, workholding, pictures, tools and operations with their speeds, feeds and times.",
  engine: 1,
};

const STYLE = `
body { font-family: sans-serif; font-size: 9pt; color: #1a1a1a; }
h1 { font-size: 16pt; margin: 0 0 4pt 0; }
h2 { font-size: 13pt; margin: 0 0 4pt 0; }
h3 { font-size: 10pt; margin: 8pt 0 3pt 0; }
table { border-collapse: collapse; }
td, th { padding: 2pt 4pt; vertical-align: top; }
th { background-color: #e4e8ec; text-align: left; font-weight: bold; }
.grid td, .grid th { border: 1px solid #9aa3ab; }
.label { color: #5a6570; white-space: nowrap; }
.num { text-align: right; white-space: nowrap; }
.muted { color: #5a6570; }
.page { page-break-before: always; }
.nowrap { white-space: nowrap; }
`;

/// Text for the sheet: escaped; null, undefined and "" become a dash.
function t(value) {
  if (value === null || value === undefined || value === "") {
    return "&#8212;";
  }
  return escape(String(value));
}

/// A number with `decimals` decimals, or a dash.
function n(value, decimals) {
  return typeof value === "number" ? value.toFixed(decimals) : "&#8212;";
}

/// A speed or feed as the editors show it, with its unit.
function speed(value, unit) {
  return value ? `${escape(value.text)} ${escape(unit)}` : "&#8212;";
}

/// Seconds as h:mm:ss (m:ss under an hour).
function duration(seconds) {
  if (typeof seconds !== "number") {
    return "&#8212;";
  }
  const total = Math.round(seconds);
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = total % 60;
  const two = (v) => String(v).padStart(2, "0");
  return h > 0 ? `${h}:${two(m)}:${two(s)}` : `${m}:${two(s)}`;
}

/// Rows of label and value cells, `columns` pairs to a row.
function facts(pairs, columns) {
  let rows = "";
  for (let i = 0; i < pairs.length; i += columns) {
    rows += "<tr>";
    for (let c = 0; c < columns; ++c) {
      const pair = pairs[i + c];
      rows += pair
        ? `<td class="label" width="12%">${pair[0]}</td><td width="${Math.floor(76 / columns)}%"><b>${pair[1]}</b></td>`
        : "<td></td><td></td>";
    }
    rows += "</tr>";
  }
  return `<table width="100%" cellspacing="0" cellpadding="2">${rows}</table>`;
}

function stockText(stock, units) {
  const len = units.length;
  const size = (v) => `${n(v, len === "in" ? 4 : 2)}`;
  let shape = "";
  switch (stock.kind) {
    case "box":
      shape = `Box ${stock.size.map(size).join(" &#215; ")} ${len}`;
      break;
    case "cylinder":
      shape = `Bar &#216;${size(stock.diameter)} &#215; ${size(stock.length)} ${len}`;
      break;
    case "tube":
      shape = `Tube &#216;${size(stock.diameter)} / &#216;${size(stock.inner_diameter)} &#215; ${size(stock.length)} ${len}`;
      break;
    case "hex":
      shape = `Hex ${size(stock.across_flats)} AF &#215; ${size(stock.length)} ${len}`;
      break;
    case "model":
      shape = `${t(stock.model)} (${stock.size.map(size).join(" &#215; ")} ${len})`;
      break;
    default:
      shape = "";
  }
  if (stock.source === "from_setup") {
    shape = `From setup ${t(stock.from_setup)}${shape ? ": " + shape : ""}`;
  }
  if (stock.problem) {
    shape += ` <span class="muted">(${t(stock.problem)})</span>`;
  }
  return shape || "&#8212;";
}

function workholdingText(setup, units) {
  const w = setup.workholding;
  const parts = [];
  if (w) {
    let text = t(w.name);
    if (w.holding) {
      text += `, ${t(w.holding)}`;
    }
    if (w.jaw_set) {
      text += `, jaws ${t(w.jaw_set.name)}`;
      if (w.jaw_set.option) {
        text += ` (${t(w.jaw_set.option)})`;
      }
    }
    if (w.jaws === "opening" && typeof w.opening === "number") {
      text += `, open ${n(w.opening, 3)} ${units.length}`;
    }
    if (typeof w.grip_depth === "number") {
      text += `, grip ${n(w.grip_depth, 3)} ${units.length}`;
    }
    if (w.from_setup) {
      text += ` <span class="muted">(kept from ${t(w.from_setup)})</span>`;
    }
    parts.push(text);
  }
  for (const fixture of setup.fixtures) {
    parts.push(t(fixture));
  }
  if (setup.tailstock) {
    parts.push("Tailstock");
  }
  if (setup.steady_rest) {
    parts.push("Steady rest");
  }
  return parts.length ? parts.join("; ") : "&#8212;";
}

function wcsText(setup, units) {
  const o = setup.wcs.origin.map((v) => n(v, units.length === "in" ? 4 : 3));
  return `${t(setup.work_offset.code)} at X${o[0]} Y${o[1]} Z${o[2]}`;
}

function toolTable(setup, units) {
  const len = units.length;
  const dec = len === "in" ? 4 : 3;
  let rows = "";
  for (const tool of setup.tools) {
    const description = [tool.name, tool.comment].filter((s) => s).map(t).join("<br>");
    const size = tool.turning
      ? `R${n(tool.insert.nose_radius, dec)}`
      : `&#216;${n(tool.diameter, dec)}${tool.corner_radius > 0 ? ` R${n(tool.corner_radius, dec)}` : ""}`;
    rows += `<tr>
      <td class="num"><b>T${tool.number}</b></td>
      <td>${description || "&#8212;"}</td>
      <td>${t(tool.type_label)}</td>
      <td class="num">${size}</td>
      <td class="num">${tool.turning ? "&#8212;" : tool.flutes}</td>
      <td>${t(tool.holder)}</td>
      <td class="num">${n(tool.stickout, dec)}</td>
      <td class="num">${n(tool.gauge_length, dec)}</td>
      <td>${tool.operations.map(t).join(", ")}</td>
    </tr>`;
  }
  return `<table class="grid" width="100%" cellspacing="0" cellpadding="3">
    <tr><th>Tool</th><th>Description</th><th>Type</th><th>Size (${len})</th><th>Flutes</th>
        <th>Holder</th><th>Stickout (${len})</th><th>Gauge length (${len})</th><th>Operations</th></tr>
    ${rows}
  </table>`;
}

/// The stock to leave the operation's parameters give: "0.200" or "0.200 / 0.100" (radial, axial).
function stockToLeave(op) {
  const p = (key) => op.parameters.find((x) => x.key === key);
  const all = p("stock_to_leave");
  const xy = p("stock_to_leave_xy");
  const z = p("stock_to_leave_z");
  if (xy && z) {
    return `${t(xy.text)} / ${t(z.text)}`;
  }
  return all ? t(all.text) : "&#8212;";
}

function operationTable(setup, units) {
  const len = units.length;
  const dec = len === "in" ? 4 : 3;
  let rows = "";
  setup.operations.forEach((op, i) => {
    if (!op.enabled) {
      rows += `<tr class="muted"><td class="num">${i + 1}</td><td colspan="12"><s>${t(op.name)}</s> (off)</td></tr>`;
      return;
    }
    const f = op.feeds || {};
    const feeds = [];
    const feed = (label, value) => {
      if (value) feeds.push(`<span class="nowrap">${label} ${escape(value.text)}</span>`);
    };
    feed("Cut", f.cut);
    feed("Plunge", f.plunge);
    feed("Ramp", f.ramp);
    feed("Lead", f.lead);
    feed("Pull", f.pull);
    const perTurn = [];
    if (op.feed_per_tooth) perTurn.push(`fz ${escape(op.feed_per_tooth.text)}`);
    if (op.feed_per_rev) perTurn.push(`<span class="nowrap">${speed(op.feed_per_rev, units.feed_per_rev)}</span>`);
    if (f.lead_per_rev) perTurn.push(`<span class="nowrap">Lead ${speed(f.lead_per_rev, units.feed_per_rev)}</span>`);
    const spindle = op.spindle
      ? escape(op.spindle.text)
      : op.surface_speed
        ? `<span class="nowrap">${speed(op.surface_speed, units.surface_speed)}</span>`
        : "&#8212;";
    const depths = [];
    if (op.axial_depth > 0) depths.push(`<span class="nowrap">ap ${n(op.axial_depth, dec)}</span>`);
    if (op.radial_depth > 0) depths.push(`<span class="nowrap">ae ${n(op.radial_depth, dec)}</span>`);
    const h = op.heights;
    const z = typeof h.top === "number" || typeof h.bottom === "number"
      ? `${n(h.top, dec)} / ${n(h.bottom, dec)}`
      : "&#8212;";
    const name = t(op.name) + (op.comment ? `<br><span class="muted">${t(op.comment)}</span>` : "");
    const time = op.time_problem
      ? `<span class="muted">${t(op.time_problem)}</span>`
      : duration(op.time) + (op.times_machined > 1 ? ` <span class="muted">(${op.times_machined}&#215;)</span>` : "");
    rows += `<tr>
      <td class="num">${i + 1}</td>
      <td>${name}</td>
      <td>${t(op.strategy_label)}</td>
      <td class="num">${op.tool === null ? "&#8212;" : "T" + op.tool}</td>
      <td class="num">${spindle}</td>
      <td>${feeds.join("<br>") || "&#8212;"}</td>
      <td>${perTurn.join("<br>") || "&#8212;"}</td>
      <td>${op.coolant ? t(op.coolant.name) : "&#8212;"}</td>
      <td>${depths.join("<br>") || "&#8212;"}</td>
      <td class="num">${stockToLeave(op)}</td>
      <td class="num">${z}</td>
      <td class="num">${time}</td>
    </tr>`;
  });
  return `<table class="grid" width="100%" cellspacing="0" cellpadding="3">
    <tr><th width="3%">#</th><th width="14%">Operation</th><th width="10%">Strategy</th>
        <th width="5%">Tool</th><th width="7%">Spindle<br>(${units.spindle_speed})</th>
        <th width="12%">Feeds<br>(${units.feed})</th><th width="9%">Per tooth / rev (${len})</th>
        <th width="7%">Coolant</th><th width="9%">Depths<br>(${len})</th>
        <th width="9%">Stock to leave (${len})</th><th width="10%">Top / bottom (${len})</th>
        <th width="5%">Time</th></tr>
    ${rows}
  </table>`;
}

function setupPage(setup, sheet) {
  const units = sheet.units;
  const machine = setup.machine ? t(setup.machine.name) : `<span class="muted">${t(setup.machine_problem)}</span>`;
  const post = setup.post
    ? `${t(setup.post.name)} ${t(setup.post.version)}`
    : `<span class="muted">${t(setup.post_problem)}</span>`;
  const iso = picture({ setup: setup.id, view: "iso", width: 900, height: 640, toolpaths: "none" });
  const top = picture({ setup: setup.id, view: "top", width: 900, height: 640, toolpaths: "none" });
  const totals = setup.totals;
  return `
  <div class="page">
    <h2>Setup ${setup.index}: ${t(setup.name)}</h2>
    ${facts([
      ["Program", `${t(setup.program.name)} (O${setup.program.number})`],
      ["Machine", machine],
      ["Work offset", wcsText(setup, units)],
      ["Post", post],
      ["Part", t(setup.part)],
      ["Stock", stockText(setup.stock, units)],
      ["Workholding", workholdingText(setup, units)],
      ["Time", `${duration(totals.time)} (${totals.tools} tools, ${totals.tool_changes} tool changes)`],
    ], 2)}
    <table width="100%" cellspacing="0" cellpadding="4"><tr>
      <td width="50%" align="center"><img src="${iso}" width="330"></td>
      <td width="50%" align="center"><img src="${top}" width="330"></td>
    </tr></table>
    <h3>Tools</h3>
    ${toolTable(setup, units)}
    <h3>Operations</h3>
    ${operationTable(setup, units)}
  </div>`;
}

export default function (sheet) {
  const p = sheet.project;
  const date = sheet.time.slice(0, 10);
  let setupRows = "";
  for (const setup of sheet.setups) {
    setupRows += `<tr>
      <td>${setup.index}</td><td>${t(setup.name)}</td>
      <td>${t(setup.program.name)} (O${setup.program.number})</td>
      <td>${setup.machine ? t(setup.machine.name) : "&#8212;"}</td>
      <td>${t(setup.work_offset.code)}</td>
      <td>${setup.post ? t(setup.post.name) : "&#8212;"}</td>
      <td class="num">${setup.totals.tools}</td>
      <td class="num">${duration(setup.totals.time)}</td>
    </tr>`;
  }
  return `<html><head><meta charset="utf-8"><title>${t(p.name)}</title><style>${STYLE}</style></head><body>
    <h1>${t(p.name)}</h1>
    ${facts([
      ["Part", t(p.part)],
      ["Material", t(p.material)],
      ["Programmer", t(p.programmer)],
      ["Date", t(date)],
      ["File", t(p.file)],
      ["Units", p.display_unit === "in" ? "inch" : "mm"],
    ], 2)}
    ${p.notes ? `<p>${t(p.notes).replace(/\n/g, "<br>")}</p>` : ""}
    <h3>Setups</h3>
    <table class="grid" width="100%" cellspacing="0" cellpadding="3">
      <tr><th>#</th><th>Setup</th><th>Program</th><th>Machine</th><th>Work offset</th>
          <th>Post</th><th class="nowrap">Tools</th><th>Time</th></tr>
      ${setupRows}
      <tr><td colspan="6"><b>Program</b></td><td class="num"><b>${sheet.totals.tools}</b></td>
          <td class="num"><b>${duration(sheet.totals.time)}</b></td></tr>
    </table>
    ${sheet.setups.map((s) => setupPage(s, sheet)).join("")}
  </body></html>`;
}
