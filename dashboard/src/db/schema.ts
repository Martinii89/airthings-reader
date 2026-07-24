import { sql } from 'drizzle-orm'
import {
  integer,
  pgTable,
  pgView,
  primaryKey,
  real,
  timestamp,
} from 'drizzle-orm/pg-core'

// Drizzle owns the database schema. This file is the source of truth; the SQL
// migrations in ../drizzle are generated from it via `drizzle-kit generate`.
// Do not hand-edit the generated migrations except to make a migration
// idempotent (e.g. the initial migration uses IF NOT EXISTS / OR REPLACE so it
// is safe to run against a pre-existing database).
//
// Radon columns are nullable: the device emits 0x7FFF (>=16384) as an explicit
// N/A marker; NULL is preserved rather than coerced to 0 (see repo AGENTS.md).

export const readings = pgTable(
  'readings',
  {
    ts: timestamp('ts', { withTimezone: true, mode: 'date' }).notNull(),
    humidityPct: real('humidity_pct'),
    radonSta: integer('radon_sta'),
    radonLta: integer('radon_lta'),
    temperatureC: real('temperature_c'),
    pressureHpa: real('pressure_hpa'),
    co2Ppm: real('co2_ppm'),
    vocPpb: real('voc_ppb'),
    createdAt: timestamp('created_at', { withTimezone: true, mode: 'date' })
      .notNull()
      .defaultNow(),
  },
  (t) => [primaryKey({ columns: [t.ts], name: 'readings_pkey' })],
)

// Hourly rollup of the non-radon sensors for trend views. Radon is hourly on
// the device already, so an avg of an avg misleads; max() is used instead.
// Columns are declared explicitly because the manual view builder (the only
// form that accepts a raw SQL body) requires them.
export const readingsHourly = pgView('readings_hourly', {
  hour: timestamp('hour', { withTimezone: true, mode: 'date' }),
  humidityPct: real('humidity_pct'),
  temperatureC: real('temperature_c'),
  pressureHpa: real('pressure_hpa'),
  co2Ppm: real('co2_ppm'),
  vocPpb: real('voc_ppb'),
  radonStaHourMax: integer('radon_sta_hour_max'),
  radonLtaHourMax: integer('radon_lta_hour_max'),
}).as(sql`
  SELECT
    date_trunc('hour', ts)            AS hour,
    avg(humidity_pct)::real           AS humidity_pct,
    avg(temperature_c)::real          AS temperature_c,
    avg(pressure_hpa)::real           AS pressure_hpa,
    avg(co2_ppm)::real                AS co2_ppm,
    avg(voc_ppb)::real                AS voc_ppb,
    max(radon_sta)                    AS radon_sta_hour_max,
    max(radon_lta)                    AS radon_lta_hour_max
  FROM readings
  GROUP BY 1
`)

// Daily rollup.
export const readingsDaily = pgView('readings_daily', {
  day: timestamp('day', { withTimezone: true, mode: 'date' }),
  humidityPct: real('humidity_pct'),
  temperatureC: real('temperature_c'),
  pressureHpa: real('pressure_hpa'),
  co2Ppm: real('co2_ppm'),
  vocPpb: real('voc_ppb'),
  radonStaDayMax: integer('radon_sta_day_max'),
  radonLtaDayMax: integer('radon_lta_day_max'),
}).as(sql`
  SELECT
    date_trunc('day', ts)             AS day,
    avg(humidity_pct)::real           AS humidity_pct,
    avg(temperature_c)::real          AS temperature_c,
    avg(pressure_hpa)::real           AS pressure_hpa,
    avg(co2_ppm)::real                AS co2_ppm,
    avg(voc_ppb)::real                AS voc_ppb,
    max(radon_sta)                    AS radon_sta_day_max,
    max(radon_lta)                    AS radon_lta_day_max
  FROM readings
  GROUP BY 1
`)

export type ReadingRow = typeof readings.$inferSelect
export type ReadingInsert = typeof readings.$inferInsert
