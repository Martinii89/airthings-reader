import { drizzle } from 'drizzle-orm/postgres-js'
import postgres from 'postgres'

import * as schema from './schema'

// Lazy, HMR-safe singleton. The connection is only created the first time a
// request actually needs the database, so a missing DATABASE_URL does not crash
// the server at import time (it surfaces as a 500 on the offending request).

type Db = ReturnType<typeof drizzle<typeof schema>>

const GLOBAL_KEY = Symbol.for('waveplus.db')

function getDb(): Db {
  const g = globalThis as unknown as Record<symbol, Db | undefined>
  if (g[GLOBAL_KEY]) return g[GLOBAL_KEY]!

  const url = process.env.DATABASE_URL
  if (!url) {
    throw new Error('DATABASE_URL is not set')
  }
  const client = postgres(url, { max: 10 })
  const db = drizzle(client, { schema })
  g[GLOBAL_KEY] = db
  return db
}

export { getDb }
