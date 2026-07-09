import { drizzle } from 'drizzle-orm/postgres-js'
import { migrate } from 'drizzle-orm/postgres-js/migrator'
import postgres from 'postgres'

// Standalone migration runner. Run it before starting the server so the
// database schema is current. In containers it is invoked as
// `node dist/migrate.mjs && node .output/server/index.mjs`.
//
// In dev: `pnpm db:migrate`. The migrations folder (./drizzle) is resolved
// relative to the current working directory.

async function main() {
  const url = process.env.DATABASE_URL
  if (!url) {
    throw new Error('DATABASE_URL is not set')
  }

  const client = postgres(url, { max: 1 })
  const db = drizzle(client)

  console.log('Running database migrations from ./drizzle ...')
  await migrate(db, { migrationsFolder: './drizzle' })
  await client.end()
  console.log('Migrations complete.')
}

main().catch((err) => {
  console.error('Migration failed:', err)
  process.exit(1)
})
