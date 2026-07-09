import { createFileRoute } from '@tanstack/react-router'
import { json } from '@tanstack/react-start'
import { desc } from 'drizzle-orm'

import { getDb } from '#/db/client'
import { readings } from '#/db/schema'
import { apiKeyAuth } from '#/lib/auth'
import { rowToPayload } from '#/lib/schemas'

export const Route = createFileRoute('/api/readings/latest')({
  server: {
    middleware: [apiKeyAuth],
    handlers: {
      GET: async () => {
        try {
          const rows = await getDb()
            .select()
            .from(readings)
            .orderBy(desc(readings.ts))
            .limit(1)

          if (rows.length === 0) {
            return json({ error: 'no readings' }, { status: 404 })
          }
          return json(rowToPayload(rows[0]))
        } catch (e) {
          console.error('GET /api/readings/latest failed:', e)
          return json({ error: 'database error' }, { status: 500 })
        }
      },
    },
  },
})
