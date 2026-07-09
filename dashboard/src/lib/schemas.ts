import { z } from 'zod'

import type { ReadingInsert, ReadingRow } from '#/db/schema'

// The wire shape matches SensorReading.to_dict() in the Python reader exactly,
// so the Python clients transform nothing. Radon fields are nullable (the
// device's N/A marker); NULL is preserved end-to-end, never coerced to 0.
// All sensor columns are nullable in sql/01-schema.sql (only `ts` is NOT NULL),
// and the tray already renders null as "n/a" for every field, so the wire
// contract allows null on any sensor field. Radon null is the common case (the
// device's N/A marker); the others are null only if a row was inserted without
// them. `.strict()` rejects unknown keys to catch client bugs on write.
export const readingPayloadSchema = z
  .object({
    timestamp: z.string().datetime(),
    humidity_pct: z.number().nullable(),
    radon_short_term_avg_bq_m3: z.number().int().nullable(),
    radon_long_term_avg_bq_m3: z.number().int().nullable(),
    temperature_c: z.number().nullable(),
    pressure_hpa: z.number().nullable(),
    co2_ppm: z.number().nullable(),
    voc_ppb: z.number().nullable(),
  })
  .strict()

export type ReadingPayload = z.infer<typeof readingPayloadSchema>

// Map the long-named wire payload to the short-named Drizzle insert row.
export function payloadToInsert(data: ReadingPayload): ReadingInsert {
  return {
    ts: new Date(data.timestamp),
    humidityPct: data.humidity_pct,
    radonSta: data.radon_short_term_avg_bq_m3,
    radonLta: data.radon_long_term_avg_bq_m3,
    temperatureC: data.temperature_c,
    pressureHpa: data.pressure_hpa,
    co2Ppm: data.co2_ppm,
    vocPpb: data.voc_ppb,
  }
}

// Map a Drizzle row back to the long-named wire payload. `ts` (Date) becomes a
// UTC ISO string so the tray's datetime.fromisoformat() parses it unchanged.
export function rowToPayload(row: ReadingRow): ReadingPayload {
  return {
    timestamp: row.ts.toISOString(),
    humidity_pct: row.humidityPct,
    radon_short_term_avg_bq_m3: row.radonSta,
    radon_long_term_avg_bq_m3: row.radonLta,
    temperature_c: row.temperatureC,
    pressure_hpa: row.pressureHpa,
    co2_ppm: row.co2Ppm,
    voc_ppb: row.vocPpb,
  }
}
