interface Point {
  t: number
  v: number
}

interface TrendChartProps {
  points: Point[]
  color: string
  unit: string
  label: string
}

const W = 760
const H = 300
const PAD = { top: 18, right: 16, bottom: 28, left: 52 }

// Self-contained SVG line chart (no charting dependency). Renders the last N
// non-null readings for a single metric, with a min/max y-axis, a hover-ish
// end marker, and start/end time labels. Nulls are filtered out upstream.
export default function TrendChart({ points, color, unit, label }: TrendChartProps) {
  if (points.length < 2) {
    return (
      <div className="flex h-64 items-center justify-center text-sm text-[var(--sea-ink-soft)]">
        Not enough data yet to draw a trend for {label}.
      </div>
    )
  }

  const xs = points.map((p) => p.t)
  const ys = points.map((p) => p.v)
  const tMin = Math.min(...xs)
  const tMax = Math.max(...xs)
  let yMin = Math.min(...ys)
  let yMax = Math.max(...ys)
  if (yMin === yMax) {
    const span = Math.abs(yMin) || 1
    yMin -= span * 0.1
    yMax += span * 0.1
  } else {
    const padY = (yMax - yMin) * 0.08
    yMin -= padY
    yMax += padY
  }

  const plotW = W - PAD.left - PAD.right
  const plotH = H - PAD.top - PAD.bottom

  const sx = (t: number) =>
    PAD.left + ((t - tMin) / (tMax - tMin || 1)) * plotW
  const sy = (v: number) =>
    PAD.top + (1 - (v - yMin) / (yMax - yMin || 1)) * plotH

  const linePath = points
    .map((p, i) => `${i === 0 ? 'M' : 'L'}${sx(p.t).toFixed(1)},${sy(p.v).toFixed(1)}`)
    .join(' ')

  const areaPath =
    `M${sx(points[0].t).toFixed(1)},${(PAD.top + plotH).toFixed(1)} ` +
    points
      .map((p) => `L${sx(p.t).toFixed(1)},${sy(p.v).toFixed(1)}`)
      .join(' ') +
    ` L${sx(points[points.length - 1].t).toFixed(1)},${(PAD.top + plotH).toFixed(1)} Z`

  const last = points[points.length - 1]
  const gradId = `grad-${label.replace(/[^a-z0-9]/gi, '')}`

  const yTicks = 4
  const ticks = Array.from({ length: yTicks + 1 }, (_, i) => {
    const v = yMin + ((yMax - yMin) * i) / yTicks
    return { v, y: sy(v) }
  })

  const fmtTime = (t: number) =>
    new Date(t).toLocaleString(undefined, {
      month: 'short',
      day: 'numeric',
      hour: '2-digit',
      minute: '2-digit',
    })

  return (
    <svg
      viewBox={`0 0 ${W} ${H}`}
      className="h-auto w-full"
      role="img"
      aria-label={`${label} trend`}
      preserveAspectRatio="xMidYMid meet"
    >
      <defs>
        <linearGradient id={gradId} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stopColor={color} stopOpacity="0.28" />
          <stop offset="100%" stopColor={color} stopOpacity="0" />
        </linearGradient>
      </defs>

      {ticks.map((tk, i) => (
        <g key={i}>
          <line
            x1={PAD.left}
            x2={W - PAD.right}
            y1={tk.y}
            y2={tk.y}
            stroke="var(--line)"
            strokeWidth={1}
            strokeDasharray={i === 0 ? undefined : '3 4'}
          />
          <text
            x={PAD.left - 8}
            y={tk.y + 3}
            textAnchor="end"
            fontSize="10"
            fill="var(--sea-ink-soft)"
          >
            {tk.v.toFixed(unit === '°C' || unit === '%' ? 1 : 0)}
          </text>
        </g>
      ))}

      <path d={areaPath} fill={`url(#${gradId})`} />
      <path
        d={linePath}
        fill="none"
        stroke={color}
        strokeWidth={2}
        strokeLinejoin="round"
        strokeLinecap="round"
      />

      <circle cx={sx(last.t)} cy={sy(last.v)} r={4} fill={color} />
      <circle
        cx={sx(last.t)}
        cy={sy(last.v)}
        r={7}
        fill={color}
        fillOpacity={0.22}
      />

      <text
        x={PAD.left}
        y={H - 8}
        fontSize="10"
        fill="var(--sea-ink-soft)"
      >
        {fmtTime(tMin)}
      </text>
      <text
        x={W - PAD.right}
        y={H - 8}
        textAnchor="end"
        fontSize="10"
        fill="var(--sea-ink-soft)"
      >
        {fmtTime(tMax)}
      </text>
    </svg>
  )
}
