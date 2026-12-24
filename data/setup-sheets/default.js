// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OxCAM's setup sheet (ADR-0012, docs/user/setup-sheets): what the operator needs to load the
// tools, hold the part, set the work zero and run the right program. Each setup starts on a page
// of its own: the setup, two pictures of it, its tools by number and its operations in order.
// Laid out with tables only, so the PDF (Qt's HTML subset) and the HTML file look alike. Copy it in
// Libraries > Setup Sheets to make your own; the data has much more than this sheet prints.

import { escape, picture, warning } from "oxcam:sheet";

export const manifest = {
  id: "default",
  name: "Setup sheet",
  version: "2.0.0",
  description: "A page for each setup: program, machine, stock, workholding, work zero, pictures, tools and operations.",
  engine: 1,
  page: { margin: 13 },
};

const STYLE = `
body { font-family: sans-serif; font-size: 11pt; color: #000000; }
h1 { font-size: 20pt; margin: 0; }
h2 { font-size: 14pt; margin: 0; }
.label { color: #444444; }
.note { font-size: 10pt; color: #444444; }
.rule td { border-bottom: 1px solid #a0a0a0; }
.title td { font-size: 14pt; font-weight: bold; }
.names td { font-size: 10pt; color: #444444; border-bottom: 2px solid #000000; }
.page { page-break-before: always; }
`;

/// Room between two tables: Qt gives an empty paragraph no height.
const GAP = `<p style="font-size: 9pt; margin: 0;">&nbsp;</p>`;

/// Text for the sheet, its line breaks kept.
function t(value) {
  return escape(String(value)).replace(/\n/g, "<br>");
}

/// A length as it is set: up to four decimals, no zeros at its end ("6.35", "10").
function size(value) {
  return String(Number(value.toFixed(4)));
}

function join(parts, separator) {
  return parts.filter((p) => p).join(separator);
}

/// "setup 1", for the setup of that name; its name when more than one has it.
function setupNamed(name, sheet) {
  const found = sheet.setups.filter((s) => s.name === name);
  return found.length === 1 ? `setup ${found[0].index}` : t(name);
}

function stockText(setup, sheet) {
  const stock = setup.stock;
  if (stock.source === "from_setup") {
    return stock.from_setup ? `From ${setupNamed(stock.from_setup, sheet)}` : "";
  }
  const material = sheet.project.material && t(sheet.project.material);
  return join([stockSize(stock, sheet.units), material], ", ");
}

function stockSize(stock, units) {
  const len = units.length;
  switch (stock.kind) {
    case "box":
      return `${stock.size.map(size).join(" &#215; ")} ${len}`;
    case "cylinder":
      return `&#216;${size(stock.diameter)} &#215; ${size(stock.length)} ${len}`;
    case "tube":
      return `&#216;${size(stock.diameter)} &#215; ${size(stock.length)} ${len}, bore &#216;${size(stock.inner_diameter)} ${len}`;
    case "hex":
      return `Hex ${size(stock.across_flats)} &#215; ${size(stock.length)} ${len}`;
    case "model":
      return `${stock.model ? t(stock.model) + ", " : ""}${stock.size.map(size).join(" &#215; ")} ${len}`;
    default:
      return "";
  }
}

function workholdingText(setup, sheet) {
  const units = sheet.units;
  const w = setup.workholding;
  const parts = [];
  if (w) {
    const jaws = w.jaw_set;
    parts.push(join([
      w.name && t(w.name),
      w.holding && t(w.holding),
      jaws && jaws.name && `${t(jaws.name)}${jaws.option ? ` (${t(jaws.option)})` : ""}`,
      jaws && jaws.grip === "inside" && "gripped inside",
      typeof w.grip_depth === "number" && `grip ${size(w.grip_depth)} ${units.length}`,
      typeof w.parallel_height === "number" &&
        `parallels ${size(w.parallel_height)} ${units.length} high, ` +
          `${size(w.parallel_thickness)} ${units.length} thick`,
      w.from_setup && `kept from ${setupNamed(w.from_setup, sheet)}`,
    ], ", "));
  }
  parts.push(...setup.fixtures.map(t));
  parts.push(setup.tailstock && "Tailstock");
  parts.push(setup.steady_rest && "Steady rest");
  return join(parts, "<br>");
}

/// The work offset and where its zero is, in the words of the setup page's WCS origin.
function zeroText(setup, units) {
  const code = `<b>${t(setup.work_offset.code)}</b>`;
  const from = setup.wcs.from;
  if (!from) {
    return code;
  }
  const lathe = setup.machine && setup.machine.lathe;
  const moved = (axis) => {
    const by = from.offset[axis];
    return by ? ` ${by > 0 ? "+" : "&#8722;"}${size(Math.abs(by))} ${units.length}` : "";
  };
  if (from.reference === "point") {
    const offsets = ["X", "Y", "Z"].map((name, axis) => moved(axis) && name + moved(axis));
    return join([code, from.point && t(from.point), ...offsets], ", ");
  }
  const words = [
    ["left", "centre", "right"],
    ["front", "centre", "back"],
    lathe ? ["back", "middle", "front"] : ["bottom", "middle", "top"],
  ];
  const places = ["X", "Y", "Z"].map((name, axis) => {
    // A lathe's zero is on the spindle: only Z says something, unless it was moved off it.
    const onSpindle = lathe && axis < 2 && from.box[axis] === 1 && !from.offset[axis];
    return onSpindle ? "" : `${name} ${words[axis][from.box[axis]]}${moved(axis)}`;
  });
  const what = { stock_box: "Stock", part_box: "Part", fixture_box: "Fixture" }[from.reference];
  return `${code}, ${what}: ${join(places, ", ")}`;
}

function facts(rows) {
  const lines = rows
    .filter(([, value]) => value)
    .map(([label, value]) => `<tr><td class="label" width="18%">${label}</td><td width="82%">${value}</td></tr>`);
  return `<table class="rule" width="100%" cellspacing="0" cellpadding="5">${lines.join("")}</table>`;
}

/// A table whose title and column names come again on each page it runs over. `columns`: name,
/// width in percent and the cell of a row; a column with nothing in it is left out.
function list(title, columns, rows) {
  const cells = columns.map((c) => rows.map(c.cell));
  const shown = columns.map((c, i) => i).filter((i) => cells[i].some((text) => text));
  if (!shown.length) {
    return "";
  }
  const total = shown.reduce((sum, i) => sum + columns[i].width, 0);
  // The last column takes what is left, so every table is as wide as the page.
  const width = (i) =>
    i === shown[shown.length - 1] ? "" : `width="${Math.round((100 * columns[i].width) / total)}%"`;
  return `<table class="rule" width="100%" cellspacing="0" cellpadding="5">
    <thead>
      <tr class="title"><td colspan="${shown.length}">${title}</td></tr>
      <tr class="names">${shown.map((i) => `<td ${width(i)}>${columns[i].name}</td>`).join("")}</tr>
    </thead>
    <tbody>${rows.map((row, r) => `<tr>${shown.map((i) => `<td ${width(i)}>${cells[i][r]}</td>`).join("")}</tr>`).join("")}</tbody>
  </table>`;
}

function described(name, comment) {
  return join([t(name), comment && `<span class="note">${t(comment)}</span>`], "<br>");
}

function toolSize(tool) {
  if (tool.turning) {
    return tool.insert.nose_radius > 0 ? `R${size(tool.insert.nose_radius)}` : "";
  }
  return `&#216;${size(tool.diameter)}${tool.corner_radius > 0 ? ` R${size(tool.corner_radius)}` : ""}`;
}

function toolList(setup, units) {
  const tools = [...setup.tools].sort((a, b) => a.number - b.number);
  return list("Tools", [
    { name: "", width: 8, cell: (tool) => `<b>T${tool.number}</b>` },
    { name: "Tool", width: 35, cell: (tool) => described(tool.name || tool.type_label, tool.comment) },
    { name: `Size (${units.length})`, width: 14, cell: toolSize },
    { name: `Stickout (${units.length})`, width: 15, cell: (tool) => (tool.stickout ? size(tool.stickout) : "") },
    { name: "Holder", width: 28, cell: (tool) => (tool.holder ? t(tool.holder) : "") },
  ], tools);
}

function operationList(setup) {
  return list("Operations", [
    { name: "", width: 8, cell: (op) => String(op.index) },
    { name: "Operation", width: 78, cell: (op) => described(op.name, op.comment) },
    { name: "Tool", width: 14, cell: (op) => (op.tool === null ? "" : `T${op.tool}`) },
  ], setup.operations.filter((op) => op.enabled).map((op, i) => ({ ...op, index: i + 1 })));
}

function setupPage(setup, sheet) {
  const { project, units, setups } = sheet;
  const first = setup.index === 1;
  const title = setups.length > 1
    ? `Setup ${setup.index} of ${setups.length}: ${t(setup.name)}`
    : t(setup.name);
  const view = (name) => picture({
    setup: setup.id, view: name, width: 1000, height: 720, toolpaths: "none", style: "print",
  });
  return `<div${first ? "" : ' class="page"'}>
    <header><table width="100%" cellspacing="0" cellpadding="5"><tr>
      <td width="70%"><h1>${t(project.name)}</h1><h2>${title}</h2></td>
      <td width="30%" align="right">${join([project.part && `<b>${t(project.part)}</b>`, t(sheet.time.slice(0, 10))], "<br>")}</td>
    </tr></table>
    ${GAP}</header>
    ${facts([
      ["Program", `<b>O${setup.program.number}</b>`],
      ["Machine", setup.machine && t(setup.machine.name)],
      ["Stock", stockText(setup, sheet)],
      ["Workholding", workholdingText(setup, sheet)],
      ["Work zero", zeroText(setup, units)],
      ["Notes", first && project.notes && t(project.notes)],
    ])}
    ${GAP}
    <table width="100%" cellspacing="0" cellpadding="0"><tr>
      <td width="50%" align="left"><img src="${view("iso")}" width="330"></td>
      <td width="50%" align="right"><img src="${view("top")}" width="330"></td>
    </tr></table>
    ${GAP}
    ${toolList(setup, units)}
    ${GAP}
    ${operationList(setup)}
  </div>`;
}

/// What the sheet cannot give is said to who exports it.
function warnOfProblems(setup) {
  const problems = [
    setup.machine_problem,
    setup.stock.problem,
    ...setup.operations.map((op) => op.time_problem && `${op.name}: ${op.time_problem}`),
  ];
  problems.filter((p) => p).forEach((p) => warning(`${setup.name}: ${p}`));
}

export default function (sheet) {
  sheet.setups.forEach(warnOfProblems);
  return `<html><head><title>${t(sheet.project.name)}</title><style>${STYLE}</style></head><body>
    ${sheet.setups.map((setup) => setupPage(setup, sheet)).join("")}
  </body></html>`;
}
