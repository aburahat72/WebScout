# ============================================================
# Stage 1: Build C++20 WebScout Search Engine (Release)
# ============================================================
FROM node:22-bookworm-slim AS cpp-builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    ninja-build \
    pkg-config \
    libcurl4-openssl-dev \
    libxml2-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY CMakeLists.txt ./
COPY include ./include
COPY src ./src

RUN cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    && cmake --build /tmp/build --target webscout -j"$(nproc)" \
    && strip /tmp/build/webscout

# ============================================================
# Stage 2: Build React + Tailwind Frontend Bundle
# ============================================================
FROM node:22-bookworm-slim AS web-builder

WORKDIR /web
COPY web/package*.json ./
RUN npm ci
COPY web ./
ARG VITE_API_BASE_URL=
ENV VITE_API_BASE_URL=${VITE_API_BASE_URL}
RUN npm run build

# ============================================================
# Stage 3: Minimal Production Runtime (Express + C++20 Engine)
# ============================================================
FROM node:22-bookworm-slim AS runtime

ENV DEBIAN_FRONTEND=noninteractive \
    NODE_ENV=production \
    PORT=3001 \
    WEBSCOUT_RUNNER=local \
    WEBSCOUT_BIN=/app/bin/webscout \
    DATA_DIR=/app/data \
    DEFAULT_COLLECTION=index

RUN apt-get update && apt-get install -y --no-install-recommends \
    libcurl4 \
    libxml2 \
    curl \
    ca-certificates \
    tar \
    gzip \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY server/package*.json ./server/
RUN cd /app/server && npm ci --omit=dev

COPY server ./server
COPY config ./config
COPY --from=cpp-builder /tmp/build/webscout /app/bin/webscout
COPY --from=web-builder /web/dist /app/web/dist
COPY docker/entrypoint.sh /app/docker/entrypoint.sh

RUN sed -i 's/\r$//' /app/docker/entrypoint.sh \
    && chmod +x /app/docker/entrypoint.sh /app/bin/webscout \
    && mkdir -p /app/data/index

EXPOSE 3001

HEALTHCHECK --interval=30s --timeout=5s --start-period=20s --retries=3 \
    CMD curl -fsS http://127.0.0.1:3001/api/health || exit 1

ENTRYPOINT ["/app/docker/entrypoint.sh"]
