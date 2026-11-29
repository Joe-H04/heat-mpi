// viewer.js -- 2D heat map of the snapshots written by `heat --snap` on the cluster.
// The browser only draws: every number shown comes from the files in data/,
// written by the MPI run (scripts/demo.sh). No libraries, plain canvas.

const FPS = 12;                 // animation speed, frames per second

// ---------- colour map (inferno-like), u in [0, 1] -> rgb in [0, 255]
const STOPS = [
  [0.00, [0, 0, 4]], [0.15, [31, 12, 72]], [0.30, [85, 15, 109]], [0.45, [136, 34, 106]],
  [0.60, [186, 54, 85]], [0.75, [227, 89, 51]], [0.88, [249, 140, 10]], [1.00, [252, 255, 164]],
];
function cmap(u) {
  u = Math.min(1, Math.max(0, u));
  let k = 1;
  while (k < STOPS.length - 1 && STOPS[k][0] < u) k++;
  const [u0, c0] = STOPS[k - 1], [u1, c1] = STOPS[k];
  const s = (u - u0) / (u1 - u0);
  return [0, 1, 2].map((i) => Math.round(c0[i] + s * (c1[i] - c0[i])));
}

// ---------- one colour per machine (in order of first appearance among the ranks)
const MACHINE_COLOURS = ["#58a6ff", "#56d364", "#d2a8ff", "#f778ba", "#79c0ff"];
let machineColour = {};                                 // host name -> colour
function setMachines(m) {
  machineColour = {};
  const names = m.rank_hosts || m.hosts.split(",").map((h) => h.split(":")[0]);
  for (const h of names)
    if (!(h in machineColour)) machineColour[h] = MACHINE_COLOURS[Object.keys(machineColour).length % MACHINE_COLOURS.length];
}

// ---------- same split as src/strips.cpp: strip_rows(N, P, rank)
function stripRows(N, P, rank) {
  const M = N - 1, base = Math.floor(M / P), extra = M % P;
  const count = base + (rank < extra ? 1 : 0);
  const first = 1 + rank * base + Math.min(rank, extra);
  return [first, count];
}
// owner ranges along one direction: [[first, last], ...] for P parts
function ranges(N, P) {
  return Array.from({ length: P }, (_, r) => { const [f, c] = stripRows(N, P, r); return [f, f + c - 1]; });
}
// process grid of a run: rows split Py ways (y), columns Px ways (x); rank = row * Px + col
function layout(m) {
  const Py = m.decomp === "blocks" ? m.Py : m.decomp === "strips" ? m.P : 1;
  const Px = m.decomp === "blocks" ? m.Px : 1;
  return { Py, Px, ys: ranges(m.N, Py), xs: ranges(m.N, Px) };
}

// ---------- canvas
const view = document.getElementById("view");
const canvas = document.getElementById("plot");
const g = canvas.getContext("2d");
const img = document.createElement("canvas");          // (N+1) x (N+1) pixels, one per grid node
const ig = img.getContext("2d");
let box = { x: 0, y: 0, s: 1 };                         // where the plate is drawn, in CSS pixels

function resize() {
  const dpr = Math.min(window.devicePixelRatio || 1, 2);
  const w = view.clientWidth, h = view.clientHeight;
  canvas.width = w * dpr; canvas.height = h * dpr;
  canvas.style.width = w + "px"; canvas.style.height = h + "px";
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  const s = Math.max(100, Math.min(w - 300, h - 210));
  box = { x: Math.round((w - s) / 2 - 20), y: 96, s };
  if (current) draw();
}
window.addEventListener("resize", resize);

// ---------- data
const DESCR = {
  "1": "All four edges held at u = 1; the cold plate warms from every side towards a uniform u = 1.",
  "2": "Top and bottom edges at u = 1, left and right at u = 0; the plate tends to a steady state.",
};
const runs = {};                 // case -> {meta, data}
let current = null, frame = 0, playing = false, last = 0, hover = null;
const slider = document.getElementById("slider");
const showRanks = document.getElementById("ranks");
const fmt = (s) => (s >= 1 ? s.toFixed(2) + " s" : (s * 1000).toFixed(1) + " ms");

async function load() {
  let list;
  try {
    list = await (await fetch("data/runs.json", { cache: "no-store" })).json();
  } catch (e) {
    document.getElementById("msg").textContent =
      "No results found in data/. Run scripts/demo.sh on heat-mac first.";
    return;
  }
  for (const r of list) {
    const meta = await (await fetch("data/" + r.meta, { cache: "no-store" })).json();
    const buf = await (await fetch("data/" + r.snap, { cache: "no-store" })).arrayBuffer();
    runs[meta.case] = { meta, data: new Float64Array(buf) };   // little-endian on every machine we use
  }
  document.querySelectorAll(".cases button").forEach((b) => {
    if (!runs[b.dataset.case]) b.disabled = true;
    b.onclick = () => select(b.dataset.case);
  });
  document.getElementById("msg").remove();
  resize();
  select(runs["1"] ? "1" : Object.keys(runs)[0]);
}

function select(c) {
  current = runs[c];
  const m = current.meta;
  document.querySelectorAll(".cases button").forEach((b) => b.classList.toggle("active", b.dataset.case === c));
  document.getElementById("desc").textContent = DESCR[c] || "";
  img.width = img.height = m.N + 1;
  document.getElementById("v-grid").textContent = `${m.N + 1} × ${m.N + 1}`;
  document.getElementById("v-p").textContent = m.P;
  document.getElementById("v-dec").textContent = m.decomp === "blocks" ? `blocks ${m.Py}×${m.Px}` : m.decomp;
  document.getElementById("v-steps").textContent = `${m.steps.toLocaleString()} · ${(+m.r).toFixed(3)}`;
  setMachines(m);
  document.getElementById("v-hosts").innerHTML = m.hosts.split(",")
    .map((h) => { const [n, k] = h.split(":");
                  return `<span><i style="background:${machineColour[n]}"></i>${n} × ${k}</span>`; }).join("");
  showRankTimes(m);
  document.getElementById("v-time").textContent = fmt(m.t_total);
  document.getElementById("v-serial").textContent = m.serial_t_total != null ? fmt(m.serial_t_total) : "–";
  const share = m.t_total > 0 ? (100 * m.t_comm) / m.t_total : 0;
  document.getElementById("v-comm").textContent = `${share.toFixed(share > 99 ? 2 : 0)} %`;
  document.getElementById("v-commbar").style.width = `${Math.min(100, share)}%`;
  const chk = document.getElementById("v-check");
  if (m.identical === true) { chk.className = "badge ok"; chk.textContent = "✓ Final field bit-identical to the 1-process run"; }
  else if (m.identical === false) { chk.className = "badge bad"; chk.textContent = "✗ Differs from the 1-process run"; }
  else { chk.className = "badge none"; chk.textContent = "Bit-identical check: not run"; }
  slider.max = m.frames;
  playing = false; playBtn.textContent = "▶ Play";
  setFrame(m.frames);                                  // open on the final field; Play starts from t = 0
}

// one bar per rank: computing (orange) and communicating (grey) time, to the same scale
function showRankTimes(m) {
  const card = document.getElementById("ranks-card"), box = document.getElementById("v-ranks");
  if (!m.rank_times || !m.rank_hosts) { card.style.display = "none"; return; }
  card.style.display = "";
  const tmax = Math.max(...m.rank_times.map((t) => t[0]));
  box.innerHTML = m.rank_times.map(([tot, comp, comm], q) => {
    const host = m.rank_hosts[q], c = (100 * comp) / tmax, w = (100 * comm) / tmax;
    return `<div class="rk"><span class="rn" style="color:${machineColour[host]}">${q} ${host}</span>` +
           `<span class="rb"><b style="width:${c}%"></b><s style="width:${w}%"></s></span>` +
           `<span class="rt">${fmt(tot)}</span></div>`;
  }).join("");
}

function setFrame(f) {
  frame = f;
  slider.value = f;
  const m = current.meta, N = m.N, nv = (N + 1) * (N + 1), off = f * nv;
  // field file: row-major, j = 0 is the bottom edge (y = 0); image row 0 is the top
  const id = ig.createImageData(N + 1, N + 1);
  for (let j = 0; j <= N; j++)
    for (let i = 0; i <= N; i++) {
      const [r, gr, b] = cmap(current.data[off + j * (N + 1) + i]);
      const p = 4 * ((N - j) * (N + 1) + i);
      id.data[p] = r; id.data[p + 1] = gr; id.data[p + 2] = b; id.data[p + 3] = 255;
    }
  ig.putImageData(id, 0, 0);
  const step = Math.floor((f * m.steps) / m.frames);
  const centre = current.data[off + (N >> 1) * (N + 1) + (N >> 1)];
  document.getElementById("hud-t").textContent = `t = ${(step * m.dt).toFixed(4)}`;
  document.getElementById("hud-c").textContent =
    `step ${step.toLocaleString()} / ${m.steps.toLocaleString()} · centre u = ${centre.toFixed(3)}`;
  draw();
}

// plate coordinates (x, y in [0, 1]) -> CSS pixels
const px = (x) => box.x + x * box.s;
const py = (y) => box.y + (1 - y) * box.s;

function draw() {
  const m = current.meta, N = m.N;
  g.clearRect(0, 0, canvas.width, canvas.height);
  g.imageSmoothingEnabled = false;                     // one square per grid node, no blurring
  g.drawImage(img, box.x, box.y, box.s, box.s);
  g.strokeStyle = "#30363d"; g.lineWidth = 1;
  g.strokeRect(box.x - 0.5, box.y - 0.5, box.s + 1, box.s + 1);

  // axes
  g.fillStyle = "#8b949e"; g.font = "12px sans-serif";
  g.textAlign = "center"; g.textBaseline = "top";
  for (const t of [0, 0.5, 1]) g.fillText(t.toFixed(1), px(t), box.y + box.s + 6);
  g.fillText("x", px(0.5), box.y + box.s + 22);
  g.textAlign = "right"; g.textBaseline = "middle";
  for (const t of [0, 0.5, 1]) g.fillText(t.toFixed(1), box.x - 6, py(t));
  g.fillText("y", box.x - 34, py(0.5));

  // process boundaries: the same split as the MPI run
  if (showRanks.checked) {
    const L = layout(m);
    g.strokeStyle = "rgba(255,255,255,0.85)"; g.lineWidth = 1.5; g.setLineDash([6, 4]);
    g.beginPath();
    for (let k = 1; k < L.Py; k++) { const y = (L.ys[k][0] - 0.5) / N; g.moveTo(px(0), py(y)); g.lineTo(px(1), py(y)); }
    for (let k = 1; k < L.Px; k++) { const x = (L.xs[k][0] - 0.5) / N; g.moveTo(px(x), py(0)); g.lineTo(px(x), py(1)); }
    g.stroke(); g.setLineDash([]);
    g.font = "600 13px sans-serif"; g.textAlign = "center"; g.textBaseline = "middle";
    for (let a = 0; a < L.Py; a++)
      for (let b = 0; b < L.Px; b++) {
        const yc = (L.ys[a][0] + L.ys[a][1]) / 2 / N, xc = (L.xs[b][0] + L.xs[b][1]) / 2 / N;
        const q = a * L.Px + b, host = m.rank_hosts ? m.rank_hosts[q] : null;
        const col = host ? machineColour[host] : "#e6edf3";
        if (host) {                                   // thin frame in the machine's colour
          const x0 = px((L.xs[b][0] - 0.5) / N), x1 = px((L.xs[b][1] + 0.5) / N);
          const y0 = py((L.ys[a][1] + 0.5) / N), y1 = py((L.ys[a][0] - 0.5) / N);
          g.strokeStyle = col; g.lineWidth = 2;
          g.strokeRect(x0 + 3, y0 + 3, x1 - x0 - 6, y1 - y0 - 6);
        }
        const text = host ? `rank ${q} · ${host}` : `rank ${q}`;
        const w = g.measureText(text).width + 12;
        g.fillStyle = "rgba(13,17,23,0.82)";
        g.fillRect(px(xc) - w / 2, py(yc) - 11, w, 22);
        g.strokeStyle = col; g.lineWidth = 1.5;
        g.strokeRect(px(xc) - w / 2 + 0.5, py(yc) - 10.5, w - 1, 21);
        g.fillStyle = col; g.fillText(text, px(xc), py(yc));
      }
  }

  // value under the mouse
  let text = "hover the plate to read u";
  if (hover) {
    const { i, j } = hover, u = current.data[frame * (N + 1) * (N + 1) + j * (N + 1) + i];
    text = `x = ${(i / N).toFixed(3)}   y = ${(j / N).toFixed(3)}   u = ${u.toFixed(4)}`;
  }
  document.getElementById("hud-h").textContent = text;
}

canvas.addEventListener("mousemove", (e) => {
  if (!current) return;
  const r = canvas.getBoundingClientRect(), N = current.meta.N;
  const x = (e.clientX - r.left - box.x) / box.s, y = 1 - (e.clientY - r.top - box.y) / box.s;
  hover = x >= 0 && x <= 1 && y >= 0 && y <= 1 ? { i: Math.round(x * N), j: Math.round(y * N) } : null;
  draw();
});
canvas.addEventListener("mouseleave", () => { hover = null; if (current) draw(); });

// legend
(function () {
  const c = document.getElementById("legend"), lg = c.getContext("2d");
  for (let y = 0; y < c.height; y++) {
    lg.fillStyle = `rgb(${cmap(1 - y / (c.height - 1)).join(",")})`;
    lg.fillRect(0, y, c.width, 1);
  }
})();

slider.oninput = () => { playing = false; playBtn.textContent = "▶ Play"; setFrame(+slider.value); };
showRanks.onchange = () => { if (current) draw(); };
const playBtn = document.getElementById("play");
playBtn.onclick = () => {
  if (!current) return;
  if (!playing && frame >= current.meta.frames) setFrame(0);
  playing = !playing;
  playBtn.textContent = playing ? "❚❚ Pause" : "▶ Play";
};

function animate(time) {
  requestAnimationFrame(animate);
  if (playing && current && time - last > 1000 / FPS) {
    last = time;
    if (frame < current.meta.frames) setFrame(frame + 1);
    else { playing = false; playBtn.textContent = "▶ Play"; }
  }
}
requestAnimationFrame(animate);
load();
