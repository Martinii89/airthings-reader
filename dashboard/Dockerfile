# syntax=docker/dockerfile:1

# ---- Builder ---------------------------------------------------------------
# Installs all deps, builds the TanStack Start server (Nitro node-server
# preset -> .output/server/index.mjs) and the standalone migration script
# (dist/migrate.mjs, bundled with esbuild).
FROM node:24-alpine AS builder
WORKDIR /app

RUN corepack enable

# Copy lockfile + manifests first for a cached deps layer.
COPY package.json pnpm-lock.yaml pnpm-workspace.yaml ./

# Install all deps (dev deps needed for the build: vite, esbuild, drizzle-kit).
RUN pnpm install --frozen-lockfile

# Copy the rest of the source (schema, routes, migrations, config).
COPY . .

# Build the server bundle + migration script.
RUN pnpm build

# ---- Runtime ---------------------------------------------------------------
# Slim runtime: prod deps (for the migration script's externalized imports),
# the built server, the migration script, and the SQL migration files.
FROM node:24-alpine AS runtime
WORKDIR /app
ENV NODE_ENV=production
ENV PORT=3000

RUN corepack enable

COPY package.json pnpm-lock.yaml pnpm-workspace.yaml ./
RUN pnpm install --prod --frozen-lockfile

# Server bundle (self-contained) and migration script.
COPY --from=builder /app/.output .output
COPY --from=builder /app/dist dist
# SQL migrations read by the migrator at startup.
COPY drizzle drizzle

EXPOSE 3000

# Run migrations, then start the server. Migrations are idempotent, so this is
# safe on every container start. If migrations fail, the server does not start.
CMD ["sh", "-c", "node dist/migrate.mjs && node .output/server/index.mjs"]
