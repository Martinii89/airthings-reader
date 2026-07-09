import type { ReadingPayload } from '#/lib/schemas'

// Air-quality thresholds, kept in sync with the Python reader's
// waveplus_reader/thresholds.py. Edit THRESHOLDS to re-tune; nothing else
// hardcodes the cut points. Each metric lists ascending inclusive upper bounds
// (`max`); a value above the final band falls into that band's label. `null`
// means "no upper bound".
//
// Labels: good / fair / poor plus the directional low / high (temperature only).
// They map to a status color via STATUS_COLOR below.

export type BandLabel = 'good' | 'fair' | 'poor' | 'low' | 'high'

export interface Band {
  max: number | null
  label: BandLabel
}

export interface MetricThresholds {
  key: keyof Omit<ReadingPayload, 'timestamp'>
  bands: Band[]
}

export const THRESHOLDS: Record<string, MetricThresholds> = {
  radon_short_term_avg_bq_m3: {
    key: 'radon_short_term_avg_bq_m3',
    bands: [
      { max: 100, label: 'good' },
      { max: 200, label: 'fair' },
      { max: null, label: 'poor' },
    ],
  },
  radon_long_term_avg_bq_m3: {
    key: 'radon_long_term_avg_bq_m3',
    bands: [
      { max: 100, label: 'good' },
      { max: 200, label: 'fair' },
      { max: null, label: 'poor' },
    ],
  },
  temperature_c: {
    key: 'temperature_c',
    bands: [
      { max: 18, label: 'low' },
      { max: 25, label: 'good' },
      { max: null, label: 'high' },
    ],
  },
  humidity_pct: {
    key: 'humidity_pct',
    bands: [
      { max: 25, label: 'poor' },
      { max: 30, label: 'fair' },
      { max: 60, label: 'good' },
      { max: 70, label: 'fair' },
      { max: null, label: 'poor' },
    ],
  },
  co2_ppm: {
    key: 'co2_ppm',
    bands: [
      { max: 800, label: 'good' },
      { max: 1000, label: 'fair' },
      { max: null, label: 'poor' },
    ],
  },
  voc_ppb: {
    key: 'voc_ppb',
    bands: [
      { max: 250, label: 'good' },
      { max: 2000, label: 'fair' },
      { max: null, label: 'poor' },
    ],
  },
}

export const STATUS_COLOR: Record<BandLabel, string> = {
  good: '#2e7d32',
  fair: '#ef6c00',
  poor: '#c62828',
  low: '#ef6c00',
  high: '#ef6c00',
}

export const STATUS_LABEL: Record<BandLabel, string> = {
  good: 'Good',
  fair: 'Fair',
  poor: 'Poor',
  low: 'Low',
  high: 'High',
}

// Severity ranking so the "worst" status across metrics can be chosen.
const SEVERITY: Record<BandLabel, number> = {
  good: 0,
  fair: 1,
  low: 1,
  high: 1,
  poor: 2,
}

export function classify(
  key: keyof Omit<ReadingPayload, 'timestamp'>,
  value: number | null | undefined,
): BandLabel | null {
  if (value === null || value === undefined || Number.isNaN(value)) return null
  const t = THRESHOLDS[key as string]
  if (!t) return null
  for (const band of t.bands) {
    if (band.max === null || value <= band.max) return band.label
  }
  return t.bands[t.bands.length - 1].label
}

export function worstLabel(labels: (BandLabel | null)[]): BandLabel | null {
  const present = labels.filter((l): l is BandLabel => l !== null)
  if (present.length === 0) return null
  return present.reduce((a, b) => (SEVERITY[b] > SEVERITY[a] ? b : a))
}
