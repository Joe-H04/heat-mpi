// viewer.js -- 3D view of the snapshots written by `heat --snap` on the cluster.
// The browser only draws: every number shown comes from the files in data/,
// written by the MPI run (scripts/demo.sh).
import * as THREE from "three";
import { OrbitControls } from "./vendor/OrbitControls.js";

const HEIGHT = 0.35;            // vertical scale of the surface (u = 1 -> 0.35)
const FPS = 12;                 // animation speed, frames per second

// ---------- colour map (inferno-like), u in [0, 1] -> rgb in [0, 1]
const STOPS = [
  [0.00, [0.001, 0.000, 0.014]], [0.15, [0.122, 0.047, 0.282]], [0.30, [0.333, 0.059, 0.427]],
  [0.45, [0.533, 0.133, 0.416]], [0.60, [0.729, 0.212, 0.333]], [0.75, [0.890, 0.349, 0.200]],
  [0.88, [0.976, 0.549, 0.039]], [1.00, [0.988, 1.000, 0.643]],
];
function cmap(u, out, o) {
  u = Math.min(1, Math.max(0, u));
  let k = 1;
  while (k < STOPS.length - 1 && STOPS[k][0] < u) k++;
  const [u0, c0] = STOPS[k - 1], [u1, c1] = STOPS[k];
  const s = (u - u0) / (u1 - u0);
  out[o] = c0[0] + s * (c1[0] - c0[0]);
  out[o + 1] = c0[1] + s * (c1[1] - c0[1]);
  out[o + 2] = c0[2] + s * (c1[2] - c0[2]);
}

// ---------- scene
const view = document.getElementById("view");
const renderer = new THREE.WebGLRenderer({ antialias: true });
renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
view.prepend(renderer.domElement);

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x0d1117);
const camera = new THREE.PerspectiveCamera(40, 1, 0.01, 100);
camera.position.set(1.05, 0.95, 1.25);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0.08, 0);
controls.enableDamping = true;

scene.add(new THREE.HemisphereLight(0xffffff, 0x303040, 1.6));
const sun = new THREE.DirectionalLight(0xffffff, 1.4);
sun.position.set(1.5, 2.5, 1.0);
scene.add(sun);

// floor grid and plate outline
const floor = new THREE.GridHelper(1.6, 16, 0x30363d, 0x21262d);
floor.position.y = -0.002;
scene.add(floor);
const outline = new THREE.LineSegments(
  new THREE.EdgesGeometry(new THREE.BoxGeometry(1, HEIGHT, 1)),
  new THREE.LineBasicMaterial({ color: 0x30363d }));
outline.position.y = HEIGHT / 2;
scene.add(outline);

// axis labels
function label(text, x, y, z) {
  const c = document.createElement("canvas");
  c.width = 256; c.height = 64;
  const g = c.getContext("2d");
  g.fillStyle = "#8b949e"; g.font = "28px sans-serif"; g.textAlign = "center"; g.textBaseline = "middle";
  g.fillText(text, 128, 32);
  const s = new THREE.Sprite(new THREE.SpriteMaterial({ map: new THREE.CanvasTexture(c), transparent: true }));
  s.position.set(x, y, z); s.scale.set(0.32, 0.08, 1);
  scene.add(s);
}
label("x", 0, 0, 0.62);
label("y", -0.62, 0, 0);
label("y = 1 edge", 0, 0, -0.62);

let mesh = null, geom = null, N = 0;
function buildSurface(n) {
  if (mesh) { scene.remove(mesh); geom.dispose(); }
  N = n;
  const nv = (N + 1) * (N + 1);
  const pos = new Float32Array(nv * 3), col = new Float32Array(nv * 3);
  for (let j = 0; j <= N; j++)
    for (let i = 0; i <= N; i++) {
      const v = j * (N + 1) + i;           // same row-major order as the field file
      pos[3 * v] = i / N - 0.5;            // x to the right
      pos[3 * v + 2] = 0.5 - j / N;        // y away from the viewer
    }
  const index = [];
  for (let j = 0; j < N; j++)
    for (let i = 0; i < N; i++) {
      const a = j * (N + 1) + i, b = a + 1, c = a + N + 1, d = c + 1;
      index.push(a, b, c, b, d, c);
    }
  geom = new THREE.BufferGeometry();
  geom.setAttribute("position", new THREE.BufferAttribute(pos, 3));
  geom.setAttribute("color", new THREE.BufferAttribute(col, 3));
  geom.setIndex(index);
  mesh = new THREE.Mesh(geom, new THREE.MeshStandardMaterial({
    vertexColors: true, side: THREE.DoubleSide, roughness: 0.65, metalness: 0.0 }));
  scene.add(mesh);
}

function showFrame(data, f) {
  const nv = (N + 1) * (N + 1);
  const pos = geom.attributes.position.array, col = geom.attributes.color.array;
  const off = f * nv;
  for (let v = 0; v < nv; v++) {
    const u = data[off + v];
    pos[3 * v + 1] = u * HEIGHT;
    cmap(u, col, 3 * v);
  }
  geom.attributes.position.needsUpdate = true;
  geom.attributes.color.needsUpdate = true;
  geom.computeVertexNormals();
}

// legend
(function () {
  const c = document.getElementById("legend"), g = c.getContext("2d"), rgb = [0, 0, 0];
  for (let y = 0; y < c.height; y++) {
    cmap(1 - y / (c.height - 1), rgb, 0);
    g.fillStyle = `rgb(${rgb.map(v => Math.round(v * 255)).join(",")})`;
    g.fillRect(0, y, c.width, 1);
  }
})();

function resize() {
  const w = view.clientWidth, h = view.clientHeight;
  renderer.setSize(w, h);
  camera.aspect = w / h;
  camera.updateProjectionMatrix();
}
window.addEventListener("resize", resize);
resize();

// ---------- data
const DESCR = {
  "1": "All four edges held at u = 1; the cold plate warms from every side towards a uniform u = 1.",
  "2": "Top and bottom edges at u = 1, left and right at u = 0; the plate tends to a steady state.",
};
const runs = {};                 // case -> {meta, data}
let current = null, frame = 0, playing = false, last = 0;
const slider = document.getElementById("slider");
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
  select(runs["1"] ? "1" : Object.keys(runs)[0]);
}

function select(c) {
  current = runs[c];
  const m = current.meta;
  document.querySelectorAll(".cases button").forEach((b) => b.classList.toggle("active", b.dataset.case === c));
  document.getElementById("desc").textContent = DESCR[c] || "";
  if (N !== m.N) buildSurface(m.N);
  document.getElementById("v-grid").textContent = `${m.N + 1} × ${m.N + 1}`;
  document.getElementById("v-p").textContent = m.P;
  document.getElementById("v-dec").textContent = m.decomp === "blocks" ? `blocks ${m.Py}×${m.Px}` : m.decomp;
  document.getElementById("v-steps").textContent = `${m.steps.toLocaleString()} · ${(+m.r).toFixed(3)}`;
  document.getElementById("v-hosts").innerHTML = m.hosts.split(",")
    .map((h) => { const [n, k] = h.split(":"); return `<span>${n} × ${k}</span>`; }).join("");
  document.getElementById("v-time").textContent = fmt(m.t_total);
  document.getElementById("v-serial").textContent = m.serial_t_total != null ? fmt(m.serial_t_total) : "–";
  const share = m.t_total > 0 ? (100 * m.t_comm) / m.t_total : 0;
  document.getElementById("v-comm").textContent = `${share.toFixed(0)} %`;
  document.getElementById("v-commbar").style.width = `${Math.min(100, share)}%`;
  const chk = document.getElementById("v-check");
  if (m.identical === true) { chk.className = "badge ok"; chk.textContent = "✓ Final field bit-identical to the 1-process run"; }
  else if (m.identical === false) { chk.className = "badge bad"; chk.textContent = "✗ Differs from the 1-process run"; }
  else { chk.className = "badge none"; chk.textContent = "Bit-identical check: not run"; }
  slider.max = m.frames;
  setFrame(Math.min(frame, m.frames));
}

function setFrame(f) {
  frame = f;
  slider.value = f;
  const m = current.meta;
  showFrame(current.data, f);
  const step = Math.floor((f * m.steps) / m.frames);
  const nv = (m.N + 1) * (m.N + 1);
  const centre = current.data[f * nv + (m.N >> 1) * (m.N + 1) + (m.N >> 1)];
  document.getElementById("hud-t").textContent = `t = ${(step * m.dt).toFixed(4)}`;
  document.getElementById("hud-c").textContent = `step ${step.toLocaleString()} / ${m.steps.toLocaleString()} · centre u = ${centre.toFixed(3)}`;
}

slider.oninput = () => { playing = false; playBtn.textContent = "▶ Play"; setFrame(+slider.value); };
const playBtn = document.getElementById("play");
playBtn.onclick = () => {
  if (!current) return;
  if (!playing && frame >= current.meta.frames) setFrame(0);
  playing = !playing;
  playBtn.textContent = playing ? "❚❚ Pause" : "▶ Play";
};
document.getElementById("rotate").onchange = (e) => { controls.autoRotate = e.target.checked; };
document.getElementById("top").onclick = () => { camera.position.set(0, 1.9, 0.001); controls.target.set(0, 0, 0); };

function animate(time) {
  requestAnimationFrame(animate);
  if (playing && current && time - last > 1000 / FPS) {
    last = time;
    if (frame < current.meta.frames) setFrame(frame + 1);
    else { playing = false; playBtn.textContent = "▶ Play"; }
  }
  controls.update();
  renderer.render(scene, camera);
}
requestAnimationFrame(animate);
load();
