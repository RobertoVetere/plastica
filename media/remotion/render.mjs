// Renders the Remotion compositions to out/<id>.mp4 (H.264, 1080p60).
// usage: node render.mjs [id ...]
import { cpSync, mkdirSync } from 'node:fs'
import { join } from 'node:path'
import { bundle } from '@remotion/bundler'
import { getCompositions, renderMedia } from '@remotion/renderer'

const root = import.meta.dirname
mkdirSync(join(root, 'public/fonts'), { recursive: true })
for (const [pkg, files] of [['inter', [400, 500, 600, 700, 800].map((w) => `inter-latin-${w}-normal.woff2`)], ['jetbrains-mono', [400, 500, 700].map((w) => `jetbrains-mono-latin-${w}-normal.woff2`)]])
  for (const f of files) cpSync(join(root, `node_modules/@fontsource/${pkg}/files/${f}`), join(root, 'public/fonts', f))

const browserExecutable = process.env.CHROME ?? '/usr/bin/google-chrome'
const serveUrl = await bundle({ entryPoint: join(root, 'src/index.ts') })
const comps = await getCompositions(serveUrl, { browserExecutable })
const want = process.argv.slice(2)
for (const c of comps.filter((c) => !want.length || want.includes(c.id))) {
  const out = join(root, 'out', `${c.id}.mp4`)
  const t0 = Date.now()
  await renderMedia({
    composition: c, serveUrl, outputLocation: out, browserExecutable,
    codec: 'h264', crf: 14,
    concurrency: Number(process.env.CONCURRENCY ?? 1), muted: true,
    onProgress: ({ progress }) => process.stdout.write(`\r${c.id} ${(progress * 100).toFixed(0)}%   `),
  })
  console.log(`\n${c.id} -> ${out} (${((Date.now() - t0) / 1000).toFixed(0)} s)`)
}
