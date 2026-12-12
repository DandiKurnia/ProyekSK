# syntax=docker/dockerfile:1

FROM node:20-alpine AS deps
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci

FROM node:20-alpine AS builder
WORKDIR /app
# Nilai publik, di-inline ke bundle browser saat build. Secret server TIDAK boleh lewat sini.
ARG NEXT_PUBLIC_SUPABASE_URL
ARG NEXT_PUBLIC_SUPABASE_PUBLISHABLE_KEY
ENV NEXT_PUBLIC_SUPABASE_URL=$NEXT_PUBLIC_SUPABASE_URL \
    NEXT_PUBLIC_SUPABASE_PUBLISHABLE_KEY=$NEXT_PUBLIC_SUPABASE_PUBLISHABLE_KEY \
    NEXT_TELEMETRY_DISABLED=1
COPY --from=deps /app/node_modules ./node_modules
COPY . .
# supabase-server.ts melempar error saat di-import bila SUPABASE_SECRET_KEY kosong, dan
# `next build` meng-import tiap route. Placeholder hanya hidup di RUN ini (bukan ENV),
# jadi tidak ikut ke image runtime; key asli tetap via docker run -e.
RUN SUPABASE_SECRET_KEY=build-placeholder npx next build

FROM node:20-alpine AS runner
WORKDIR /app
# SUPABASE_SECRET_KEY, FACE_SERVICE_URL dsb. diisi saat runtime: docker run -e ...
ENV NODE_ENV=production \
    NEXT_TELEMETRY_DISABLED=1 \
    PORT=3000 \
    HOSTNAME=0.0.0.0
COPY --from=builder --chown=node:node /app/.next/standalone ./
COPY --from=builder --chown=node:node /app/.next/static ./.next/static
USER node
EXPOSE 3000
CMD ["node", "server.js"]
