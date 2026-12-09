// Shots of the Plastica dashboard (static build, replaying sessions/demo_tcg.jsonl recorded on QNX) for the demo
// video, rendered frame by frame by frames.mjs. Times are video seconds from media/edit.json; `session` maps them
// to seconds of the recorded QNX session; `view` is a camera over the dashboard (centre x, y and scale).
const BASE = process.env.DASH_URL ?? 'http://localhost:4174'

const ease = (x) => (x < 0.5 ? 4 * x * x * x : 1 - Math.pow(-2 * x + 2, 3) / 2)
const lerp = (a, b, k) => a + (b - a) * k
function track(keys, easing = ease) {
  return (t) => {
    if (t <= keys[0][0]) return keys[0][1]
    for (let i = 1; i < keys.length; i++) {
      const [t1, v1] = keys[i]
      const [t0, v0] = keys[i - 1]
      if (t <= t1) {
        const k = easing((t - t0) / (t1 - t0))
        if (typeof v0 === 'number') return lerp(v0, v1, k)
        const o = {}
        for (const key of Object.keys(v0)) o[key] = lerp(v0[key], v1[key], k)
        return o
      }
    }
    return keys[keys.length - 1][1]
  }
}
const linear = (keys) => track(keys, (x) => x)
const V = (x, y, s) => ({ x, y, s })
const FULL = V(960, 540, 1)

function dash({ start, end, session, view }) {
  const at = linear(session)
  const viewAt = track(view)
  let last = ''
  return {
    url: `${BASE}/?t=${session[0][1] - 0.01}&capture`,
    seconds: end - start,
    async setup() {
      last = ''
    },
    async frame(page, f, fps) {
      const t = start + f / fps
      const v = viewAt(t)
      // Keep the view inside the page: the visible half-size shrinks with the scale.
      const hw = 960 / v.s, hh = 540 / v.s
      const x = Math.min(1920 - hw, Math.max(hw, v.x)), y = Math.min(1080 - hh, Math.max(hh, v.y))
      const tr = v.s === 1 ? '' : `translate(${(960 - x * v.s).toFixed(2)}px, ${(540 - y * v.s).toFixed(2)}px) scale(${v.s.toFixed(4)})`
      const change = tr !== last
      last = tr
      await page.evaluate(([s, tr, change]) => {
        window.__plastica.seek(s)
        if (change) {
          const r = document.documentElement.style
          r.transformOrigin = '0 0'
          r.transform = tr
        }
      }, [at(t), tr, change])
    },
  }
}

const LANES = V(420, 915, 1.9)
const LANES_KPI = V(372, 955, 1.6)
const PIPE = V(1030, 430, 1.45)
const LEARNER = V(1618, 300, 1.75)
const GUARD = V(1030, 745, 1.7)
const LINEAGE = V(1030, 150, 1.9)
const ATTACKS = V(1325, 650, 1.22)
const RT = V(1618, 420, 1.45)

const shots = {}

// 0:00 to 1:23.6 — the factory model misses ball faults; a lesson, the guardian, shadow, promotion; the budget.
shots.learn = dash({
  start: 0, end: 83.6,
  session: [[0, 7.4], [12.3, 30], [19.8, 45], [22.76, 57.9], [23.8, 58.42], [35.7, 58.86], [38.7, 58.88], [40.0, 58.95],
    [48.5, 59.0], [54.9, 64.9], [58.6, 65.18], [64, 80], [68.3, 95], [71.27, 100], [79.1, 110], [83.6, 112.5]],
  view: [
    [0, FULL], [5.6, FULL], [8.6, LANES], [12.3, LANES], [14.5, LANES_KPI], [19.8, LANES_KPI], [22.4, FULL], [24.0, PIPE],
    [29.6, PIPE], [31.4, LEARNER], [36.2, LEARNER], [38.4, GUARD], [48.0, GUARD], [50.0, V(420, 925, 1.8)], [55.0, V(420, 925, 1.8)],
    [57.4, LINEAGE], [61.0, LINEAGE], [62.8, LANES_KPI], [66.0, LANES_KPI], [67.4, LINEAGE], [69.0, LINEAGE], [70.6, FULL],
    [72.2, RT], [79.4, RT], [82.6, FULL], [83.6, FULL],
  ],
})

// 1:23.6 to 1:58.3 — the attacks: poison, mislabel, corruption, a runaway learner; then kill inferd and burn every CPU.
shots.attack = dash({
  start: 83.6, end: 118.3,
  session: [[83.6, 112.5], [86.0, 112.7], [86.6, 112.85], [87.6, 115.05], [88.3, 117.35], [89.2, 119.55], [90.2, 121.85],
    [92.9, 123.65], [94.8, 126.05], [96.5, 127.7], [102.4, 147.0], [103.2, 147.7], [105.58, 150], [106.6, 151.95],
    [107.6, 152.1], [110.9, 161.9], [111.6, 162.2], [118.3, 185]],
  view: [
    [83.6, FULL], [85.6, ATTACKS], [95.6, ATTACKS], [97.4, V(1618, 560, 1.5)], [104.8, V(1618, 560, 1.5)],
    [106.2, V(1618, 470, 1.35)], [111.0, V(1618, 470, 1.35)], [113.0, FULL], [118.3, FULL],
  ],
})

export default shots
