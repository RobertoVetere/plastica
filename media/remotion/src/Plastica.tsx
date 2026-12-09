import React from 'react'
import { AbsoluteFill, useCurrentFrame, useVideoConfig } from 'remotion'
import qnxConsole from './data/qnx-console.json'
import { Grid, Terminal, type Highlight, type TermLine } from './Terminal'
import { C, MONO, SANS, easeInOut, easeOut } from './theme'

const P = { green: '#3ddc97', violet: '#b388ff', orange: '#ff9f43', red: '#ff5d73', blue: '#5aa9ff' }
const useT = () => {
  const frame = useCurrentFrame()
  const { fps } = useVideoConfig()
  return frame / fps
}
const fade = (t: number, a: number, b: number, d = 0.45) => easeOut((t - a) / d) * (1 - easeOut((t - b) / d))
const BG = `radial-gradient(1400px 800px at 50% 30%, #121a26 0%, #07090d 72%)`

// ---------------------------------------------------------------- 1:58.3 — offline results (README)
export const RESULTS_SECONDS = 136.0 - 118.3
export const Results: React.FC = () => {
  const t = useT()
  const partA = 1 - easeInOut((t - 10.6) / 0.7)
  const num = (to: number, a: number, d: number, dec = 1) => (to * easeOut((t - a) / d)).toFixed(dec)
  const bar = (label: string, from: number, to: number, a: number, color: string, unit = '%') => {
    const k = easeOut((t - a) / 1.6)
    const v = from + (to - from) * k
    return (
      <div style={{ marginBottom: 30, opacity: easeOut((t - a + 0.4) / 0.4) }}>
        <div style={{ display: 'flex', alignItems: 'baseline', fontSize: 26, color: C.dim }}>
          {label}
          <span style={{ marginLeft: 'auto', fontSize: 64, fontWeight: 800, color, fontVariantNumeric: 'tabular-nums', letterSpacing: -1.5 }}>{v.toFixed(1)}{unit}</span>
        </div>
        <div style={{ position: 'relative', height: 18, borderRadius: 9, background: 'rgba(255,255,255,0.06)', marginTop: 8 }}>
          <div style={{ position: 'absolute', left: 0, top: 0, bottom: 0, width: `${from}%`, borderRadius: 9, background: 'rgba(255,255,255,0.18)' }} />
          <div style={{ position: 'absolute', left: 0, top: 0, bottom: 0, width: `${v}%`, borderRadius: 9, background: color, boxShadow: `0 0 18px ${color}88` }} />
        </div>
        <div style={{ fontSize: 18, color: C.dim, marginTop: 8, fontFamily: MONO }}>factory model {from.toFixed(1)}{unit} → after a 20-window lesson</div>
      </div>
    )
  }
  return (
    <AbsoluteFill style={{ background: BG, fontFamily: SANS, color: C.txt }}>
      <Grid />
      {partA > 0 && (
        <AbsoluteFill style={{ padding: '0 120px 40px', justifyContent: 'center', opacity: partA }}>
          <div style={{ fontSize: 18, letterSpacing: 4, color: P.green, fontWeight: 600 }}>PUBLIC BEARING DATA (CWRU) · THE SAME C CODE THAT RUNS ON QNX</div>
          <div style={{ fontSize: 56, fontWeight: 800, letterSpacing: -1.2, marginTop: 10, opacity: easeOut(t / 0.5) }}>A fault the factory never saw, at speeds never trained on</div>
          <div style={{ display: 'flex', gap: 80, marginTop: 60 }}>
            <div style={{ flex: 1.3 }}>
              {bar('Ball faults detected (1772/1797 rpm)', 0, 74.6, 0.9, P.violet)}
              {bar('Balanced accuracy, 4 classes', 74.4, 91.2, 2.6, P.blue)}
            </div>
            <div style={{ flex: 1 }}>
              <div style={{ opacity: easeOut((t - 5.4) / 0.5), padding: '26px 30px', borderRadius: 16, background: C.panel, border: `1px solid ${P.green}44` }}>
                <div style={{ fontSize: 22, color: C.dim }}>False alarms on healthy windows</div>
                <div style={{ fontSize: 96, fontWeight: 800, color: P.green, letterSpacing: -2 }}>0 / 43</div>
              </div>
              <div style={{ opacity: easeOut((t - 6.6) / 0.5), marginTop: 24, padding: '22px 30px', borderRadius: 16, background: C.panel, border: `1px solid ${C.line}`, fontSize: 21, color: C.dim, lineHeight: 1.5 }}>
                Five draws of the lesson · protocol frozen before the final run · guardian accepted 5 of 5 ·
                ± {num(6.8, 6.6, 0.8)} points across draws
              </div>
            </div>
          </div>
        </AbsoluteFill>
      )}
      {t > 10.5 && (
        <AbsoluteFill style={{ padding: '0 120px 40px', justifyContent: 'center', opacity: easeOut((t - 10.8) / 0.6) }}>
          <div style={{ fontSize: 18, letterSpacing: 4, color: P.green, fontWeight: 600 }}>SAME LEARNER AND GUARDIAN · A DIFFERENT MACHINE (UCI HAR)</div>
          <div style={{ fontSize: 56, fontWeight: 800, letterSpacing: -1.2, marginTop: 10 }}>A wearable care monitor learns “lying down”</div>
          <div style={{ display: 'flex', gap: 80, marginTop: 70, alignItems: 'center' }}>
            <div style={{ flex: 1.3 }}>{bar('Lying down recognised, people never seen', 0, 98.7, 11.4, P.violet)}</div>
            <div style={{ flex: 1, opacity: easeOut((t - 13.2) / 0.5), padding: '26px 30px', borderRadius: 16, background: C.panel, border: `1px solid ${P.red}55` }}>
              <div style={{ fontSize: 64, fontWeight: 800, color: P.red }}>3 of 5</div>
              <div style={{ fontSize: 22, color: C.dim, lineHeight: 1.45 }}>candidates got worse at something they already knew, and the guardian refused them</div>
            </div>
          </div>
          <div style={{ marginTop: 40, fontSize: 22, color: C.dim, opacity: easeOut((t - 14.6) / 0.5) }}>Only the 16 input features change between the two domains.</div>
        </AbsoluteFill>
      )}
    </AbsoluteFill>
  )
}

// ---------------------------------------------------------------- 2:16 — the real QNX boot, then the architecture
type Row = { t: number; line: string }
export const QNX_SECONDS = 153.6 - 136.0
export const QnxArch: React.FC = () => {
  const t = useT()
  const toArch = 8.6
  return (
    <AbsoluteFill style={{ background: '#07090d' }}>
      {t < toArch + 0.8 && (
        <AbsoluteFill style={{ opacity: 1 - easeInOut((t - toArch) / 0.7) }}>
          <QnxBoot />
        </AbsoluteFill>
      )}
      {t > toArch && <Architecture t={t - toArch} />}
    </AbsoluteFill>
  )
}

const QnxBoot: React.FC = () => {
  const rows = (qnxConsole as Row[]).filter((r) => r.line.trim() !== '')
  const exec = 0.9
  const first = rows.find((r) => r.line.includes('Starting Plastica'))!.t
  // The QEMU boot up to "Starting Plastica" is fast-forwarded (badge says by how much); Plastica's own lines play in real time.
  const ffEnd = 2.2, speed = first / (ffEnd - exec)
  const map = (r: number) => (r <= first ? exec + r / speed : ffEnd + (r - first))
  const lines: TermLine[] = [
    { t: 0.1, text: 'tools/qnx-run.sh && tail -f qnx/vm/output/console.log', cmd: true, typeDur: exec - 0.15 },
    { t: exec + 0.03, text: 'QNX booting (accel: -cpu max); console: /home/claude/plastica/qnx/vm/output/console.log' },
    ...rows.map((r) => ({ t: map(r.t) + 0.05, text: r.line })),
  ]
  const hl: Highlight[] = [
    { match: 'guardiand: active', from: 2.5, to: 8.6, color: P.green, note: 'Message passing', sub: 'lessons and candidates travel only\nthrough MsgSend / MsgReply' },
    { match: 'learnd: uid 1000', from: 3.2, to: 8.6, color: P.violet, note: 'Sporadic scheduling · locked abilities', sub: 'SCHED_SPORADIC 12→5, 4 ms per 20 ms\nprocmgr_ability() deny + lock' },
    { match: 'ctl: /dev/plastica', from: 5.6, to: 8.6, color: P.blue, note: 'Resource manager', sub: 'cat /dev/plastica · echo teach' },
    { match: 'superd: starting', from: 7.0, to: 8.6, color: P.orange, note: 'Supervisor', sub: 'starts and restarts all six' },
  ]
  return (
    <Terminal
      title="plastica — bash"
      lines={lines}
      highlights={hl}
      badge={(t) => (t > exec && t < ffEnd ? <span style={{ color: C.warn }}>⏩ ×{speed.toFixed(0)} · QEMU boot (TCG)</span> : t >= ffEnd ? 'real time ×1' : 'host terminal')}
      header={
        <div>
          <div style={{ fontSize: 18, letterSpacing: 4, color: P.green, fontWeight: 600 }}>RUNS ON QNX OS 8.0</div>
          <div style={{ fontSize: 46, fontWeight: 800, letterSpacing: -1, marginTop: 6 }}>Six QNX processes</div>
          <div style={{ fontSize: 20, color: C.dim, marginTop: 4 }}>Real boot in QEMU · image built with mkqnximage · console lines as captured</div>
        </div>
      }
    />
  )
}

const Architecture: React.FC<{ t: number }> = ({ t }) => {
  const box = (x: number, y: number, w: number, h: number, a: number, color: string, title: string, sub: string, dashed = false) => {
    const k = easeOut((t - a) / 0.5)
    return (
      <g opacity={k} transform={`translate(0 ${(1 - k) * 12})`}>
        <rect x={x} y={y} width={w} height={h} rx={14} fill="rgba(14,20,30,0.95)" stroke={color} strokeOpacity={0.85} strokeWidth={2} strokeDasharray={dashed ? '10 7' : undefined} />
        <text x={x + 20} y={y + 38} fill={C.txt} fontSize={25} fontWeight={700} fontFamily={SANS}>{title}</text>
        {sub.split('\n').map((l, i) => <text key={i} x={x + 20} y={y + 68 + i * 24} fill={C.dim} fontSize={17} fontFamily={MONO}>{l}</text>)}
      </g>
    )
  }
  const link = (d: string, len: number, a: number, color: string, label?: string, lx = 0, ly = 0) => {
    const k = easeOut((t - a) / 0.6)
    return (
      <g>
        <path d={d} fill="none" stroke={color} strokeWidth={3} strokeDasharray={len} strokeDashoffset={len * (1 - k)} strokeLinecap="round" />
        {label && <text x={lx} y={ly} fill={color} fontSize={17} fontFamily={MONO} opacity={easeOut((t - a - 0.4) / 0.3)}>{label}</text>}
      </g>
    )
  }
  const cage = easeOut((t - 2.2) / 0.8)
  const safe = easeOut((t - 4.6) / 0.7)
  const per = 2 * (560 + 330)
  return (
    <AbsoluteFill style={{ background: BG, fontFamily: SANS, color: C.txt, opacity: easeOut(t / 0.6) }}>
      <Grid />
      <div style={{ position: 'absolute', left: 110, top: 64, fontSize: 18, letterSpacing: 4, color: P.green, fontWeight: 600 }}>HOW IT WORKS · QNX OS 8.0</div>
      <svg width={1920} height={1080} style={{ position: 'absolute', inset: 0 }}>
        {box(110, 150, 470, 150, 0.0, P.green, 'plantd', '1 kHz joint control · FIFO 70\nvibration window · FIFO 65')}
        {box(110, 360, 470, 150, 0.15, P.blue, 'inferd', 'physics features + active model\n(+ shadow) · FIFO 50')}
        {box(730, 150, 470, 120, 0.3, C.dim, 'shared memory', 'model slots · ring · stats')}
        {box(730, 360, 470, 180, 0.45, P.green, 'guardiand', 'model store · audit memory\nverdict · shadow · promotion\nFIFO 40')}
        {box(110, 600, 470, 120, 0.6, P.blue, 'plastica-ctl', '/dev/plastica · TCP telemetry')}
        {box(110, 790, 470, 120, 0.75, P.orange, 'superd', 'starts and restarts all')}
        {box(1350, 400, 470, 180, 0.9, P.violet, 'learnd · the learner', 'qnxuser · SCHED_SPORADIC 12→5\nabilities denied and locked\nno shared memory')}
        {link('M 580 225 L 730 210', 160, 1.0, C.dim)}
        {link('M 345 300 L 345 360', 60, 1.05, P.green, 'pulse per window', 360, 338)}
        {link('M 580 435 C 650 435, 660 260, 730 240', 260, 1.15, P.blue, 'one slot index per window', 600, 330)}
        {link('M 965 360 L 965 270', 90, 1.3, P.green, 'one atomic store', 980, 322)}
        {link('M 1200 440 L 1350 440', 150, 1.5, P.violet, 'MsgSend lesson', 1212, 428)}
        {link('M 1350 520 L 1200 520', 150, 1.7, P.violet, 'candidate (reply)', 1212, 550)}
        {link('M 580 660 C 660 660, 660 500, 730 480', 260, 1.8, P.blue, 'MsgSend commands', 600, 610)}
        <g opacity={cage}>
          <rect x={1310} y={330} width={560} height={330} rx={26} fill={`rgba(255,93,115,${0.06 * cage})`} stroke={P.red} strokeWidth={2.5} strokeDasharray={per} strokeDashoffset={per * (1 - cage)} />
          <text x={1334} y={318} fill={P.red} fontSize={19} fontWeight={700} letterSpacing={3} fontFamily={SANS}>TREATED AS HOSTILE</text>
        </g>
      </svg>
      <div style={{ position: 'absolute', left: 1310, top: 690, width: 560 }}>
        {['The kernel enforces its CPU budget', 'It cannot raise its priority, spawn or map memory', 'Past its deadline it is killed and restarted', 'It only sees what the guardian sends it'].map((s, i) => {
          const k = easeOut((t - 2.6 - i * 0.35) / 0.4)
          return (
            <div key={i} style={{ opacity: k, transform: `translateX(${(1 - k) * 16}px)`, fontSize: 22, color: C.txt, padding: '7px 0', display: 'flex', gap: 12 }}>
              <span style={{ color: P.red }}>■</span>{s}
            </div>
          )
        })}
      </div>
      <div style={{ position: 'absolute', left: 110, bottom: 70, fontSize: 34, fontWeight: 700, opacity: safe, transform: `translateY(${(1 - safe) * 12}px)` }}>
        The operating system is what makes learning on the machine <span style={{ color: P.green }}>safe</span>.
      </div>
    </AbsoluteFill>
  )
}

// ---------------------------------------------------------------- 2:33.6 — end card
export const END_SECONDS = 162.8 - 153.6
export const EndCard: React.FC = () => {
  const t = useT()
  const k = easeOut((t - 0.5) / 0.9)
  const l1 = easeOut((t - 1.9) / 0.6)
  const l2 = easeOut((t - 3.6) / 0.6)
  const out = 1 - easeInOut((t - 7.9) / 1.2)
  return (
    <AbsoluteFill style={{ background: BG, fontFamily: SANS, color: C.txt, alignItems: 'center', justifyContent: 'center', opacity: out }}>
      <Grid />
      <div style={{ textAlign: 'center' }}>
        <div style={{ fontSize: 170, fontWeight: 800, letterSpacing: -5, opacity: k, transform: `scale(${0.96 + 0.04 * k})` }}>Plastica</div>
        <div style={{ fontSize: 40, fontWeight: 600, marginTop: 4, opacity: l1 }}>It learns on the machine.</div>
        <div style={{ fontSize: 40, fontWeight: 600, marginTop: 6, color: P.green, opacity: l2 }}>It can never make the machine worse.</div>
        <div style={{ width: 120 * easeOut((t - 4.2) / 0.8), height: 3, background: P.violet, margin: '36px auto 0', boxShadow: `0 0 16px ${P.violet}` }} />
        <div style={{ fontSize: 22, color: C.dim, marginTop: 24, opacity: easeOut((t - 4.6) / 0.6) }}>On-device learning, made safe by QNX OS 8.0</div>
        <div style={{ fontSize: 20, color: C.dim, marginTop: 10, fontFamily: MONO, opacity: easeOut((t - 4.9) / 0.6) }}>github.com/RobertoVetere/plastica</div>
      </div>
    </AbsoluteFill>
  )
}
