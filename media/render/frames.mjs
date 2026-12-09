// Frame-by-frame renderer: opens a page with a virtual clock, then for each video frame applies the shot's state,
// advances the clock by exactly 1/fps and grabs the frame. Frames are piped to ffmpeg (no screen recording).
// usage: node frames.mjs <shot-module.mjs> <shot-name> <out.mp4> [--from N --to M]
import { spawn } from 'node:child_process'
import { chromium } from 'playwright'

const [mod, name, out] = process.argv.slice(2)
const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? Number(process.argv[i + 1]) : d }
const shots = (await import(mod)).default
const shot = shots[name]
if (!shot) throw new Error(`no shot ${name}`)
const FPS = shot.fps ?? 60
const W = 1920, H = 1080
const total = Math.round(shot.seconds * FPS)
const from = arg('--from', 0), to = arg('--to', total)

// Virtual clock: performance.now, Date.now and requestAnimationFrame only move when the renderer says so.
const clock = `(() => {
  let now = 0, id = 0, manual = false
  const q = new Map(), base = Date.now(), realRaf = window.requestAnimationFrame.bind(window)
  performance.now = () => now
  Date.now = () => base + now
  window.requestAnimationFrame = (cb) => { q.set(++id, cb); return id }
  window.cancelAnimationFrame = (i) => q.delete(i)
  const run = () => { const cbs = [...q.values()]; q.clear(); for (const cb of cbs) cb(now) }
  const free = () => { if (manual) return; now += 1000 / 60; run(); setTimeout(free, 16) }
  setTimeout(free, 16)
  window.__manual = () => { manual = true }
  window.__advance = (dt) => { now += dt; run() }
})()`

const browser = await chromium.launch({
  executablePath: '/usr/bin/google-chrome',
  args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--hide-scrollbars'],
})
const page = await browser.newPage({ viewport: { width: W, height: H }, deviceScaleFactor: 1 })
page.on('pageerror', (e) => console.error('page error:', e.message))
await page.addInitScript(clock)
await page.goto(shot.url, { waitUntil: 'load' })
await page.waitForSelector(shot.ready ?? 'body[data-ready="1"]', { timeout: 120000, state: 'attached' })
await page.waitForTimeout(shot.settleMs ?? 4000)
if (shot.setup) await shot.setup(page)
await page.evaluate(() => window.__manual())
const cdp = await page.context().newCDPSession(page)

// --probe t1,t2,...: still frames at those video seconds (relative to the shot), for checking a shot quickly.
const probe = process.argv.indexOf('--probe')
if (probe > 0) {
  for (const ts of process.argv[probe + 1].split(',').map(Number)) {
    const f = Math.round(ts * FPS)
    for (let i = 0; i < 20; i++) {
      await shot.frame(page, f, FPS, i < 19)
      await page.evaluate((dt) => window.__advance(dt), 1000 / FPS)
    }
    await page.screenshot({ path: `${out}-${ts}.jpg`, type: 'jpeg', quality: 80 })
    console.log('probe', ts)
  }
  await browser.close()
  process.exit(0)
}
const ff = spawn('ffmpeg', ['-v', 'error', '-y', '-f', 'image2pipe', '-framerate', String(FPS), '-c:v', 'mjpeg', '-i', '-',
  '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '14', '-pix_fmt', 'yuv420p', '-r', String(FPS), out], { stdio: ['pipe', 'inherit', 'inherit'] })

// Warm-up: apply the first frame's state a few times so lazy loads and damping settle before frame 0.
for (let i = 0; i < (shot.warmup ?? 30); i++) {
  await shot.frame(page, from, FPS, true)
  await page.evaluate((dt) => window.__advance(dt), 1000 / FPS)
}
const t0 = Date.now()
for (let f = from; f < to; f++) {
  await shot.frame(page, f, FPS, false)
  await page.evaluate((dt) => window.__advance(dt), 1000 / FPS)
  const { data } = await cdp.send('Page.captureScreenshot', { format: 'jpeg', quality: 93, optimizeForSpeed: true })
  if (!ff.stdin.write(Buffer.from(data, 'base64'))) await new Promise((r) => ff.stdin.once('drain', r))
  if ((f - from) % 120 === 0) console.log(`${name} frame ${f}/${to} ${((Date.now() - t0) / Math.max(1, f - from + 1)).toFixed(0)} ms/frame`)
}
ff.stdin.end()
await new Promise((r) => ff.on('close', r))
await browser.close()
console.log('done', out)
