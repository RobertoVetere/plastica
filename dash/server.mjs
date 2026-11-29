// Plastica dashboard server.
//   node server.mjs                       bridge to the QNX target at 127.0.0.1:7777, serve dist/ on :8080
//   node server.mjs --qnx HOST:PORT       another target (e.g. a Raspberry Pi running Plastica)
//   node server.mjs --record FILE.jsonl   also record every telemetry line (for replays and the video)
//   node server.mjs --replay FILE.jsonl   no device: replay a recording at its original pace
// The browser talks WebSocket to this server; this server talks the device's line-based TCP protocol.
import fs from "node:fs";
import http from "node:http";
import net from "node:net";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { WebSocketServer } from "ws";

const here = path.dirname(fileURLToPath(import.meta.url));
const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
const [qhost, qport] = arg("--qnx", "127.0.0.1:7777").split(":");
const port = +arg("--port", "8080");
const replay = arg("--replay", null);
const record = arg("--record", null);
const root = path.join(here, "dist");
const types = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".dae": "model/vnd.collada+xml",
  ".svg": "image/svg+xml", ".png": "image/png", ".json": "application/json", ".txt": "text/plain", ".woff2": "font/woff2" };

const server = http.createServer((req, res) => {
  let p = decodeURIComponent(new URL(req.url, "http://x").pathname);
  if (p === "/") p = "/index.html";
  const f = path.join(root, path.normalize(p));
  if (!f.startsWith(root) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { res.writeHead(404); return res.end("not found"); }
  res.writeHead(200, { "content-type": types[path.extname(f)] || "application/octet-stream" });
  fs.createReadStream(f).pipe(res);
});
const wss = new WebSocketServer({ server, path: "/ws" });
const clients = new Set();
const out = record ? fs.createWriteStream(record, { flags: "a" }) : null;
// late-joining browsers get the recent history (events and windows) so the page is never empty
const history = { recs: [], events: [] };
const remember = (line) => {
  try {
    const j = JSON.parse(line);
    if (j.recs) history.recs.push(...j.recs);
    if (j.events) history.events.push(...j.events);
    history.recs = history.recs.slice(-200);
    history.events = history.events.slice(-120);
  } catch {}
};
const accel = arg("--accel", replay ? "recorded" : "");
const broadcast = (line) => { remember(line); for (const c of clients) if (c.readyState === 1) c.send(line); };
let device = null;

if (replay) {
  const lines = fs.readFileSync(replay, "utf8").split("\n").filter(Boolean);
  let i = 0;
  const tick = () => {
    if (!lines.length) return;
    const line = lines[i % lines.length];
    broadcast(line);
    i++;
    setTimeout(tick, 100);
  };
  tick();
  console.log(`replaying ${lines.length} telemetry lines from ${replay}`);
} else {
  const connect = () => {
    const s = net.connect(+qport, qhost);
    let buf = "";
    s.on("connect", () => { device = s; console.log(`connected to Plastica on QNX at ${qhost}:${qport}`); broadcast(JSON.stringify({ link: "up" })); });
    s.on("data", (d) => {
      buf += d.toString();
      let k;
      while ((k = buf.indexOf("\n")) >= 0) {
        const line = buf.slice(0, k);
        buf = buf.slice(k + 1);
        if (out) out.write(line + "\n");
        broadcast(line);
      }
    });
    const retry = () => { if (device === s) device = null; broadcast(JSON.stringify({ link: "down" })); setTimeout(connect, 1000); };
    s.on("error", () => {});
    s.on("close", retry);
  };
  connect();
}

wss.on("connection", (ws) => {
  clients.add(ws);
  ws.send(JSON.stringify({ history, accel }));
  ws.on("message", (m) => {
    const cmd = m.toString().trim();
    if (!/^(teach( honest| poison| mislabel| runaway| corrupt)?|rollback|scenario \w+|hog (on|off)|kill (inferd|learnd))$/.test(cmd)) return;
    if (device) device.write(cmd + "\n");
    console.log("command:", cmd);
  });
  ws.on("close", () => clients.delete(ws));
});
server.listen(port, () => console.log(`dashboard on http://localhost:${port}`));
