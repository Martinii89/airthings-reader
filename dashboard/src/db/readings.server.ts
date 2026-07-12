import { asc, desc } from 'drizzle-orm'

import { getDb } from './client'
import { readings } from './schema'
import { rowToPayload, type ReadingPayload } from '#/lib/schemas'

const SERIES_LIMIT = 200

export async function getLatestReading(): Promise<ReadingPayload | null> {
  const db = getDb()
  const rows = await db
    .select()
    .from(readings)
    .orderBy(desc(readings.ts))
    .limit(1)
  return rows.length ? rowToPayload(rows[0]) : null
}

export async function getRecentSeries(
  limit: number = SERIES_LIMIT,
): Promise<ReadingPayload[]> {
  const db = getDb()
  const rows = await db
    .select()
    .from(readings)
    .orderBy(desc(readings.ts))
    .limit(limit)
  return rows.reverse().map(rowToPayload)
}
