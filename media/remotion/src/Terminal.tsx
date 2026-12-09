import React from 'react'
import { AbsoluteFill, useCurrentFrame, useVideoConfig } from 'remotion'
import { C, MONO, SANS, clamp01, clean, easeOut } from './theme'

/** One terminal line: a typed command (`cmd`) or output that appears at time `t` (segment seconds). */
export type TermLine = { t: number; text: string; cmd?: boolean; typeDur?: number }
/** A line to emphasise while the voice talks about it, with a short note shown beside the window. */
export type Highlight = { match: string; from: number; to: number; color: string; note: string; sub?: string }

const ROWS = 22
const LH = 34
const COLS = 86
const rowsOf = (l: TermLine) => Math.max(1, Math.ceil((clean(l.text).length + (l.cmd ? 2 : 0)) / COLS))

export const Terminal: React.FC<{
  title: string
  lines: TermLine[]
  highlights?: Highlight[]
  badge?: (t: number) => React.ReactNode
  header: React.ReactNode
  side?: (t: number) => React.ReactNode
}> = ({ title, lines, highlights = [], badge, header, side }) => {
  const frame = useCurrentFrame()
  const { fps } = useVideoConfig()
  const t = frame / fps
  const shown = lines.filter((l) => l.t <= t)
  // Smooth scroll: the window keeps the last ROWS lines, sliding up as new ones arrive.
  const used = shown.reduce((n, l) => n + rowsOf(l), 0)
  const last = shown[shown.length - 1]
  const slide = last ? easeOut((t - last.t) / 0.12) : 1
  const overflow = Math.max(0, used - ROWS)
  const before = Math.max(0, used - (last ? rowsOf(last) : 0) - ROWS)
  const scroll = (before + (overflow - before) * slide) * LH
  const intro = easeOut(t / 0.6)
  const active = highlights.filter((h) => t >= h.from && t <= h.to)

  return (
    <AbsoluteFill style={{ background: `radial-gradient(1200px 700px at 30% 40%, #0b1a2b 0%, ${C.bg} 70%)`, fontFamily: SANS }}>
      <Grid />
      <div style={{ position: 'absolute', left: 90, top: 70, right: 90, color: C.txt, opacity: intro }}>{header}</div>
      <div
        style={{
          position: 'absolute', left: 90, top: 205, width: 1180, height: 840, borderRadius: 18, overflow: 'hidden',
          background: 'rgba(6, 12, 20, 0.92)', border: `1px solid ${C.line}`,
          boxShadow: '0 30px 80px rgba(0,0,0,0.55), 0 0 0 1px rgba(255,255,255,0.03) inset',
          transform: `translateY(${(1 - intro) * 30}px)`, opacity: intro,
        }}
      >
        <div style={{ height: 46, display: 'flex', alignItems: 'center', gap: 9, padding: '0 18px', borderBottom: `1px solid ${C.line}`, background: 'rgba(255,255,255,0.025)' }}>
          {['#ff5f57', '#febc2e', '#28c840'].map((c) => <div key={c} style={{ width: 13, height: 13, borderRadius: 7, background: c, opacity: 0.85 }} />)}
          <div style={{ flex: 1, textAlign: 'center', color: C.dim, fontSize: 17, fontFamily: MONO, marginRight: 60 }}>{title}</div>
        </div>
        <div style={{ position: 'absolute', top: 64, left: 26, right: 26, bottom: 18, overflow: 'hidden' }}>
          <div style={{ transform: `translateY(${-scroll}px)` }}>
            {shown.map((l, i) => {
              const k = easeOut((t - l.t) / 0.18)
              const h = active.find((x) => clean(l.text).includes(x.match) && shown.slice(i + 1).filter((o) => clean(o.text).includes(x.match)).length < 3)
              let text = clean(l.text)
              if (l.cmd) {
                const n = Math.floor(text.length * clamp01((t - l.t) / (l.typeDur ?? 0.8)))
                text = text.slice(0, n)
              }
              const typing = l.cmd && t - l.t < (l.typeDur ?? 0.8)
              const hk = h ? easeOut((t - h.from) / 0.3) * (1 - easeOut((t - h.to + 0.3) / 0.3)) : 0
              return (
                <div
                  key={i}
                  style={{
                    height: LH * rowsOf(l), lineHeight: `${LH}px`, fontFamily: MONO, fontSize: 21, whiteSpace: 'pre-wrap', wordBreak: 'break-all', position: 'relative',
                    color: l.cmd ? C.txt : h ? '#ffffff' : '#b9c8d8', opacity: l.cmd ? 1 : 0.35 + 0.65 * k,
                  }}
                >
                  {hk > 0 && (
                    <div style={{ position: 'absolute', left: -10, right: -10, top: 1, bottom: 1, borderRadius: 6, background: h!.color, opacity: 0.16 * hk, boxShadow: `0 0 24px ${h!.color}` }} />
                  )}
                  {hk > 0 && <div style={{ position: 'absolute', left: -10, top: 3, bottom: 3, width: 4, borderRadius: 2, background: h!.color, opacity: hk }} />}
                  <span style={{ position: 'relative' }}>
                    {l.cmd && <span style={{ color: C.green }}>$ </span>}
                    {text}
                    {typing && <span style={{ background: C.txt, color: C.txt }}>▌</span>}
                  </span>
                </div>
              )
            })}
            {(!last || !last.cmd || t - last.t >= (last.typeDur ?? 0.8)) && Math.floor(t * 2) % 2 === 0 && (
              <div style={{ height: LH, fontFamily: MONO, fontSize: 21, color: C.dim }}>▌</div>
            )}
          </div>
        </div>
        {badge && (
          <div style={{ position: 'absolute', top: 7, right: 16, fontFamily: MONO, fontSize: 15, color: C.dim, background: 'rgba(3,6,11,0.85)', padding: '6px 12px', borderRadius: 8, border: `1px solid ${C.line}` }}>
            {badge(t)}
          </div>
        )}
      </div>
      <div style={{ position: 'absolute', left: 1310, top: 205, width: 520 }}>
        {side?.(t)}
        {highlights.map((h, i) => {
          const k = easeOut((t - h.from) / 0.35) * (1 - easeOut((t - h.to) / 0.35))
          if (k <= 0) return null
          return (
            <div key={i} style={{ marginBottom: 18, opacity: k, transform: `translateX(${(1 - k) * 24}px)`, padding: '18px 22px', borderRadius: 14, background: C.panel, border: `1px solid ${h.color}55`, boxShadow: `0 0 30px ${h.color}22` }}>
              <div style={{ fontSize: 30, fontWeight: 700, color: h.color, letterSpacing: -0.3 }}>{h.note}</div>
              {h.sub && <div style={{ whiteSpace: 'pre-line', marginTop: 8, fontSize: 20, color: C.dim, fontFamily: MONO, lineHeight: 1.4 }}>{h.sub}</div>}
            </div>
          )
        })}
      </div>
    </AbsoluteFill>
  )
}

export const Grid: React.FC = () => (
  <AbsoluteFill
    style={{
      backgroundImage: `linear-gradient(${C.line} 1px, transparent 1px), linear-gradient(90deg, ${C.line} 1px, transparent 1px)`,
      backgroundSize: '64px 64px', opacity: 0.18,
      maskImage: 'radial-gradient(1200px 800px at 50% 50%, black, transparent)',
    }}
  />
)
