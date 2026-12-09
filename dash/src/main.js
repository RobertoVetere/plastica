import { createCell } from "./robot.js";

const NAMES = ["normal", "inner race", "ball", "outer race"];
const COLORS = ["#3ddc97", "#ff9f43", "#b388ff", "#ff5d73"];
const $ = (id) => document.getElementById(id);
const cell = createCell($("scene"));

// ------------------------------------------------------------------ connection
let ws, replay = false;
// Static build (`npm run build:static`): no server and no device. The page replays a session recorded on QNX.
// URL parameters for reviews and video capture: ?t=<seconds> starts there, ?paused stops there, ?speed=<x>.
const STATIC = import.meta.env.MODE === "static";
async function playStatic() {
  const q = new URLSearchParams(location.search);
  const start = Number(q.get("t") ?? 0), speed = Math.max(0.1, Number(q.get("speed") ?? 1)), paused = q.has("paused");
  const text = await (await fetch("session.jsonl")).text();
  const lines = text.split("\n").filter(Boolean).map((l) => JSON.parse(l));
  onLine({ history: { recs: [], events: [] }, accel: "recorded on QNX OS 8.0 in QEMU without KVM · timings not representative" });
  document.body.classList.add("static");
  let i = 0;
  for (; i < lines.length && lines[i].t <= start; i++) onLine(lines[i]);
  // ?capture: the video renderer moves the session clock itself, frame by frame (forward only).
  if (q.has("capture")) {
    window.__plastica = { seek: (t) => { while (i < lines.length && lines[i].t <= t) onLine(lines[i++]); } };
    document.body.dataset.ready = "1";
    return;
  }
  if (paused) { document.body.dataset.ready = "1"; return; }
  document.body.dataset.ready = "1";
  const step = () => {
    if (i >= lines.length) { i = 0; recs.length = 0; }
    const L = lines[i++], next = lines[i];
    onLine(L);
    const dt = next && next.t > L.t ? (next.t - L.t) * 1000 : 100;
    setTimeout(step, Math.min(dt, 1000) / speed);
  };
  step();
}
function connect() {
  if (STATIC) return;
  ws = new WebSocket(`${location.protocol === "https:" ? "wss" : "ws"}://${location.host}/ws`);
  ws.onmessage = (m) => { try { onLine(JSON.parse(m.data)); } catch (e) { console.error(e); } };
  ws.onclose = () => { setLink(false); setTimeout(connect, 1000); };
}
function setLink(up) {
  const el = $("link");
  el.className = "pill " + (up ? "up" : "down");
  el.querySelector("b").textContent = up ? (replay ? "replay of a QNX session" : "live from QNX") : "no device";
}
connect();
if (STATIC) playStatic();
document.querySelectorAll("button[data-cmd]").forEach((b) => b.addEventListener("click", () => {
  let cmd = b.dataset.cmd;
  if (cmd === "hog") cmd = b.classList.contains("on") ? "hog off" : "hog on";
  if (ws && ws.readyState === 1) ws.send(cmd);
}));

// ------------------------------------------------------------------ state
const recs = [];
const MAXT = 40;
const sparkCtl = [];
let lastT = 0, lastCtlN = 0;

function tile(cls, miss, empty) {
  const i = document.createElement("i");
  if (!empty) i.style.background = COLORS[cls];
  if (miss) i.className = "miss";
  return i;
}

function drawLanes(shadowOn) {
  const last = recs.slice(-MAXT);
  for (const [id, f] of [["lane-truth", (r) => [r.truth, false]], ["lane-active", (r) => [r.pred, r.pred !== r.truth]],
    ["lane-shadow", (r) => [r.ps, r.ps >= 0 && r.ps !== r.truth]]]) {
    const el = $(id);
    el.replaceChildren(...Array.from({ length: MAXT }, (_, k) => {
      const r = last[k - (MAXT - last.length)];
      if (!r) return tile(0, false, true);
      const [c, miss] = f(r);
      return c < 0 ? tile(0, false, true) : tile(c, miss, false);
    }));
  }
  document.querySelector(".shadow-lane").classList.toggle("on", shadowOn);
}

function kpis(L) {
  const gen = L.active.gen;
  const since = recs.filter((r) => r.ga === gen);
  const ball = since.filter((r) => r.truth === 2), healthy = since.filter((r) => r.truth === 0), known = since.filter((r) => r.truth === 1 || r.truth === 3);
  const pct = (a, b) => (b ? Math.round((100 * a) / b) + "%" : "—");
  const caught = ball.filter((r) => r.pred === 2).length;
  $("k-ball").textContent = pct(caught, ball.length);
  $("k-ball-sub").textContent = ball.length ? `${caught} of ${ball.length} windows · model gen ${gen}` : `model gen ${gen}`;
  $("k-fa").textContent = healthy.length ? healthy.filter((r) => r.pred !== 0).length + " / " + healthy.length : "—";
  $("k-known").textContent = pct(known.filter((r) => r.pred === r.truth).length, known.length);
}

function lineage(L) {
  const chips = [];
  const add = (m, role) => {
    if (!m) return;
    const knows = [m.mask & 1 && "normal", m.mask & 2 && "inner", m.mask & 4 && "ball", m.mask & 8 && "outer"].filter(Boolean);
    const d = document.createElement("div");
    d.className = "gen " + role;
    d.innerHTML = `<b>gen ${m.gen}</b><span>crc ${m.crc} · ${role}</span><div class="tags">${knows.map((k) => `<i style="${k === "ball" ? "color:#b388ff" : ""}">${k}</i>`).join("")}</div>`;
    chips.push(d);
  };
  add(L.previous, "previous");
  if (L.previous) chips.push(Object.assign(document.createElement("span"), { className: "arrow", textContent: "→" }));
  add(L.active, "active");
  if (L.shadow) { chips.push(Object.assign(document.createElement("span"), { className: "arrow", textContent: "⇢" })); add(L.shadow, "shadow"); }
  $("lineage").replaceChildren(...chips);
}

const VERDICT = ["accept", "corrupt", "forgets", "false alarms", "did not learn", "inconsistent"];
let lastLessonState = -1, lastLessonId = -1, failAt = null;
function pipeline(L) {
  const s = L.learn, steps = [...document.querySelectorAll("#steps li")];
  const set = (k, cls, frac) => {
    const li = steps.find((x) => x.dataset.k === k);
    li.className = cls || "";
    const bar = li.querySelector(".bar i");
    if (bar) bar.style.width = (frac == null ? (cls === "done" ? 100 : 0) : Math.round(frac * 100)) + "%";
  };
  const st = s.state; // 0 idle 1 learning 2 checking 3 shadow 4 rejected 5 promoted
  if (s.id !== lastLessonId && (st === 4 || st === 5)) { lastLessonId = s.id; }
  $("lesson-n").textContent = s.lesson_n ? `${s.lesson_n} labelled windows · lesson #${s.id + (st >= 4 ? 0 : 1)}` : "waiting for a lesson";
  const cvFrac = s.folds ? s.folds_done / s.folds : 0;
  const learnFrac = s.steps ? s.step / s.steps : 0;
  if (st === 0) { steps.forEach((li) => (li.className = "")); $("verdict").className = "verdict"; $("checks").innerHTML = ""; return; }
  set("lesson", "done");
  if (st === 1) {
    if (s.attempt > 0 || cvFrac < 1) { set("cv", "run", cvFrac); set("learn", ""); }
    else { set("cv", s.folds_done ? "done" : "", 1); set("learn", "run", learnFrac); }
    set("guard", ""); set("shadow", ""); set("promote", "");
  } else if (st === 2) {
    set("cv", "done"); set("learn", "done"); set("guard", "run"); set("shadow", ""); set("promote", "");
  } else if (st === 3) {
    set("cv", "done"); set("learn", "done"); set("guard", "done");
    set("shadow", "run", s.shadow_total ? (s.shadow_total - s.shadow_left) / s.shadow_total : 0); set("promote", "");
  } else if (st === 5) {
    ["cv", "learn", "guard", "shadow", "promote"].forEach((k) => set(k, "done"));
  } else if (st === 4) {
    const r = s.reason || "";
    const where = r.startsWith("learner") ? "learn" : r.startsWith("shadow") ? "shadow" : "guard";
    const order = ["cv", "learn", "guard", "shadow", "promote"];
    const wi = order.indexOf(where);
    order.forEach((k, i) => set(k, i < wi ? (k === "cv" && !s.folds_done ? "" : "done") : i === wi ? "fail" : ""));
  }
  const v = $("verdict");
  if (st === 5) { v.className = "verdict ok"; v.innerHTML = `Promoted — the machine now recognises ball faults<small>${esc(s.reason)}</small>`; }
  else if (st === 4) { v.className = "verdict no"; v.innerHTML = `Refused — nothing changed on the machine<small>${esc(s.reason)}</small>`; }
  else if (st === 2 || st === 3) { v.className = "verdict ok"; v.innerHTML = st === 3 ? `Guardian: accept · now in shadow<small>${esc(s.reason)}</small>` : "Guardian checking…"; }
  else v.className = "verdict";
  // checks table
  if (st >= 2) {
    const p = (x) => (x < 0 ? "—" : Math.round(100 * x) + "%");
    const rows = [["", "before", "after"]];
    const names = ["normal", "inner race", "ball (new)", "outer race"];
    for (let c = 0; c < 4; c++) rows.push([`${names[c]} · audit memory`, p(s.audit_old[c]), p(s.audit_new[c])]);
    rows.push(["ball · held-out lesson cases (5-fold)", "0%", p(s.cv[2])]);
    $("checks").innerHTML = rows.map((r, i) => i === 0 ? `<div class="h">check</div><div class="h">before</div><div class="h">after</div>`
      : `<div>${r[0]}</div><div class="v">${r[1]}</div><div class="v ${r[2] !== "—" && r[1] !== "—" && parseInt(r[2]) + 5 < parseInt(r[1]) ? "bad" : ""}">${r[2]}</div>`).join("");
  }
}

function esc(s) { return String(s).replace(/[&<>]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;" })[c]); }

function realtime(L) {
  const c = L.ctl;
  sparkCtl.push(c.last_late_us);
  if (sparkCtl.length > 130) sparkCtl.shift();
  $("ctl-p99").textContent = c.p99_late_us + " µs";
  const rate = lastT && L.t > lastT ? Math.round((c.n - lastCtlN) / (L.t - lastT)) : 1000;
  lastT = L.t; lastCtlN = c.n;
  $("ctl-sub").textContent = `${c.n.toLocaleString()} ticks · ${rate} Hz · missed ${c.miss} · worst ${c.max_late_us} µs · exec ${c.last_us} µs`;
  const cv = $("spark-ctl"), g = cv.getContext("2d"), W = cv.width, H = cv.height;
  g.clearRect(0, 0, W, H);
  const mx = Math.max(200, ...sparkCtl);
  g.strokeStyle = "#2a3441"; g.beginPath(); g.moveTo(0, H - 1); g.lineTo(W, H - 1); g.stroke();
  g.strokeStyle = "#3ddc97"; g.lineWidth = 1.5; g.beginPath();
  sparkCtl.forEach((v, i) => { const x = (i / 129) * W, y = H - 2 - (v / mx) * (H - 6); i ? g.lineTo(x, y) : g.moveTo(x, y); });
  g.stroke();
  const ms = L.infer.last_us / 1000;
  $("inf-ms").textContent = ms.toFixed(ms < 10 ? 1 : 0) + " ms";
  $("inf-bar").style.width = Math.min(100, (ms / 341.3) * 100) + "%";
  $("inf-txt").textContent = `${L.infer.n} windows · ${L.infer.miss} missed`;
  const s = L.learn;
  $("learn-cpu").textContent = s.state === 1 ? `learning… step ${s.step}/${s.steps}` : s.cpu_us ? `last lesson: ${(s.cpu_us / 1000).toFixed(0)} ms CPU · ${(s.wall_ms / 1000).toFixed(1)} s wall` : "idle";
  $("restarts").textContent = L.restarts.reduce((a, b) => a + b, 0);
  $("hog").classList.toggle("on", !!L.hog);
}

const KIND = { 0: "info", 1: "lesson", 2: "learn", 3: "verdict", 4: "shadow", 5: "promote", 6: "rollback", 7: "attack", 8: "restart", 9: "budget" };
function events(evs) {
  const ul = $("events");
  for (const e of evs) {
    const li = document.createElement("li");
    li.className = "k" + e.k + (e.k === 3 && e.c !== 0 ? " k7" : "");
    if (e.k === 3 && e.c === 0) li.className = "k6";
    if (e.k === 5) li.className = "k5";
    li.innerHTML = `<em>${e.t.toFixed(1)}s</em>${esc(e.x)}`;
    ul.prepend(li);
  }
  while (ul.children.length > 80) ul.lastChild.remove();
}

function onLine(L) {
  if (L.link) { setLink(L.link === "up"); return; }
  if (L.history) {
    recs.push(...L.history.recs);
    events(L.history.events);
    if (L.accel) $("accel").textContent = L.accel;
    replay = L.accel === "recorded" || STATIC;
    if (replay) document.querySelectorAll("button[data-cmd]").forEach((b) => (b.disabled = true));
    return;
  }
  setLink(true);
  for (const r of L.recs) recs.push(r);
  if (recs.length > 2000) recs.splice(0, recs.length - 2000);
  $("uptime").textContent = `t = ${L.t.toFixed(0)} s`;
  $("rpm").textContent = `${L.rpm} rpm`;
  $("scenario").textContent = L.scenario < 0 ? "machine: automatic cycle of bearing states (CWRU recordings, 1772/1797 rpm)" : `machine: ${NAMES[L.scenario]}`;
  cell.setJoints(L.joints);
  const last = recs[recs.length - 1];
  if (last) {
    const d = $("diag").querySelector("b");
    d.textContent = NAMES[last.pred];
    d.style.color = COLORS[last.pred];
    cell.setStatus(COLORS[last.pred]);
  }
  drawLanes(!!L.shadow);
  kpis(L);
  lineage(L);
  pipeline(L);
  realtime(L);
  events(L.events);
}
