import { staticFile } from 'remotion'

export const C = {
  bg: '#03060b',
  panel: 'rgba(12, 22, 34, 0.86)',
  line: 'rgba(120, 190, 255, 0.16)',
  txt: '#e6f1ff',
  dim: '#8aa0b8',
  green: '#39ff9c',
  cyan: '#4cc9ff',
  warn: '#ffb020',
  red: '#ff4d6d',
  violet: '#a78bfa',
}

export const SANS = 'Inter, system-ui, sans-serif'
export const MONO = '"JetBrains Mono", ui-monospace, monospace'

/** Font faces from @fontsource, copied to public/fonts by render.mjs. */
export const fontCss = `
${[400, 500, 600, 700, 800]
  .map((w) => `@font-face{font-family:Inter;font-weight:${w};src:url(${staticFile(`fonts/inter-latin-${w}-normal.woff2`)}) format('woff2')}`)
  .join('\n')}
${[400, 500, 700]
  .map((w) => `@font-face{font-family:"JetBrains Mono";font-weight:${w};src:url(${staticFile(`fonts/jetbrains-mono-latin-${w}-normal.woff2`)}) format('woff2')}`)
  .join('\n')}
`

export const clamp01 = (x: number) => Math.max(0, Math.min(1, x))
export const easeOut = (x: number) => 1 - Math.pow(1 - clamp01(x), 3)
export const easeInOut = (x: number) => {
  const t = clamp01(x)
  return t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2
}
/** Strips terminal control sequences from a captured console line. */
export const clean = (s: string) => s.replace(/\x1b\[[0-9;?]*[A-Za-z]/g, '').replace(/[\x00-\x08\x0b-\x1f]/g, '')
