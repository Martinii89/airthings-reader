import type { ReadingPayload } from '#/lib/schemas'

// Display metadata for each sensor column. Order here is the order the metric
// selector and the latest-reading cards follow. Radon nulls are the device's
// N/A marker and are rendered as "n/a" / skipped in charts rather than 0.
export interface MetricMeta {
  key: keyof Omit<ReadingPayload, 'timestamp'>
  label: string
  short: string
  unit: string
  color: string
  decimals: number
}

export const METRICS: MetricMeta[] = [
  {
    key: 'temperature_c',
    label: 'Temperature',
    short: 'Temp',
    unit: '°C',
    color: '#e07856',
    decimals: 1,
  },
  {
    key: 'humidity_pct',
    label: 'Humidity',
    short: 'Humidity',
    unit: '%',
    color: '#3aa0d6',
    decimals: 1,
  },
  {
    key: 'pressure_hpa',
    label: 'Pressure',
    short: 'Pressure',
    unit: 'hPa',
    color: '#7a6ff0',
    decimals: 0,
  },
  {
    key: 'co2_ppm',
    label: 'CO₂',
    short: 'CO₂',
    unit: 'ppm',
    color: '#2f9e6b',
    decimals: 0,
  },
  {
    key: 'voc_ppb',
    label: 'VOC',
    short: 'VOC',
    unit: 'ppb',
    color: '#c9a227',
    decimals: 0,
  },
  {
    key: 'radon_short_term_avg_bq_m3',
    label: 'Radon (short-term)',
    short: 'Radon STA',
    unit: 'Bq/m³',
    color: '#b5559b',
    decimals: 0,
  },
  {
    key: 'radon_long_term_avg_bq_m3',
    label: 'Radon (long-term)',
    short: 'Radon LTA',
    unit: 'Bq/m³',
    color: '#8a4bd0',
    decimals: 0,
  },
]

export function metricByKey(key: MetricMeta['key']): MetricMeta {
  const m = METRICS.find((x) => x.key === key)
  if (!m) throw new Error(`unknown metric ${String(key)}`)
  return m
}

export function formatValue(
  value: number | null,
  meta: MetricMeta,
): string {
  if (value === null || value === undefined || Number.isNaN(value)) return 'n/a'
  return `${value.toFixed(meta.decimals)} ${meta.unit}`
}

export function formatValuePlain(value: number | null, meta: MetricMeta): string {
  if (value === null || value === undefined || Number.isNaN(value)) return 'n/a'
  return value.toFixed(meta.decimals)
}
