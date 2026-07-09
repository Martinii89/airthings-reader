import { createServerFn } from '@tanstack/react-start'

import { getLatestReading, getRecentSeries } from '#/db/readings.server'
import type { ReadingPayload } from './schemas'

// One-shot loader payload for the dashboard. Returns { available: false }
// when the database is unreachable so the route can render a friendly
// "no database connection" state instead of crashing the page.
export interface DashboardData {
  available: boolean
  latest: ReadingPayload | null
  series: ReadingPayload[]
}

export const getDashboardData = createServerFn({ method: 'GET' }).handler(
  async (): Promise<DashboardData> => {
    try {
      const [latest, series] = await Promise.all([
        getLatestReading(),
        getRecentSeries(),
      ])
      return { available: true, latest, series }
    } catch (e) {
      console.error('failed to load readings:', e)
      return { available: false, latest: null, series: [] }
    }
  },
)

export const getLatestReadingServer = createServerFn({ method: 'GET' }).handler(
  async (): Promise<ReadingPayload | null> => {
    return getLatestReading()
  },
)
