/* DSA Network Failure & Routing Engine — frontend.
 * Talks to the C++ engine via POST /api with JSON bodies (see engine/main.cpp).
 * Sections: graph editor (persistent SVG view + visual editing), input modes,
 * algorithms, connectivity, MST, failures, reroute, traffic, analysis,
 * benchmarks, algorithm animation, data-structures panel.
 * No framework used on purpose (kept lightweight). */

"use strict";

const $ = (sel, el) => (el || document).querySelector(sel);
const $$ = (sel, el) => Array.from((el || document).querySelectorAll(sel));

const state = {
  graph: { directed: false, nodes: [], edges: [] },
  tool: "pan",
  selectedNode: null,        // node id
  selectedEdge: null,        // edge id
  pendingEdge: null,         // first picked node id while linking
  source: null, target: null, // routing endpoints
  pathEdges: [], altEdges: [], pathNodes: [],
  criticalEdges: new Set(), criticalNodes: new Set(),
  congestion: new Map(),
  panelPrefixes: {},         // per-section ui state
  anim: { steps: [], idx: 0, timer: null, algo: null },
  autoLayoutTimer: null,
  view: { zoom: 1, tx: 0, ty: 0 },
};

const size = { w: 1200, h: 820 };
const MIN_ZOOM = 0.05, MAX_ZOOM = 60;
const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

/* ------------------------------------------------------------------ API --- */
async function api(payload) {
  const res = await fetch("/api", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(payload),
  });
  const text = await res.text();
  try { return JSON.parse(text); } catch (e) { return { ok: false, error: text }; }
}
function toast(msg, isErr) {
  const t = $("#toast");
  t.textContent = msg;
  t.className = isErr ? "show error" : "show";
  clearTimeout(t._h);
  t._h = setTimeout(() => (t.className = ""), 2600);
}
const esc = (s) => String(s ?? "").replace(/[&<>"']/g,
  (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));

/* ------------------------------------------------------------- graph load --- */
let lastRenderKey = "";

async function loadGraph() {
  const r = await api({ cmd: "graph.get" });
  if (!r.ok) { toast(r.error || "failed to load graph", true); return; }
  const g = r.graph;
  state.graph = g;
  $("#chk-directed").checked = !!g.directed;
  $("#st-nodes").textContent = g.summary.nodes;
  $("#st-edges").textContent = g.summary.edges;
  $("#st-active").textContent = g.summary.activeNodes + "/" + g.summary.activeEdges;
  // drop stale highlights that no longer exist
  const nodeIds = new Set(g.nodes.map((n) => n.id));
  const edgeIds = new Set(g.edges.map((e) => e.id));
  if (state.source && !nodeIds.has(state.source)) state.source = null;
  if (state.target && !nodeIds.has(state.target)) state.target = null;
  state.selectedEdge = edgeIds.has(state.selectedEdge) ? state.selectedEdge : null;
  state.pathEdges = state.pathEdges.filter((id) => edgeIds.has(id));
  state.altEdges = state.altEdges.filter((id) => edgeIds.has(id));
  renderGraph();
}

function nodeById(id) { return state.graph.nodes.find((n) => n.id === id) || null; }
function edgeById(id) { return state.graph.edges.find((e) => e.id === id) || null; }

/* -------------------------------------------------------------- rendering --- */
function renderGraph() {
  const svg = $("#canvas");
  const el = $("#edgeLayer"), nl = $("#nodeLayer");
  el.innerHTML = ""; nl.innerHTML = "";
  const ns = "http://www.w3.org/2000/svg";
  const g = state.graph;
  const tooBig = g.nodes.length > 8000;

  const nodeMap = new Map(g.nodes.map((n) => [n.id, n]));

  svg.setAttribute("viewBox", `0 0 ${size.w} ${size.h}`);

  if (tooBig) {
    // stats mode: no per-node rendering for huge graphs
    let msg = $(".statsmode-msg");
    if (!msg) {
      msg = document.createElement("div");
      msg.className = "statsmode-msg";
      $(".canvas-wrap").appendChild(msg);
    }
    msg.textContent = `Stats mode (${g.nodes.length} nodes) — use ANALYSIS / BENCHMARKS panels.`;
  } else {
    const old = $(".statsmode-msg");
    if (old) old.remove();
  }

  // edges -----------------------------------------------------------------
  for (const e of g.edges) {
    const a = nodeMap.get(e.from), b = nodeMap.get(e.to);
    if (!a || !b) continue;
    const p1 = [scale(a.x), scaleY(a.y)], p2 = [scale(b.x), scaleY(b.y)];
    const line = mkEl(ns, "line", {
      class: "edgeLine",
      x1: p1[0], y1: p1[1], x2: p2[0], y2: p2[1],
      "marker-end": g.directed ? "url(#arrow)" : "",
    });
    line.style.color = "#6e7681";
    el.appendChild(line);

    const hit = mkEl(ns, "line", {
      class: "edgeLine hit",
      x1: p1[0], y1: p1[1], x2: p2[0], y2: p2[1],
    });
    hit.dataset.id = e.id;
    hit.addEventListener("click", (ev) => { ev.stopPropagation(); selectEdge(e.id); });
    el.appendChild(hit);

    const cls = edgeClass(e.id, e);
    if (cls !== "normal") {
      line.classList.add(cls);
      if (cls === "failed") line.style.color = "var(--red)";
      if (cls === "path" || cls === "alt") line.style.color = cls === "path" ? "var(--green)" : "var(--purple)";
      if (cls === "critical") line.style.color = "var(--amber)";
      if (cls === "congested") line.style.color = "#f0883e";
    }
    if (e.id === state.selectedEdge) {
      line.classList.add("selected");
      line.style.color = "var(--accent)";
    }
    if (g.directed) line.setAttribute("marker-end", "url(#arrow)");

    // edge weight label (only if not too crowded)
    if (g.nodes.length <= 90) {
      const mx = (p1[0] + p2[0]) / 2, my = (p1[1] + p2[1]) / 2;
      const lab = mkEl(ns, "text", { class: "edgeLabel", x: mx, y: my - 3 });
      lab.textContent = fmtNum(e.weight);
      el.appendChild(lab);
    }
  }

  // nodes -----------------------------------------------------------------
  for (const n of g.nodes) {
    const cx = scale(n.x), cy = scaleY(n.y);
    const hit = mkEl(ns, "circle", {
      class: "nodeCircle hit", cx, cy, r: 24, "data-id": n.id,
    });
    nl.appendChild(hit);

    const c = mkEl(ns, "circle", {
      class: "nodeCircle normal", cx, cy, r: 13,
      "data-id": n.id,
    });
    nl.appendChild(c);

    // X over failed nodes
    if (n.failed) {
      c.classList.remove("normal");
      c.classList.add("failed");
      const xm = mkEl(ns, "line", {
        class: "nodeFailedX", x1: cx - 5, y1: cy - 5, x2: cx + 5, y2: cy + 5,
      });
      nl.appendChild(xm);
      const xm2 = mkEl(ns, "line", {
        class: "nodeFailedX", x1: cx + 5, y1: cy - 5, x2: cx - 5, y2: cy + 5,
      });
      nl.appendChild(xm2);
    }
    if (n.id === state.source) c.classList.add("source");
    if (n.id === state.target) c.classList.add("target");
    if (state.criticalNodes.has(n.id)) c.classList.add("artpoint");
    if (state.selectedNode === n.id) c.classList.add("nodePulse");

    if (g.nodes.length <= 220) {
      const lab = mkEl(ns, "text", { class: "nodeLabel", x: cx, y: cy + 4 });
      lab.textContent = n.id;
      nl.appendChild(lab);
    }
  }
  if (state.pendingEdge) {
    const n = nodeMap.get(state.pendingEdge);
    if (n) {
      const p = mkEl(ns, "circle", {
        cx: scale(n.x), cy: scaleY(n.y), r: 17, class: "nodePulse",
        fill: "none", stroke: "var(--accent)", "stroke-width": "2",
      });
      nl.appendChild(p);
    }
  }
  applyView();
}

function mkEl(ns, tag, attrs) {
  const el = document.createElementNS(ns, tag);
  for (const k in attrs) el.setAttribute(k, attrs[k]);
  return el;
}

function scale(x) { return (x / 1000) * size.w; }
function scaleY(y) { return (y / 800) * size.h; }
function invScale(px) { return (px / size.w) * 1000; }
function invScaleY(py) { return (py / size.h) * 800; }

function fmtNum(v) { return Math.round(+v * 100) / 100; }

function edgeClass(id, e) {
  e = e || edgeById(id);
  if (!e) return "normal";
  if (e.failed) return "failed";
  if (state.pathEdges.includes(id)) return "path";
  if (state.altEdges.includes(id)) return "alt";
  if (state.criticalEdges.has(id)) return "critical";
  if ((state.congestion.get(id) || 0) > 1) return "congested";
  return "normal";
}

function clearHighlights() {
  state.pathEdges = []; state.altEdges = []; state.pathNodes = [];
  state.criticalEdges.clear(); state.criticalNodes.clear();
}

/* ------------------------------------------------------------- mouse/tools --- */
function svgPoint(ev) {
  const svg = $("#canvas");
  const vp = $("#viewport");
  const pt = svg.createSVGPoint();
  pt.x = ev.clientX; pt.y = ev.clientY;
  const el = vp || svg;
  const ctm = el.getScreenCTM();
  if (ctm) { const p = pt.matrixTransform(ctm.inverse()); return p; }
  return pt;
}

// svg user unit -> screen css px scale factor
function svgCtmScale() {
  const ctm = $("#canvas").getScreenCTM();
  return ctm ? Math.hypot(ctm.a, ctm.b) : 1;
}

function applyView() {
  const vp = $("#viewport");
  if (vp) {
    vp.setAttribute("transform",
      `translate(${state.view.tx} ${state.view.ty}) scale(${state.view.zoom})`);
  }
  const chip = $("#zoom-chip");
  if (chip) chip.textContent = Math.round(state.view.zoom * 100) + "%";
}

function resetView() {
  state.view.zoom = 1; state.view.tx = 0; state.view.ty = 0;
  applyView();
}

function bindCanvasEvents() {
  const svg = $("#canvas");
  let drag = null;

  svg.addEventListener("mousedown", (ev) => {
    if (ev.button === 2) return; // context menu handles source/target

    const target = ev.target;
    const isNode = target.classList.contains("nodeCircle");
    const nodeId = target.dataset ? target.dataset.id : null;

    if (isNode && nodeId && (state.tool === "pan" || state.tool === "node")) {
      drag = { nodeId, moved: false };
      return;
    }
    if (isNode && nodeId && state.tool === "edge") {
      finishEdgePick(nodeId);
      return;
    }
    if (isNode && nodeId && state.tool === "fail") { toggleNodeFail(nodeId); return; }
    if (isNode && nodeId && state.tool === "delete") { deleteNode(nodeId); return; }

    // empty background: clear selection / place node / pan the view
    if (ev.target === svg) {
      clearSelection();
      if (state.tool === "node") addNodeAt(ev);
      else if (state.tool !== "edge") {
        drag = { pan: true, sx: ev.clientX, sy: ev.clientY, ox: state.view.tx, oy: state.view.ty };
        svg.classList.add("panning");
      }
    }
  });

  svg.addEventListener("mousemove", (ev) => {
    if (!drag) return;
    if (drag.pan) {
      const k = svgCtmScale();
      state.view.tx = drag.ox + (ev.clientX - drag.sx) / k;
      state.view.ty = drag.oy + (ev.clientY - drag.sy) / k;
      applyView();
      return;
    }
    const p = svgPoint(ev);
    drag.moved = true;
    const n = nodeById(drag.nodeId);
    if (n) {
      n.x = Math.max(0, Math.min(1000, invScale(p.x)));
      n.y = Math.max(0, Math.min(800, invScaleY(p.y)));
      renderGraph();
    }
  });

  svg.addEventListener("mouseup", (ev) => {
    if (drag && !drag.pan && drag.moved) {
      const n = nodeById(drag.nodeId);
      if (n) api({ cmd: "graph.moveNode", id: drag.nodeId, x: n.x, y: n.y }).then((r) => {
        if (!r.ok) toast(r.error, true);
      });
    }
    svg.classList.remove("panning");
    drag = null;
  });

  svg.addEventListener("wheel", (ev) => {
    ev.preventDefault();
    const p = svgPoint(ev);
    const factor = ev.deltaY < 0 ? 1.25 : 1 / 1.25;
    const z = clamp(state.view.zoom * factor, MIN_ZOOM, MAX_ZOOM);
    state.view.tx += (state.view.zoom - z) * p.x;
    state.view.ty += (state.view.zoom - z) * p.y;
    state.view.zoom = z;
    applyView();
  }, { passive: false });

  svg.addEventListener("dblclick", (ev) => {
    if (ev.target === svg) resetView();
  });

  $("#zoom-chip").onclick = resetView;

  svg.addEventListener("contextmenu", (ev) => {
    ev.preventDefault();
    const nodeId = ev.target.dataset ? ev.target.dataset.id : null;
    if (nodeId) {
      const n = nodeById(nodeId);
      if (n) {
        if (!state.source) state.source = n.id;
        else if (state.source === n.id) state.source = null;
        else if (!state.target) state.target = n.id;
        else if (state.target === n.id) state.target = null;
        else state.target = n.id;
        renderGraph();
        const panel = $("#panelContent");
        if (state.algorithmPanelActive?.()) state.algorithmPanelActive();
        else renderRoutingPanel();
      }
    }
  });

  // click on edge hit target handled in render; global click clears
  svg.addEventListener("click", (ev) => {
    if (ev.target === svg || (ev.target.classList && ev.target.classList.contains("nodeLabel"))) {
      // handled on mousedown for background
    }
  });
}

function clearSelection() {
  state.selectedNode = null;
  state.selectedEdge = null;
  $("#edgeDetail").classList.add("hidden");
  renderGraph();
}

async function addNodeAt(ev) {
  const p = svgPoint(ev);
  const id = prompt("Node ID:");
  if (!id || !id.trim()) return;
  const x = Math.round(invScale(p.x)), y = Math.round(invScaleY(p.y));
  const r = await api({ cmd: "graph.addNode", id: id.trim(), x, y });
  if (!r.ok) { toast(r.error, true); loadGraph(); return; }
  state.selectedNode = id.trim();
  await loadGraph();
  updateEditorSummary();
}

async function toggleNodeFail(id) {
  const n = nodeById(id);
  const r = await api({ cmd: "graph.setFailed", kind: "node", id, failed: !n.failed });
  if (!r.ok) toast(r.error, true);
  await loadGraph();
}

async function deleteNode(id) {
  const r = await api({ cmd: "graph.deleteNode", id });
  if (!r.ok) toast(r.error, true);
  await loadGraph();
}

function finishEdgePick(nodeId) {
  if (!state.pendingEdge) { state.pendingEdge = nodeId; renderGraph(); return; }
  if (state.pendingEdge === nodeId) { state.pendingEdge = null; renderGraph(); return; }
  const from = state.pendingEdge;
  state.pendingEdge = null;
  openEdgeCreate(from, nodeId);
  renderGraph();
}

/* ------------------------------------------------------------- edge popover --- */
function openEdgeCreate(from, to) {
  const d = $("#edgeDetail");
  d.classList.remove("hidden");
  $("#ed-title").textContent = `New edge ${from} → ${to}`;
  const body = $("#ed-body");
  body.innerHTML = `
    <div class="field"><label>Weight</label><input type="number" id="ec-weight" value="1" step="any"></div>
    <div class="row">
      <div class="field"><label>Latency</label><input type="number" id="ec-latency" value="1" step="any"></div>
      <div class="field"><label>Bandwidth</label><input type="number" id="ec-bandwidth" value="100" step="any"></div>
    </div>
    <div class="field"><label>Cost</label><input type="number" id="ec-cost" value="1" step="any"></div>
    <div class="actions">
      <button class="primary" id="ec-save">Add edge</button>
      <button id="ec-cancel">Cancel</button>
    </div>`;
  $("#ec-cancel").onclick = () => d.classList.add("hidden");
  $("#ec-save").onclick = async () => {
    const r = await api({
      cmd: "graph.addEdge", from, to,
      weight: +$("#ec-weight").value, latency: +$("#ec-latency").value,
      bandwidth: +$("#ec-bandwidth").value, cost: +$("#ec-cost").value,
      directed: state.graph.directed,
    });
    if (!r.ok) toast(r.error, true);
    else { toast("edge added"); d.classList.add("hidden"); }
    await loadGraph();
    updateEditorSummary();
  };
}

function selectEdge(id) {
  const e = edgeById(id);
  if (!e) return;
  state.selectedEdge = id;
  state.selectedNode = null;
  const d = $("#edgeDetail");
  d.classList.remove("hidden");
  $("#ed-title").textContent = `Edge ${e.from} → ${e.to}  #${e.id}`;
  const body = $("#ed-body");
  body.innerHTML = `
    <div class="kpis" style="margin-bottom:8px">
      <span class="kpi">w <b>${fmtNum(e.weight)}</b></span>
      <span class="kpi">lat <b>${fmtNum(e.latency)}</b></span>
      <span class="kpi">bw <b>${fmtNum(e.bandwidth)}</b></span>
      <span class="kpi">cost <b>${fmtNum(e.cost)}</b></span>
      <span class="kpi">status <b class="${e.failed ? "err" : "ok"}">${e.failed ? "FAILED" : "active"}</b></span>
    </div>
    <div class="row">
      <div class="field"><label>Weight</label><input type="number" id="ed-w" value="${e.weight}" step="any"></div>
      <div class="field"><label>Latency</label><input type="number" id="ed-lat" value="${e.latency}" step="any"></div>
    </div>
    <div class="row">
      <div class="field"><label>Bandwidth</label><input type="number" id="ed-bw" value="${e.bandwidth}" step="any"></div>
      <div class="field"><label>Cost</label><input type="number" id="ed-co" value="${e.cost}" step="any"></div>
    </div>
    <div class="actions">
      <button class="primary" id="ed-save">Update</button>
      ${e.failed ? `<button id="ed-enable">Enable</button>` : `<button id="ed-disable">Disable</button>`}
      <button class="danger" id="ed-del">Delete</button>
    </div>`;

  $("#ed-save").onclick = async () => {
    const r = await api({
      cmd: "graph.updateEdge", edgeId: id,
      weight: +$("#ed-w").value, latency: +$("#ed-lat").value,
      bandwidth: +$("#ed-bw").value, cost: +$("#ed-co").value,
    });
    if (!r.ok) toast(r.error, true); else toast("edge updated");
    await loadGraph();
  };
  const toggleBtn = $("#ed-disable") || $("#ed-enable");
  if (toggleBtn) toggleBtn.onclick = async () => {
    const r = await api({ cmd: "graph.setFailed", kind: "edge", edgeId: id, failed: !e.failed });
    if (!r.ok) toast(r.error, true);
    await loadGraph();
  };
  $("#ed-del").onclick = async () => {
    const r = await api({ cmd: "graph.deleteEdge", edgeId: id });
    if (!r.ok) toast(r.error, true);
    d.classList.add("hidden");
    await loadGraph();
  };
  renderGraph();
}
$("#ed-close").onclick = () => $("#edgeDetail").classList.add("hidden");

/* ------------------------------------------------------------ editor panel --- */
function updateEditorSummary() {
  const s = state.graph.summary;
  const src = $(".engine-editor-summary");
  if (src) src.innerHTML = `Nodes ${s.nodes}, Edges ${s.edges}, Active nodes ${s.activeNodes}, Active edges ${s.activeEdges}.`;
}

function renderEditorPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>GRAPH EDITOR</h2>
    <div class="panelBody">
      <div class="field"><label>Add node</label>
        <div class="row">
          <input type="text" id="mn-id" placeholder="Node ID (e.g. A)">
          <button id="mn-add">Add</button>
        </div>
      </div>
      <div class="field"><label>Add edge (form)</label>
        <div class="row">
          <input type="text" id="me-from" placeholder="Source">
          <input type="text" id="me-to" placeholder="Target">
        </div>
        <div class="row">
          <div class="field"><label>Weight</label><input type="number" id="me-w" value="1" step="any"></div>
          <div class="field"><label>Latency</label><input type="number" id="me-lat" value="1" step="any"></div>
        </div>
        <div class="row">
          <div class="field"><label>Bandwidth</label><input type="number" id="me-bw" value="100" step="any"></div>
          <div class="field"><label>Cost</label><input type="number" id="me-co" value="1" step="any"></div>
        </div>
        <button class="primary" id="me-add" style="width:100%">Add edge</button>
      </div>
      <div class="result"><h4>Tips</h4>
        <div class="kode">Drag nodes to move them.<br>
        Right-click a node to set source / target for routing.<br>
        Use the ● Node / → Edge / ✖ Fail / ✕ Delete tools above the canvas.<br>
        Click any edge to open its edit panel.</div>
      </div>
      <div class="engine-editor-summary"></div>
    </div>`;

  $("#mn-add").onclick = async () => {
    const id = $("#mn-id").value.trim();
    if (!id) return;
    const r = await api({ cmd: "graph.addNode", id });
    if (!r.ok) toast(r.error, true);
    state.selectedNode = id;
    await loadGraph();
    updateEditorSummary();
  };
  $("#me-add").onclick = async () => {
    const r = await api({
      cmd: "graph.addEdge",
      from: $("#me-from").value.trim(), to: $("#me-to").value.trim(),
      weight: +$("#me-w").value, latency: +$("#me-lat").value,
      bandwidth: +$("#me-bw").value, cost: +$("#me-co").value,
      directed: state.graph.directed,
    });
    if (!r.ok) toast(r.error, true); else toast("edge added");
    await loadGraph();
    updateEditorSummary();
  };
  updateEditorSummary();
}

/* ------------------------------------------------------------ input modes --- */
function renderInputPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>INPUT MODES</h2>
    <div class="panelBody">

      <div class="field"><label>Text mode — paste graph</label>
        <textarea id="it-text" spellcheck="false">NODES
A
B
C
D
E

EDGES
A B 4
A C 2
B C 1
B D 5
C D 8
C E 10
D E 2</textarea>
        <div class="actions" style="margin-top:6px">
          <button class="primary" id="it-load">Import text</button>
        </div>
        <div class="kode" style="margin-top:6px">Format: NODES / EDGES / DIRECTED. Edge = <b>from to weight [latency] [bandwidth] [cost]</b>.</div>
      </div>

      <hr style="border:none;border-top:1px solid var(--border);margin:14px 0">

      <div class="field"><label>Random generator</label>
        <div class="row">
          <div class="field"><label>Nodes</label><input type="number" id="ir-n" value="40"></div>
          <div class="field"><label>Edges</label><input type="number" id="ir-m" value="90"></div>
        </div>
        <div class="row">
          <div class="field"><label>Weight min</label><input type="number" id="ir-wmin" value="1"></div>
          <div class="field"><label>Weight max</label><input type="number" id="ir-wmax" value="100"></div>
        </div>
        <div class="field"><label>Seed</label><input type="number" id="ir-seed" value="12345"></div>
        <div class="row">
          <div class="field"><label>Directed
            <input type="checkbox" id="ir-dir" style="width:auto;vertical-align:middle"></label></div>
          <div class="field"><label>Connected
            <input type="checkbox" id="ir-conn" checked style="width:auto;vertical-align:middle"></label></div>
        </div>
        <button class="primary" id="ir-go" style="width:100%">Generate</button>
      </div>

      <hr style="border:none;border-top:1px solid var(--border);margin:14px 0">

      <div class="field"><label>Presets</label>
        <div class="seg" id="ir-presets">
          <button data-p="tiny">Tiny</button>
          <button data-p="weighted">Weighted</button>
          <button data-p="disconnected">Disconnected</button>
          <button data-p="bridges">Bridges</button>
          <button data-p="articulation">Articulation</button>
          <button data-p="dense">Dense</button>
          <button data-p="sparse">Sparse</button>
          <button data-p="stress">Stress 200</button>
        </div>
      </div>
    </div>`;

  $("#it-load").onclick = async () => {
    const r = await api({ cmd: "graph.loadText", text: $("#it-text").value });
    if (!r.ok) toast(r.error, true);
    else toast("graph imported");
    clearHighlights(); resetView(); await loadGraph();
  };
  $("#ir-go").onclick = async () => {
    const r = await api({
      cmd: "graph.random",
      nodes: +$("#ir-n").value, edges: +$("#ir-m").value,
      wmin: +$("#ir-wmin").value, wmax: +$("#ir-wmax").value,
      seed: +$("#ir-seed").value,
      directed: $("#ir-dir").checked, connected: $("#ir-conn").checked,
    });
    if (!r.ok) toast(r.error, true);
    else toast("random graph generated");
    clearHighlights(); resetView(); await loadGraph();
  };
  $$("#ir-presets button").forEach((b) => {
    b.onclick = async () => {
      const r = await api({ cmd: "graph.preset", name: b.dataset.p });
      if (!r.ok) toast(r.error, true);
      else toast("preset loaded: " + b.dataset.p);
      clearHighlights(); resetView(); await loadGraph();
    };
  });
}

/* ------------------------------------------------------------- algorithms --- */
const METRICS = [
  ["weight", "Shortest distance (weight)"],
  ["latency", "Lowest latency"],
  ["cost", "Lowest cost"],
  ["bandwidth", "Highest bandwidth"],
  ["custom", "Custom score"],
];

function renderRoutingPanel() {
  state.algorithmPanelActive = renderRoutingPanel;
  const p = $("#panelContent");
  const src = state.source || "", tgt = state.target || "";
  p.innerHTML = `
    <h2>ALGORITHMS <small>route + compare</small></h2>
    <div class="panelBody">
      <div class="field"><label>Source</label><input type="text" id="rt-src" value="${esc(src)}" placeholder="node id"></div>
      <div class="field"><label>Target</label><input type="text" id="rt-tgt" value="${esc(tgt)}" placeholder="node id"></div>
      <div class="field"><label>Metric</label>
        <div class="seg" id="rt-metric">
          ${METRICS.map(([m, t], i) => `<button data-m="${m}" class="${m === "weight" ? "active" : ""}" title="${t}">${t}</button>`).join("")}
        </div>
      </div>
      <div class="field" id="rt-custom" style="display:none"><label>Custom score = w1·latency + w2·cost + w3·congestion</label>
        <div class="row">
          <div class="field"><label>w1</label><input type="number" id="rt-w1" value="1" step=".1"></div>
          <div class="field"><label>w2</label><input type="number" id="rt-w2" value="1" step=".1"></div>
          <div class="field"><label>w3</label><input type="number" id="rt-w3" value="1" step=".1"></div>
        </div>
      </div>
      <div class="actions">
        <button class="primary" data-algo="dijkstra">Dijkstra</button>
        <button data-algo="astar">A*</button>
        <button data-algo="bellman">Bellman-Ford</button>
        <button data-algo="bandwidth">Max-BW</button>
      </div>
      <div class="actions" style="margin-top:6px">
        <button data-algo="ksp">K Shortest Paths</button>
        <button data-algo="compare">Compare 3</button>
      </div>
      <div class="result"><h4>Data structures</h4>
        <div class="kode">Dijkstra: priority queue · adjacency list · distance array · parent array<br>
        A*: open set (heap) · g/f arrays · heuristic = euclidean distance<br>
        Bellman-Ford: edge list · distance array · V−1 relaxation passes<br>
        Yen (KSP): candidate heap · root/spur prefix store<br>
        Max-BW: max-heap min-bottleneck search</div>
      </div>
      <div id="rt-result"></div>
    </div>`;

  let metric = "weight";
  $$("#rt-metric button").forEach((b) => b.onclick = () => {
    metric = b.dataset.m;
    $$("#rt-metric button").forEach((x) => x.classList.remove("active"));
    b.classList.add("active");
    $("#rt-custom").style.display = metric === "custom" ? "" : "none";
    renderDsComplexity(metric);
  });
  renderDsComplexity(metric);

  const getMetricArgs = () => {
    const m = metric;
    if (m === "bandwidth") return { metric: "bandwidth" };
    return { metric: m, w1: +$("#rt-w1")?.value || 1, w2: +$("#rt-w2")?.value || 1, w3: +$("#rt-w3")?.value || 1 };
  };
  const sources = () => ($("#rt-src").value.trim() || state.source || "");
  const targets = () => ($("#rt-tgt").value.trim() || state.target || "");

  $$("#panelContent button[data-algo]").forEach((b) => b.onclick = async () => {
    const src = sources(), tgt = targets();
    if (!src || !tgt) { toast("set source and target", true); return; }
    const algo = b.dataset.algo;
    if (algo === "ksp") return runKsp(src, tgt);
    if (algo === "compare") return runCompare(src, tgt);
    if (algo === "bellman") return runBellman(src, tgt);
    if (algo === "bandwidth") return runRoute(algo, src, tgt, { metric: "bandwidth" });
    return runRoute(algo, src, tgt, getMetricArgs());
  });
}

async function runBellman(src, tgt) {
  const r = await api({ cmd: "alg.bellmanFord", source: src, target: tgt, metric: "weight" });
  const box = $("#rt-result");
  if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
  clearHighlights();
  let html = `<div class="result"><h4>Bellman-Ford</h4>`;
  if (r.negCycle) {
    html += `<span class="err">⚠ Negative cycle detected:</span>
      <div class="kode">${esc((r.cycle || []).join(" → "))}</div>`;
  } else if (r.found) {
    html += `<div class="path">${esc(r.nodes.join(" → "))}</div>
      <div class="kpis">
        <span class="kpi">cost <b>${fmtNum(r.cost)}</b></span>
        <span class="kpi">edges relaxed <b>${r.edgesRelaxed}</b></span>
        <span class="kpi">time <b>${fmtNum(r.timeMs)} ms</b></span>
      </div>`;
  } else {
    html += `<span class="err">No route found.</span>`;
  }
  html += `</div>`;
  box.innerHTML = html;
}

function renderDsComplexity(metric) {
  const p = $("#panelContent");
  let old = $("#dc-complexity");
  if (old) old.remove();
  const data = {
    weight:   ["Dijkstra", "O((V+E) log V)", "O(V + E)"],
    latency:  ["Dijkstra (latency)", "O((V+E) log V)", "O(V + E)"],
    cost:     ["Dijkstra (cost)", "O((V+E) log V)", "O(V + E)"],
    bandwidth:["Max-min bottleneck (best bandwidth)", "O((V+E) log V)", "O(V + E)"],
    custom:   ["Dijkstra (custom score)", "O((V+E) log V)", "O(V + E)"],
  };
  const d = data[metric] || data.weight;
  const div = document.createElement("div");
  div.id = "dc-complexity";
  div.className = "result";
  div.innerHTML = `<h4>Complexity &amp; structures</h4>
    <div class="kode">${esc(d[0])}<br>Time: <b>${esc(d[1])}</b><br>Space: <b>${esc(d[2])}</b></div>`;
  p.appendChild(div);
}

async function runRoute(algo, src, tgt, args) {
  const cmd = algo === "bandwidth" ? "alg.maxBandwidth" : algo === "astar" ? "alg.astar" : "alg.dijkstra";
  const r = await api({ cmd, source: src, target: tgt, ...args, steps: false });
  const box = $("#rt-result");
  if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
  if (r.negCycle) {
    box.innerHTML = `<div class="result"><h4>Bellman-Ford</h4><span class="err">⚠ Negative cycle detected:</span>
      <div class="kode">${esc((r.cycle || []).join(" → "))}</div></div>`;
    return;
  }
  state.pathEdges = r.edges || [];
  state.pathNodes = r.nodes || [];
  renderGraph();
  let html = `<div class="result"><h4>${esc(r.algo || algo)} · metric=${esc(r.metric)}</h4>`;
  html += r.found
    ? `<div class="path">${esc((r.nodes || []).join(" → "))}</div>
       <div class="kpis">
         <span class="kpi">cost <b>${fmtNum(r.cost)}</b></span>
         <span class="kpi">nodes visited <b>${r.nodesVisited}</b></span>
         <span class="kpi">edges relaxed <b>${r.edgesRelaxed}</b></span>
         <span class="kpi">time <b>${fmtNum(r.timeMs)} ms</b></span>
       </div>`
    : `<span class="err">No route found.</span>`;
  html += `</div>`;
  box.innerHTML = html;
}

async function runKsp(src, tgt) {
  const k = prompt("How many paths? (k)", "5") || "5";
  const r = await api({ cmd: "alg.ksp", source: src, target: tgt, metric: "weight", k: +k });
  const box = $("#rt-result");
  if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
  state.altEdges = [];
  let html = `<div class="result"><h4>K-shortest paths (${r.kReturned} returned, metric=weight)</h4>
    <table class="rows"><tr><th>#</th><th>Path</th><th>Cost</th><th>Edges</th></tr>`;
  r.paths.forEach((pt) => {
    html += `<tr><td class="num">${pt.rank}</td><td class="kode">${esc(pt.nodes.join(" → "))}</td>
             <td class="num">${fmtNum(pt.cost)}</td><td class="num">${pt.edgesCount}</td></tr>`;
    if (pt.rank > 1) state.altEdges.push(...pt.edges);
    if (pt.rank === 1) state.pathEdges = pt.edges;
  });
  html += `</table><div class="kode">Green = shortest; purple dashed = alternatives.</div></div>`;
  box.innerHTML = html;
  renderGraph();
}

async function runCompare(src, tgt) {
  const r = await api({ cmd: "bench.compare", source: src, target: tgt, metric: "weight" });
  const box = $("#rt-result");
  if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
  let html = `<div class="result"><h4>Algorithm comparison · ${esc(r.metric)}</h4>
    <table class="rows"><tr><th>Algorithm</th><th>Time</th><th>Nodes</th><th>Relax</th><th>Cost</th></tr>`;
  r.table.forEach((row) => {
    html += `<tr><td>${esc(row.algo)}</td><td class="num">${fmtNum(row.timeMs)} ms</td>
             <td class="num">${row.nodesVisited}</td><td class="num">${row.edgeRelaxations}</td>
             <td class="num">${row.cost === "no route" ? "—" : fmtNum(row.cost)}</td></tr>`;
  });
  html += `</table><div class="kode">${esc(r.insight || "")}</div></div>`;
  box.innerHTML = html;
}

/* ----------------------------------------------------------- connectivity --- */
function renderConnectivityPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  const src = state.source || "";
  p.innerHTML = `
    <h2>CONNECTIVITY</h2>
    <div class="panelBody">
      <div class="field"><label>Traversal source</label><input type="text" id="co-src" value="${esc(src)}" placeholder="node id"></div>
      <div class="actions">
        <button data-t="bfs">BFS</button>
        <button data-t="dfs">DFS</button>
        <button data-t="cc">Connected components</button>
        <button data-t="scc">SCC (directed)</button>
        <button data-t="dsu">Union-Find panel</button>
      </div>
      <div id="co-result"></div>
    </div>`;

  $$("#panelContent button[data-t]").forEach((b) => b.onclick = async () => {
    const t = b.dataset.t;
    const box = $("#co-result");
    if (t === "bfs" || t === "dfs") {
      const s = $("#co-src").value.trim() || state.source;
      if (!s) { toast("set a traversal source", true); return; }
      const r = await api({ cmd: t === "bfs" ? "alg.bfs" : "alg.dfs", source: s });
      if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
      box.innerHTML = `<div class="result"><h4>${r.algo} order</h4>
        <div class="kode">${esc(r.order.join(" → "))}</div>
        <div class="kpis"><span class="kpi">visited <b>${r.nodesVisited}</b></span>
        <span class="kpi">relaxed <b>${r.edgesRelaxed}</b></span>
        <span class="kpi">time <b>${fmtNum(r.timeMs)} ms</b></span></div></div>`;
    } else if (t === "cc") {
      const r = await api({ cmd: "alg.components" });
      box.innerHTML = renderComponents("Connected components", r.components, r.count);
    } else if (t === "scc") {
      const r = await api({ cmd: "alg.scc" });
      box.innerHTML = renderComponents("Strongly connected components", r.components, r.count);
    } else if (t === "dsu") {
      const r = await api({ cmd: "alg.dsu" });
      let html = `<div class="result"><h4>Disjoint Set Union</h4>
        <div class="kode">${esc(r.note || "")}</div>
        <div class="kpis"><span class="kpi">groups <b>${r.groupCount}</b></span>
        <span class="kpi">unions <b>${r.unionsPerformed}</b></span>
        <span class="kpi">max rank <b>${r.maxUnionRank}</b></span></div>`;
      r.groups.forEach((gr) => {
        html += `<div class="kode" style="margin-top:6px">root <b>${esc(gr.root)}</b> (${gr.size}): ${esc(gr.members.join(", "))}</div>`;
      });
      html += `</div>`;
      box.innerHTML = html;
    }
  });
}

function renderComponents(title, list, count) {
  let html = `<div class="result"><h4>${esc(title)}</h4><div class="kode">count = <b>${count}</b></div>`;
  list.forEach((c, i) => {
    html += `<div class="kode" style="margin-top:5px"><b>Component ${i + 1}</b> (${c.order}): ${esc(c.nodes.join(", "))}</div>`;
  });
  html += `</div>`;
  return html;
}

/* ------------------------------------------------------------------ MST --- */
function renderMstPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>MINIMUM SPANNING TREE</h2>
    <div class="panelBody">
      <div class="result"><h4>Data structures</h4>
        <div class="kode">Kruskal: edge list sorted by weight · Disjoint Set Union (path compression + union by rank)<br>
        Prim: adjacency list · binary min-heap · key array · parent array</div></div>
      <div class="result"><h4>Complexity</h4>
        <div class="kode">Kruskal: Time O(E log E), Space O(V + E)<br>
        Prim: Time O((V+E) log V), Space O(V + E)</div></div>
      <div class="actions">
        <button class="primary" data-a="kruskal">Run Kruskal</button>
        <button data-a="prim">Run Prim</button>
        <button data-a="both">Both + compare</button>
      </div>
      <div id="mst-result"></div>
    </div>`;

  $$("#panelContent button[data-a]").forEach((b) => b.onclick = async () => {
    const a = b.dataset.a;
    const box = $("#mst-result");
    const run = async (algo) => {
      const r = await api({ cmd: "alg.mst", algo });
      return r;
    };
    if (a === "kruskal" || a === "prim") {
      const r = await run(a);
      box.innerHTML = renderMstResult(r);
      showMstEdges(r);
    } else {
      const [k, pr] = await Promise.all([run("kruskal"), run("prim")]);
      box.innerHTML =
        `<div class="result"><h4>Prim vs Kruskal</h4>
         <table class="rows"><tr><th>Algo</th><th>Total weight</th><th>Edges</th><th>Time</th></tr>
         <tr><td>Kruskal</td><td class="num">${fmtNum(k.totalWeight)}</td><td class="num">${k.edgeCount}</td><td class="num">${fmtNum(k.timeMs)} ms</td></tr>
         <tr><td>Prim</td><td class="num">${fmtNum(pr.totalWeight)}</td><td class="num">${pr.edgeCount}</td><td class="num">${fmtNum(pr.timeMs)} ms</td></tr></table>
         <div class="kode">${Math.abs(k.totalWeight - pr.totalWeight) < 1e-9 ? "✓ weights agree (graph connected)" : "⚠ weights differ (likely disconnected)"}</div></div>`;
      showMstEdges(k);
    }
  });
}

function renderMstResult(r) {
  let html = `<div class="result"><h4>${esc(r.algo)}</h4>
    <div class="kpis">
      <span class="kpi">total weight <b>${fmtNum(r.totalWeight)}</b></span>
      <span class="kpi">edges <b>${r.edgeCount}</b></span>
      <span class="kpi">considered <b>${r.considered}</b></span>
      <span class="kpi">time <b>${fmtNum(r.timeMs)} ms</b></span>
      <span class="kpi">connected <b>${r.connected ? "yes" : "no"}</b></span>
    </div>`;
  r.edges.forEach((e) => {
    html += `<div class="kode" style="margin-top:4px">${esc(e.from)} — ${esc(e.to)} (${fmtNum(e.weight)})</div>`;
  });
  html += `</div>`;
  return html;
}

function showMstEdges(r) {
  clearHighlights();
  // reconstruct edge ids indirectly: match from/to on the graph
  r.edges.forEach((e) => {
    const match = state.graph.edges.find(
      (ge) => ge.from === e.from && ge.to === e.to && Math.abs(ge.weight - e.weight) < 1e-9);
    if (match) state.pathEdges.push(match.id);
  });
  renderGraph();
}

/* ------------------------------------------------------------- failures --- */
function renderFailuresPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>NETWORK FAILURE SIMULATION</h2>
    <div class="panelBody">
      <div class="field"><label>Number of failures</label><input type="number" id="fs-count" value="5"></div>
      <div class="field"><label>Failure type</label>
        <select id="fs-type">
          <option value="edges">Random edges</option>
          <option value="nodes">Random nodes</option>
          <option value="topDegree">Highest-degree nodes</option>
          <option value="criticalEdges">Random critical edges (bridges)</option>
          <option value="criticalNodes">Random critical nodes (articulation pts)</option>
        </select>
      </div>
      <div class="field"><label>Seed</label><input type="number" id="fs-seed" value="99"></div>
      <button class="primary" id="fs-go" style="width:100%">Run simulation</button>
      <div class="result" style="margin-top:8px"><h4>Manual failure</h4>
        <div class="kode">Use the ✖ Fail tool on canvas, right-click a node, or click an edge and toggle Disable.</div>
      </div>
      <div id="fs-result"></div>
    </div>`;

  $("#fs-go").onclick = async () => {
    const r = await api({
      cmd: "sim.failure", type: $("#fs-type").value,
      count: +$("#fs-count").value, seed: +$("#fs-seed").value,
    });
    const box = $("#fs-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    box.innerHTML = `<div class="result"><h4>${esc(r.type)} · ${r.count} failures</h4>
      <div class="kpis">
        <span class="kpi">components before <b>${r.beforeComponents}</b></span>
        <span class="kpi">components after <b>${r.afterComponents}</b></span>
        <span class="kpi">routes affected <b>${r.routesAffected}</b></span>
        <span class="kpi">recovered <b>${r.routesRecovered}</b></span>
        <span class="kpi">lost <b>${r.routesLost}</b></span>
      </div>
      <div class="kode" style="margin-top:6px">${esc(r.note || "")}</div>
      <div class="kode" style="margin-top:8px">${r.failures.map((f) => f.kind === "edge"
        ? `✖ edge ${esc(f.from)}→${esc(f.to)}` : `✖ node ${esc(f.id)}`).join(", ")}</div>
      </div>`;
    await loadGraph();
  };
}

/* --------------------------------------------------------------- reroute --- */
function renderReroutePanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>DYNAMIC REROUTING <small>on edge failure</small></h2>
    <div class="panelBody">
      <div class="field"><label>Source</label><input type="text" id="rr-src" value="${esc(state.source || "")}"></div>
      <div class="field"><label>Target</label><input type="text" id="rr-tgt" value="${esc(state.target || "")}"></div>
      <div class="field"><label>Edge to fail (from → to)</label>
        <div class="row"><input type="text" id="rr-f0" placeholder="from"><input type="text" id="rr-f1" placeholder="to"></div>
      </div>
      <div class="row">
        <div class="field"><label>Metric</label>
          <select id="rr-metric"><option>weight</option><option>latency</option><option>cost</option></select>
        </div>
      </div>
      <button class="primary" id="rr-go" style="width:100%">Simulate failure + reroute</button>
      <div id="rr-result"></div>
    </div>`;

  $("#rr-go").onclick = async () => {
    const src = $("#rr-src").value.trim(), tgt = $("#rr-tgt").value.trim();
    const f0 = $("#rr-f0").value.trim(), f1 = $("#rr-f1").value.trim();
    if (!src || !tgt || !f0 || !f1) { toast("fill source, target and the failed edge", true); return; }
    const r = await api({
      cmd: "sim.reroute", source: src, target: tgt, metric: $("#rr-metric").value,
      failures: [{ kind: "edge", from: f0, to: f1 }],
    });
    const box = $("#rr-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    clearHighlights();
    let html = `<div class="result"><h4>Reroute ${r.invalidated ? "INVALIDATED" : "OK"}</h4>`;
    if (r.invalidated) {
      html += `<div class="kode">old route: <span class="path">${esc(r.oldPath.join(" → "))}</span></div>
        <div class="kode err">failure: ${esc(r.reason || "")}</div>`;
      if (r.newPath.length) {
        html += `<div class="kode" style="margin-top:4px">new route: <span class="ok">${esc(r.newPath.join(" → "))}</span></div>
          <div class="kpis">
            <span class="kpi">old cost <b>${fmtNum(r.oldCost)}</b></span>
            <span class="kpi">new cost <b>${fmtNum(r.newCost)}</b></span>
            <span class="kpi">additional <b>${fmtNum(r.additionalCost)}</b></span>
            <span class="kpi">reroute time <b>${fmtNum(r.reroutingTimeMs)} ms</b></span>
          </div>
          <div class="kode">full recompute ${fmtNum(r.fullRecomputeMs)} ms · optimized (A* + stale heuristic) ${typeof r.optimizedMs === "number" ? fmtNum(r.optimizedMs) + " ms" : esc(r.optimizedMs)}</div>`;
        // highlight new path
        const moved = findEdgeIdsForPath(r.newPath);
        state.pathEdges = moved.idList; state.pathNodes = r.newPath;
        renderGraph();
      } else {
        html += `<div class="kode err">No alternative route exists.</div>`;
      }
    } else {
      html += `<div class="kode">${esc(r.message || "")}</div>`;
    }
    html += `</div>`;
    box.innerHTML = html;
  };
}

// find edge ids between consecutive node ids in a path
function findEdgeIdsForPath(nodeIds) {
  const ids = [];
  for (let i = 0; i + 1 < nodeIds.length; i++) {
    const e = state.graph.edges.find((x) =>
      (x.from === nodeIds[i] && x.to === nodeIds[i + 1]) ||
      (!state.graph.directed && x.from === nodeIds[i + 1] && x.to === nodeIds[i]));
    if (e) ids.push(e.id);
  }
  return { idList: ids };
}

/* ----------------------------------------------------------- simulation --- */
function renderSimulationPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>TRAFFIC SIMULATION <small>why shortest path is not enough</small></h2>
    <div class="panelBody">
      <div class="field"><label>Requests (source, target, packets per line)</label>
        <textarea id="sm-reqs" spellcheck="false">A F 1000
B E 900
C G 700</textarea>
      </div>
      <div class="field"><label>Metric for 'shortest' routing</label>
        <select id="sm-metric"><option value="weight">weight</option><option value="latency">latency</option><option value="cost">cost</option></select>
      </div>
      <button class="primary" id="sm-go" style="width:100%">Run traffic simulation</button>
      <div id="sm-result"></div>
    </div>`;

  $("#sm-go").onclick = async () => {
    const lines = $("#sm-reqs").value.split("\n").map((l) => l.trim()).filter(Boolean);
    const requests = lines.map((l) => {
      const t = l.split(/\s+/);
      return { source: t[0], target: t[1], packets: +(t[2] || 100) };
    });
    if (!requests.length) { toast("no requests", true); return; }
    const r = await api({ cmd: "sim.traffic", metric: $("#sm-metric").value, requests });
    const box = $("#sm-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    state.congestion = new Map();
    r.shortestPath.congestedEdges.forEach((c) => {
      state.graph.edges.forEach((e) => { if (e.from === c.from && e.to === c.to) state.congestion.set(e.id, c.overloadT); });
    });
    renderGraph();

    let html = `<div class="result"><h4>Shortest-path-first</h4>
      <div class="kpis">
        <span class="kpi">delivered <b>${r.shortestPath.delivered}</b></span>
        <span class="kpi">failed <b>${r.shortestPath.failed}</b></span>
        <span class="kpi">congested edges <b>${r.shortestPath.congested}</b></span>
        <span class="kpi">max congestion <b>${fmtNum(r.shortestPath.maxCongestion)}×</b></span>
      </div>`;
    r.shortestPath.requests.forEach((q) => {
      html += `<div class="kode" style="margin-top:4px">${esc(q.source)}→${esc(q.target)}: ${q.packets} pkts · ${esc(q.nodes.join(" → "))}</div>`;
    });
    html += `</div>`;
    html += `<div class="result" style="border-color:var(--green)"><h4>Congestion-aware</h4>
      <div class="kpis">
        <span class="kpi">delivered <b>${r.congestionAware.delivered}</b></span>
        <span class="kpi">failed <b>${r.congestionAware.failed}</b></span>
        <span class="kpi">congested edges <b>${r.congestionAware.congested}</b></span>
        <span class="kpi">max congestion <b>${fmtNum(r.congestionAware.maxCongestion)}×</b></span>
      </div></div>`;
    html += `<div class="result"><div class="kode">${esc(r.insight || "")}</div></div>`;
    box.innerHTML = html;
  };
}

/* -------------------------------------------------------------- analysis --- */
function renderAnalysisPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>NETWORK ROBUSTNESS</h2>
    <div class="panelBody">
      <div class="result"><h4>Tarjan (bridges + articulation points)</h4>
        <div class="kode">adjacency list · discovery array · low-link array · parent array.<br>
        Time O(V + E) · Space O(V + E)</div></div>
      <button class="primary" id="an-run" style="width:100%">Run robustness analysis</button>
      <div id="an-result"></div>
    </div>`;

  $("#an-run").onclick = async () => {
    const r = await api({ cmd: "analysis.robustness" });
    const box = $("#an-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    state.criticalEdges = new Set();
    state.criticalNodes = new Set();
    r.criticalEdges.forEach((c) => state.graph.edges.forEach((e) => { if (e.from === c.from && e.to === c.to) state.criticalEdges.add(e.id); }));
    r.criticalNodes.forEach((c) => state.criticalNodes.add(c.node));
    renderGraph();

    let html = `<div class="result"><h4>Metrics</h4>
      <table class="rows">
        <tr><td>Connected components</td><td class="num">${r.components}</td></tr>
        <tr><td>Bridges</td><td class="num">${r.bridges}</td></tr>
        <tr><td>Articulation points</td><td class="num">${r.articulationPoints}</td></tr>
        <tr><td>Average degree</td><td class="num">${fmtNum(r.avgDegree)}</td></tr>
        <tr><td>Maximum degree</td><td class="num">${r.maxDegree}</td></tr>
        <tr><td>Graph density</td><td class="num">${fmtNum(r.density)}</td></tr>
        <tr><td>Reachability (sampled)</td><td class="num">${fmtNum(r.reachability)}</td></tr>
        <tr><td>Path redundancy (avg KSP)</td><td class="num">${fmtNum(r.pathRedundancy)}</td></tr>
      </table></div>`;

    if (r.criticalEdges.length) {
      html += `<div class="result"><h4>Critical edges (amber dashed)</h4>`;
      r.criticalEdges.forEach((c) => { html += `<div class="kode">${esc(c.from)} — ${esc(c.to)}</div>`; });
      html += `</div>`;
    }
    if (r.criticalNodes.length) {
      html += `<div class="result"><h4>Critical nodes (amber)</h4>`;
      r.criticalNodes.forEach((c) => { html += `<div class="kode">${esc(c.node)}</div>`; });
      html += `</div>`;
    }
    box.innerHTML = html;
  };
}

/* ------------------------------------------------------------ benchmarks --- */
function renderBenchPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>BENCHMARKS &amp; STRESS TESTS</h2>
    <div class="panelBody">
      <div class="field"><label>Compare Dijkstra vs A* vs Bellman-Ford (current graph)</label>
        <div class="row">
          <input type="text" id="bn-src" placeholder="source" value="${esc(state.source || "")}">
          <input type="text" id="bn-tgt" placeholder="target" value="${esc(state.target || "")}">
        </div>
        <button id="bn-compare" style="width:100%">Compare</button>
      </div>

      <hr style="border:none;border-top:1px solid var(--border);margin:12px 0">

      <div class="field"><label>Stress test (generates a throwaway graph)</label>
        <div class="row">
          <div class="field"><label>Nodes</label><input type="number" id="bn-n" value="10000"></div>
          <div class="field"><label>Edges (multiplier if blank)</label><input type="number" id="bn-m" value="40000"></div>
        </div>
        <div class="field"><label>Seed</label><input type="number" id="bn-seed" value="2024"></div>
        <button class="primary" id="bn-stress" style="width:100%">Run stress benchmark</button>
      </div>

      <hr style="border:none;border-top:1px solid var(--border);margin:12px 0">

      <div class="field"><label>Dynamic update benchmark (edge on current route fails)</label>
        <button id="bn-dyn" style="width:100%">Full recompute vs optimized reroute</button>
      </div>
      <div id="bn-result"></div>
    </div>`;

  $("#bn-compare").onclick = async () => {
    const r = await api({ cmd: "bench.compare", source: $("#bn-src").value.trim(), target: $("#bn-tgt").value.trim(), metric: "weight" });
    const box = $("#bn-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    let html = `<div class="result"><h4>Comparison (metric=${esc(r.metric)})</h4><table class="rows">
      <tr><th>Algorithm</th><th>Time</th><th>Nodes visited</th><th>Relaxations</th><th>Cost</th></tr>`;
    r.table.forEach((row) => {
      html += `<tr><td>${esc(row.algo)}</td><td class="num">${fmtNum(row.timeMs)} ms</td>
        <td class="num">${row.nodesVisited}</td><td class="num">${row.edgeRelaxations}</td>
        <td class="num">${row.cost === "no route" ? "—" : fmtNum(row.cost)}</td></tr>`;
    });
    html += `</table><div class="kode">${esc(r.insight || "")}</div></div>`;
    box.innerHTML = html;
  };

  $("#bn-stress").onclick = async () => {
    const box = $("#bn-result");
    box.innerHTML = `<div class="result">Running benchmark… (this may take a few seconds)</div>`;
    const r = await api({
      cmd: "bench.stress", nodes: +$("#bn-n").value, edges: +$("#bn-m").value, seed: +$("#bn-seed").value,
    });
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    let html = `<div class="result"><h4>Stress · ${r.nodes} nodes / ${r.edges} edges</h4>
      <div class="kpi" style="margin-bottom:6px">memory est. <b>${fmtNum(r.memoryEstimateMB)} MB</b></div>
      <table class="rows"><tr><th>Algo</th><th>Time</th><th>Nodes</th><th>Edges</th></tr>`;
    r.rows.forEach((row) => {
      html += `<tr><td>${esc(row.algo)}</td><td class="num">${fmtNum(row.timeMs)} ms</td>
        <td class="num">${row.nodes}</td><td class="num">${row.edges}</td></tr>`;
    });
    html += `</table><div class="kode">${esc(r.note || "")}</div></div>`;
    box.innerHTML = html;
  };

  $("#bn-dyn").onclick = async () => {
    const box = $("#bn-result");
    const r = await api({ cmd: "bench.dynamic", source: state.source || "", target: state.target || "" });
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    clearHighlights();
    let html = `<div class="result"><h4>Dynamic update benchmark</h4>
      <div class="kode">affected edge: <b>${esc((r.affected && r.affected.from) || "?")} → ${esc((r.affected && r.affected.to) || "?")}</b></div>
      <div class="kpis">
        <span class="kpi">old cost <b>${fmtNum(r.oldCost)}</b></span>
        <span class="kpi">new cost <b>${r.newCostFull === "no route" ? "no route" : fmtNum(r.newCostFull)}</b></span>
        <span class="kpi">full recompute <b>${fmtNum(r.fullRecomputeMs)} ms</b></span>
        <span class="kpi">optimized <b>${fmtNum(r.incrementalMs)} ms</b></span>
        <span class="kpi">optimized exact <b>${r.optimizedExact ? "✓" : "✗"}</b></span>
      </div>
      <div class="kode" style="margin-top:6px">${esc(r.note || "")}</div></div>`;
    box.innerHTML = html;
  };
}

/* -------------------------------------------------------------- animation --- */
function renderAnimationPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>ALGORITHM ANIMATION</h2>
    <div class="panelBody">
      <div class="row">
        <div class="field"><label>Source</label><input type="text" id="an-src" value="${esc(state.source || "")}"></div>
        <div class="field"><label>Target (optional)</label><input type="text" id="an-tgt" value="${esc(state.target || "")}"></div>
      </div>
      <div class="field"><label>Algorithm</label>
        <select id="an-algo">
          <option value="dijkstra">Dijkstra</option>
          <option value="astar">A*</option>
          <option value="bfs">BFS</option>
          <option value="dfs">DFS</option>
          <option value="kruskal">Kruskal</option>
          <option value="prim">Prim</option>
          <option value="tarjan">Tarjan</option>
        </select>
      </div>
      <div class="field"><label>Max steps recorded</label><input type="number" id="an-max" value="400"></div>
      <button class="primary" id="an-load" style="width:100%">Record steps</button>

      <div class="timeline" id="an-timeline" style="display:none">
        <div class="timeline-bar"><div class="timeline-fill" id="an-fill"></div></div>
        <div class="actions">
          <button id="an-play">▶ Play</button>
          <button id="an-pause">⏸ Pause</button>
          <button id="an-next">Next ▸</button>
          <button id="an-reset">Reset</button>
        </div>
        <div id="an-stepinfo" class="kode" style="margin-top:6px"></div>
      </div>
      <div id="an-result"></div>
    </div>`;

  $("#an-load").onclick = async () => {
    stopAnim();
    const algo = $("#an-algo").value;
    const r = await api({
      cmd: "animate", algo,
      source: $("#an-src").value.trim(), target: $("#an-tgt").value.trim(),
      maxSteps: +$("#an-max").value, metric: "weight",
    });
    const box = $("#an-result");
    if (!r.ok) { box.innerHTML = `<div class="result err">${esc(r.error)}</div>`; return; }
    const steps = r.steps || [];
    if (!steps.length) { box.innerHTML = `<div class="result err">no steps recorded (check source/target)</div>`; return; }
    state.anim = { steps, idx: 0, timer: null, algo };
    $("#an-timeline").style.display = "";
    $("#an-fill").style.width = "0%";
    box.innerHTML = `<div class="result"><h4>${steps.length} steps recorded</h4>
      <div class="kode">PLAY / NEXT STEP to walk through. Expansions highlight the current node;
      relaxed edges pulse; final step draws the path. Step types: ${esc((steps[0] && steps[0].type) || "")} …</div></div>`;
    state.anim.idx = -1;
    showStep(0);
  };

  $("#an-play").onclick = () => {
    if (!state.anim.steps.length) return;
    clearInterval(state.anim.timer);
    state.anim.timer = setInterval(() => {
      if (state.anim.idx >= state.anim.steps.length - 1) { stopAnim(); return; }
      showStep(state.anim.idx + 1);
    }, 700);
  };
  $("#an-pause").onclick = () => stopAnim();
  $("#an-next").onclick = () => { if (state.anim.idx < state.anim.steps.length - 1) showStep(state.anim.idx + 1); };
  $("#an-reset").onclick = () => { stopAnim(); showStep(0); };
}

function stopAnim() { clearInterval(state.anim.timer); state.anim.timer = null; }

function showStep(i) {
  const a = state.anim;
  a.idx = i;
  const step = a.steps[i];
  if (!step) return;
  $("#an-fill").style.width = ((i + 1) / a.steps.length * 100) + "%";
  const info = $("#an-stepinfo");

  clearHighlights();
  const nodes = new Set();
  if (step.type === "expand" || step.type === "visit" || step.type === "node") {
    nodes.add(step.node || step.id);
    if (step.relaxed) step.relaxed.forEach((r) => {
      // highlight relaxed edges via a match search
      const targetNode = r.to;
      const me = state.graph.edges.find((e) => (e.from === step.node && e.to === targetNode) ||
        (e.from === targetNode && e.to === step.node));
      if (me) state.pathEdges.push(me.id);
    });
  } else if (step.type === "done" && step.path && step.path.length) {
    // final state: draw the whole path on the canvas
    state.pathNodes = step.path;
    for (let i = 0; i + 1 < step.path.length; i++) {
      const me = state.graph.edges.find((e) =>
        (e.from === step.path[i] && e.to === step.path[i + 1]) ||
        (e.from === step.path[i + 1] && e.to === step.path[i]));
      if (me) state.pathEdges.push(me.id);
    }
    renderGraph();
    return;
  }
  state.pathNodes = Array.from(nodes).filter(Boolean);
  if (step.pq) info.innerHTML = `PQ top: ` + step.pq.map((q) => `${esc(q.n)}(${fmtNum(q.d)})`).join(" · ");
  else if (step.type === "visit") info.innerHTML = `order ${step.order}, level ${step.level ?? ""}`;
  else if (step.type === "node") info.innerHTML = `disc=${step.disc} low=${step.low}`;
  else if (step.type === "edge") info.innerHTML = `consider ${esc(step.from)}—${esc(step.to)} w=${fmtNum(step.w)} → ${step.accepted ? "ACCEPTED" : "cycle/unchanged"}`;
  else if (step.type === "bridge") info.innerHTML = `bridge: ${esc(step.from)} — ${esc(step.to)}`;
  else if (step.type === "done") info.innerHTML = `path: ${esc((step.path || []).join(" → "))}  cost=${fmtNum(step.cost)}`;
  else info.innerHTML = (step.type || "") + " step " + (i + 1) + "/" + a.steps.length;

  renderGraph();
}

/* ------------------------------------------------------------- data structs --- */
function renderDsPanel() {
  state.algorithmPanelActive = null;
  const p = $("#panelContent");
  p.innerHTML = `
    <h2>DATA STRUCTURES &amp; COMPLEXITY</h2>
    <div class="panelBody">
      <div class="result"><h4>Graph (core)</h4>
        <div class="kode">Adjacency list (node idx → vector of edge ids)<br>
        Edge map (edge id → position in edge vector)<br>
        Node id → index map (unordered_map)<br>
        Directed / undirected, weighted, transient congestion per edge.<br>
        Time: find O(1) amortized · add/delete edge O(1) avg · delete node O(E).<br>
        Space: O(V + E).</div></div>
      <div class="result"><h4>Dijkstra</h4>
        <div class="kode">binary min-heap (priority_queue) · adjacency list · distance array · parent array · visited flags.<br>
        Time O((V+E) log V) · Space O(V + E)</div></div>
      <div class="result"><h4>A*</h4>
        <div class="kode">open set = binary heap · g/f arrays · closed flags · euclidean heuristic.<br>
        Time O((V+E) log V) worst · Space O(V + E)</div></div>
      <div class="result"><h4>Bellman-Ford</h4>
        <div class="kode">edge list · distance array · parent array · V−1 passes + negative-cycle detect pass.<br>
        Time O(V·E) · Space O(V + E)</div></div>
      <div class="result"><h4>Yen's K-shortest paths</h4>
        <div class="kode">candidate heap (keyed by cost) · root/spur prefix store · removed-edge/removed-node sets.<br>
        Time O(K·V·(V+E) log V) worst · Space O(K·V + E)</div></div>
      <div class="result"><h4>Union-Find (DSU)</h4>
        <div class="kode">parent array · rank array · size array.<br>
        path compression (iterative) + union by rank.<br>
        ≈ O(α(n)) amortized per op · Space O(V)</div></div>
      <div class="result"><h4>Kruskal / Prim (MST)</h4>
        <div class="kode">Kruskal: sorted edge list + DSU. O(E log E) · O(V+E)<br>
        Prim: binary heap + key array + parent edge array. O((V+E) log V) · O(V+E)</div></div>
      <div class="result"><h4>Tarjan (bridges / articulation points)</h4>
        <div class="kode">adjacency list · discovery array · low-link array · parent array · subtree sizes.<br>
        Time O(V + E) · Space O(V + E)</div></div>
      <div class="result"><h4>Connectivity &amp; SCC</h4>
        <div class="kode">BFS: FIFO queue. DFS: stack. CC: BFS flood fill.<br>
        SCC: Kosaraju (two DFS passes + transpose).<br>
        each O(V + E) · Space O(V + E)</div></div>
      <div class="result"><h4>Max-bandwidth path</h4>
        <div class="kode">max-heap with min-bottleneck relaxation.<br>
        Time O((V+E) log V) · Space O(V + E)</div></div>
    </div>`;
}

/* ------------------------------------------------------------- nav wiring --- */
const PANEL_RENDERERS = {
  editor: renderEditorPanel,
  input: renderInputPanel,
  algorithms: renderRoutingPanel,
  connectivity: renderConnectivityPanel,
  mst: renderMstPanel,
  failures: renderFailuresPanel,
  reroute: renderReroutePanel,
  simulation: renderSimulationPanel,
  analysis: renderAnalysisPanel,
  benchmarks: renderBenchPanel,
  animation: renderAnimationPanel,
  ds: renderDsPanel,
};

function showSection(name) {
  $$(".sidebar a").forEach((a) => a.classList.toggle("active", a.dataset.section === name));
  const fn = PANEL_RENDERERS[name];
  if (fn) fn();
}

// topbar buttons
function bindTopbar() {
  $("#btn-restore").onclick = async () => {
    await api({ cmd: "graph.restoreAll" });
    clearHighlights();
    await loadGraph();
    toast("all failures restored");
  };
  $("#btn-clear").onclick = async () => {
    if (!confirm("Clear the entire graph?")) return;
    await api({ cmd: "graph.clear" });
    clearHighlights(); resetView();
    await loadGraph();
  };
  $("#btn-layout").onclick = () => autoLayout();
  $("#chk-directed").onchange = async () => {
    const r = await api({ cmd: "graph.setDirected", directed: $("#chk-directed").checked });
    await loadGraph();
  };
  $$(".tool").forEach((t) => {
    t.onclick = () => {
      $$(".tool").forEach((x) => x.classList.remove("active"));
      t.classList.add("active");
      state.tool = t.dataset.tool;
      state.pendingEdge = null;
      if (state.tool === "pan" || state.tool === "node") setHint("tool: " + t.textContent + ". Drag nodes to move them.");
      else if (state.tool === "edge") setHint("Click two nodes to create an edge.");
      else if (state.tool === "fail") setHint("Click a node or edge to fail/restore it.");
      else setHint("Click a node or edge to delete it.");
    };
  });
}

function setHint(msg) { $("#hintbar").textContent = msg; }

// simple circular auto-layout
async function autoLayout() {
  const g = state.graph;
  const n = g.nodes.length;
  const R = Math.min(340, 140 + n * 8);
  const cx = 500, cy = 400;
  const updates = [];
  for (let i = 0; i < n; i++) {
    const ang = (2 * Math.PI * i) / Math.max(1, n) - Math.PI / 2;
    const x = Math.round(cx + R * Math.cos(ang));
    const y = Math.round(cy + R * Math.sin(ang));
    updates.push(api({ cmd: "graph.moveNode", id: g.nodes[i].id, x, y }));
  }
  await Promise.all(updates);
  await loadGraph();
  toast("auto-layout applied");
}

/* ------------------------------------------------------------------ init --- */
function init() {
  bindCanvasEvents();
  bindTopbar();
  $$(".sidebar a").forEach((a) => a.onclick = (e) => { e.preventDefault(); showSection(a.dataset.section); });
  showSection("algorithms");
  loadGraph().then(() => {
    showSection("algorithms");
  });
}

document.addEventListener("DOMContentLoaded", init);