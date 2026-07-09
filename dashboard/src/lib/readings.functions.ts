import { createServerFn } from '@tanstack/react-start'
import { queryOptions } from '@tanstack/react-query'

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

// Shared query definition so the route loader and the component hit the same
// cache entry. The loader calls `ensureQueryData` (so SSR populates the cache
// and the SSR-query integration dehydrates it); the component reads it via
// `useQuery`, which then handles window-focus refetch and the manual refresh.
export function dashboardQueryOptions() {
  return queryOptions({
    queryKey: ['dashboard'],
    queryFn: () => getDashboardData(),
  })
}
