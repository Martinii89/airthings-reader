import { createFileRoute } from '@tanstack/react-router'

import { getDb } from '#/db/client'
import { readings } from '#/db/schema'
import { apiKeyAuth } from '#/lib/auth'
import { payloadToInsert, readingPayloadSchema } from '#/lib/schemas'

export const Route = createFileRoute('/api/readings/')({
  server: {
    middleware: [apiKeyAuth],
    handlers: {
      POST: async ({ request }) => {
        let body: unknown
        try {
          body = await request.json()
        } catch {
          return Response.json({ error: 'invalid json body' }, { status: 400 })
        }

        const parsed = readingPayloadSchema.safeParse(body)
        if (!parsed.success) {
          return Response.json(
            { error: 'invalid payload', issues: parsed.error.issues },
            { status: 400 },
          )
        }

        try {
          const inserted = await getDb()
            .insert(readings)
            .values(payloadToInsert(parsed.data))
            .onConflictDoNothing()
            .returning({ ts: readings.ts })
          const created = inserted.length > 0
          return Response.json({ inserted: created }, { status: created ? 201 : 200 })
        } catch (e) {
          console.error('POST /api/readings failed:', e)
          return Response.json({ error: 'database error' }, { status: 500 })
        }
      },
    },
  },
})
