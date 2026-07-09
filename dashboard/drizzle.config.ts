import { defineConfig } from 'drizzle-kit'

// Drizzle Kit config. The schema is the source of truth; migrations are
// generated into ./drizzle and applied at runtime by src/db/migrate.ts.
export default defineConfig({
  dialect: 'postgresql',
  schema: './src/db/schema.ts',
  out: './drizzle',
  // Keep DB column names snake_case (matching the original sql/01-schema.sql)
  // while TypeScript identifiers stay camelCase.
  casing: 'snake_case',
})
