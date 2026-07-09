import { useEffect, useState } from 'react'
import { useQuery } from '@tanstack/react-query'
import { createFileRoute } from '@tanstack/react-router'
import { RefreshCw } from 'lucide-react'



import { dashboardQueryOptions } from '#/lib/readings.functions'
import type { ReadingPayload } from '#/lib/schemas'
import { METRICS, formatValue, formatValuePlain, metricByKey } from '#/lib/metrics'
import { classify, STATUS_COLOR, STATUS_LABEL } from '#/lib/thresholds'
import TrendChart from '#/components/TrendChart'

export const Route = createFileRoute('/')({
  loader: ({ context }) => context.queryClient.ensureQueryData(dashboardQueryOptions()),
  component: Dashboard,
})

const DEFAULT_METRIC = 'co2_ppm' as const
const STORAGE_KEY = 'dashboard:selectedMetric'

function toPoints(
  series: ReadingPayload[],
  key: MetricMetaKey,
): { t: number; v: number }[] {
  const out: { t: number; v: number }[] = []
  for (const row of series) {
    const v = row[key]
    if (typeof v === 'number' && !Number.isNaN(v)) {
      out.push({ t: new Date(row.timestamp).getTime(), v })
    }
  }
  return out
}

type MetricMetaKey = (typeof METRICS)[number]['key']

function Dashboard() {
  const { data, isFetching, refetch } = useQuery(dashboardQueryOptions())

  const available = data?.available ?? false
  const latest = data?.latest ?? null
  const series = data?.series ?? []

  const [active, setActive] = useState<MetricMetaKey>(DEFAULT_METRIC)

  // Restore the last selected measurement (after mount to avoid SSR mismatch).
  useEffect(() => {
    try {
      const stored = window.localStorage.getItem(STORAGE_KEY)
      if (stored && METRICS.some((m) => m.key === stored)) {
        setActive(stored as MetricMetaKey)
      }
    } catch {
      /* ignore unavailable storage */
    }
  }, [])

  // Remember the selection for next visit.
  useEffect(() => {
    try {
      window.localStorage.setItem(STORAGE_KEY, active)
    } catch {
      /* ignore unavailable storage */
    }
  }, [active])

  if (!available) {
    return (
      <main className="page-wrap px-4 pb-8 pt-14">
        <section className="island-shell mt-8 rounded-2xl p-6">
          <p className="island-kicker mb-2">Connection</p>
          <h1 className="display-title mb-3 text-3xl font-bold text-[var(--sea-ink)]">
            No database connection
          </h1>
          <p className="m-0 text-sm text-[var(--sea-ink-soft)]">
            Set <code>DATABASE_URL</code> and ensure the reader is writing
            measurements before reloading.
          </p>
        </section>
      </main>
    )
  }

  if (!latest) {
    return (
      <main className="page-wrap px-4 pb-8 pt-14">
        <section className="island-shell mt-8 rounded-2xl p-6">
          <p className="island-kicker mb-2">Readings</p>
          <h1 className="display-title mb-3 text-3xl font-bold text-[var(--sea-ink)]">
            No measurements yet
          </h1>
          <p className="m-0 text-sm text-[var(--sea-ink-soft)]">
            The sensor has not reported any readings. Check the reader service
            and reload this page.
          </p>
        </section>
      </main>
    )
  }

  const meta = metricByKey(active)
  const points = toPoints(series, active)
  const lastValue = latest[active]
  const currentStatus = classify(active, lastValue)

  return (
    <main className="page-wrap px-4 pb-8 pt-14">
      <section className="island-shell rise-in relative overflow-hidden rounded-[2rem] px-6 py-8 sm:px-10">
        <div className="pointer-events-none absolute -left-20 -top-24 h-56 w-56 rounded-full bg-[radial-gradient(circle,rgba(79,184,178,0.32),transparent_66%)]" />
        <div className="pointer-events-none absolute -bottom-20 -right-20 h-56 w-56 rounded-full bg-[radial-gradient(circle,rgba(47,106,74,0.18),transparent_66%)]" />
        <div className="mb-3 flex items-start justify-between gap-3">
          <div>
            <p className="island-kicker mb-2">Latest reading</p>
            <h1 className="display-title mb-2 text-3xl font-bold tracking-tight text-[var(--sea-ink)] sm:text-4xl">
              Air quality right now
            </h1>
            <p className="m-0 text-sm text-[var(--sea-ink-soft)]">
              Recorded{' '}
              {new Date(latest.timestamp).toLocaleString(undefined, {
                dateStyle: 'medium',
                timeStyle: 'short',
              })}
            </p>
          </div>
          <button
            type="button"
            onClick={() => refetch()}
            disabled={isFetching}
            aria-label="Refresh readings"
            className="inline-flex items-center gap-1.5 rounded-full border border-[var(--line)] px-3 py-1.5 text-xs font-semibold text-[var(--sea-ink-soft)] transition hover:border-[var(--sea)] hover:text-[var(--sea-ink)] disabled:opacity-60"
          >
            <RefreshCw
              size={14}
              className={isFetching ? 'animate-spin' : undefined}
            />
            Refresh
          </button>
        </div>
      </section>

      <section className="mt-6 grid gap-3 sm:grid-cols-2 lg:grid-cols-4">
        {METRICS.map((m) => {
          const value = latest[m.key]
          const isActive = m.key === active
          const status = classify(m.key, value)
          return (
            <button
              key={m.key}
              type="button"
              onClick={() => setActive(m.key)}
              className="island-shell rounded-2xl p-5 text-left"
              style={
                isActive
                  ? {
                      borderColor: m.color,
                      boxShadow: `0 0 0 1px ${m.color}, 0 18px 34px rgba(30,90,72,0.12)`,
                    }
                  : undefined
              }
            >
              <div className="mb-1 flex items-center justify-between gap-2">
                <p className="island-kicker m-0" style={{ color: m.color }}>
                  {m.label}
                </p>
                {status && (
                  <span
                    className="rounded-full px-2 py-0.5 text-[10px] font-semibold uppercase tracking-wide"
                    style={{
                      color: STATUS_COLOR[status],
                      background: `${STATUS_COLOR[status]}22`,
                    }}
                  >
                    {STATUS_LABEL[status]}
                  </span>
                )}
              </div>
              <p className="m-0 text-2xl font-bold text-[var(--sea-ink)]">
                {formatValue(value, m)}
              </p>
            </button>
          )
        })}
      </section>

      <section className="island-shell mt-6 rounded-2xl p-6">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-3">
          <div>
            <p className="island-kicker mb-1" style={{ color: meta.color }}>
              Trend
            </p>
            <h2 className="m-0 text-lg font-bold text-[var(--sea-ink)]">
              {meta.label}
            </h2>
          </div>
          <div className="flex flex-wrap gap-2">
            {METRICS.map((m) => (
              <button
                key={m.key}
                type="button"
                onClick={() => setActive(m.key)}
                className="rounded-full border px-3 py-1 text-xs font-semibold transition"
                style={
                  m.key === active
                    ? {
                        borderColor: m.color,
                        background: `${m.color}22`,
                        color: 'var(--sea-ink)',
                      }
                    : {
                        borderColor: 'var(--line)',
                        color: 'var(--sea-ink-soft)',
                      }
                }
              >
                {m.short}
              </button>
            ))}
          </div>
        </div>

        {points.length > 0 ? (
          <>
            <p className="m-0 mb-3 text-sm text-[var(--sea-ink-soft)]">
              Current value:{' '}
              <span className="font-semibold text-[var(--sea-ink)]">
                {formatValuePlain(lastValue, meta)} {meta.unit}
              </span>{' '}
              {currentStatus && (
                <span
                  className="ml-1 rounded-full px-2 py-0.5 text-[10px] font-semibold uppercase tracking-wide"
                  style={{
                    color: STATUS_COLOR[currentStatus],
                    background: `${STATUS_COLOR[currentStatus]}22`,
                  }}
                >
                  {STATUS_LABEL[currentStatus]}
                </span>
              )}{' '}
              over the last {points.length} readings
            </p>
            <TrendChart
              points={points}
              color={meta.color}
              unit={meta.unit}
              label={meta.label}
            />
          </>
        ) : (
          <div className="flex h-64 items-center justify-center text-sm text-[var(--sea-ink-soft)]">
            No {meta.label} measurements available to chart yet.
          </div>
        )}
      </section>
    </main>
  )
}
