import { createMiddleware, json } from '@tanstack/react-start'

// Request middleware for protected write routes: rejects any request whose
// X-API-Key header does not match $WAVEPLUS_API_KEY (constant-time compare).
// Applied per-route via `server.middleware`. The crypto import is dynamic so
// this module stays safe to import from anywhere (the compare only runs on the
// server).
export const apiKeyAuth = createMiddleware({ type: 'request' }).server(
  async (ctx) => {
    const expected = process.env.WAVEPLUS_API_KEY
    if (!expected) {
      return json(
        { error: 'server misconfigured: WAVEPLUS_API_KEY not set' },
        { status: 500 },
      )
    }
    const provided = ctx.request.headers.get('x-api-key') ?? ''
    const ok = provided ? await safeEqual(provided, expected) : false
    if (!ok) {
      return json({ error: 'unauthorized' }, { status: 401 })
    }
    return ctx.next()
  },
)

async function safeEqual(a: string, b: string): Promise<boolean> {
  const { timingSafeEqual } = await import('node:crypto')
  const ab = Buffer.from(a, 'utf8')
  const bb = Buffer.from(b, 'utf8')
  if (ab.length !== bb.length) return false
  return timingSafeEqual(ab, bb)
}
