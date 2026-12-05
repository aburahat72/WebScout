# WebScout

### Full-Stack C++20 Search Engine, Modular Express API & React Search UI

WebScout is a production-deployed, full-stack search engine built around a custom **C++20 core search engine** (`webscout`) paired with a **Node.js + Express modular monolith backend** (`server/`) and a **React + Vite + Tailwind CSS frontend** (`web/`).

- **Live Frontend (Vercel):** https://webscout-alpha.vercel.app/
- **Live Backend API (Render):** https://webscout-api-pg2u.onrender.com (`/api/health`)

---

## 1. What Is Currently Built & Working

### Completed Core C++20 Engine (`include/`, `src/`)
- **Multi-Threaded Polite Web Crawler (`crawler/`):** Pooled `libcurl` HTTP client (`HandlePool`), strict HTML-only `Content-Type` filtering, bounded `libxml2` DOM/metadata/robots-meta extraction, RFC 3986 URL canonicalization + 64-bit FNV-1a hashing, RFC 9309 `robots.txt` parser with single-flight LRU+TTL cache, and per-host politeness `UrlFrontier`.
- **Binary Storage & Segmented Inverted Index (`storage/`, `indexer/`):** Checksummed `CrawlStore` (`crawl.wscr`, `WSCR`), random-access `DocumentStore` (`docs.idx` + `docs.bin`, `WSIX`/`WSDB`), UTF-8 `Tokenizer` with byte-offset snippet spans and optional English stop-word removal / Porter stemming, and $K$-way merged segmented inverted index (`lexicon.bin` + `postings.bin` with delta + LEB128 varint compression).
- **BM25F Ranking & Query Execution (`ranking/`, `search/`):** Field-weighted BM25F (`title` + `body`), `AND`/`OR` queries, quoted `"phrase"` verification, top-$K$ min-heap, pagination, highlighted snippets, and `--json` API output (`totalHits`, `queryTimeMicros`, `normalizedTerms`, `description`, `snippet`).
- **Testing & Sanitizers (`tests/`):** Unit suites + live HTTP integration tests (`111` CTest targets), strict compiler warnings, and ASan + UBSan (`build-sanitize/`) validation.

### Completed Modular Monolith Backend (`server/`)
- **Modules (`server/src/modules/`):**
  - `health/` (`GET /api/health`): Engine readiness + indexed collection coverage.
  - `index/` (`GET /api/index/collections`, `GET /api/index/stats`, admin-only `POST /api/index/rebuild`).
  - `search/` (`GET /api/search`, `GET /api/suggest`): Bridges directly to the C++20 `webscout` binary via `WebscoutRunner` (native Linux binary in production; automatic `docker exec` into the running DevContainer on Windows).
  - `crawler/` (admin-only `GET /api/crawl`, `GET /api/crawl/presets`, `GET /api/crawl/:jobId`, `POST /api/crawl`).
- **Direct Binary Readers & Caching (`server/src/shared/`):** Reads `docs.idx`, `lexicon.bin`, and `crawl.wscr` headers directly in Node.js for fast collection stats and prefix autocomplete, backed by an in-memory LRU+TTL query cache.
- **Google-Style Query Pipeline & Safety Net:**
  - `SiteDirectory` (`siteDirectory.js`) matches curated brand/service portals in `config/seeds/official-sites.json` at **#1** (`Official Site`).
  - `auto` query relaxation (`AND` -> `OR` -> stop-word relaxation), URL/domain intent normalization (`parseQueryIntent`), and local `lexicon.bin` Levenshtein `"Did you mean?"` typo auto-correction.
  - Zero-key live web fallback (`liveFallback.js`: direct SSRF-guarded URL metadata preview + Wikipedia + DuckDuckGo Instant Answer APIs) activated only when the local C++20 index misses.
- **Public Server Hardening (`errors.js`):** `/api/crawl/*` and `POST /api/index/rebuild` fail closed (`403`) when `ADMIN_API_KEY` is unset and require `x-admin-key` / Bearer auth (`401` on mismatch) when configured.
- **Backend Automated Tests (`server/tests/api.test.js`):** Self-contained `node --test` integration tests using temporary binary index fixtures.

### Completed Frontend (`web/`)
- **Home & Results Views (`HomeView.jsx`, `ResultsView.jsx`):** Clean Google-inspired dual UI matching before-search and after-search layouts, category filter tabs, live `/api/suggest` dropdown with keyboard navigation and Web Speech voice input, `AUTO / AND / OR` + `--stem` + `--no-stopwords` controls, highlighted snippets, `BM25F` / `Official Site` / `Live Web` badges, clickable `Did you mean` corrections, pagination, dark mode, right-hand Knowledge Summary Card (`Key Points` + query term `df` chips), read-only Index Telemetry modal, and Raw Engine JSON inspector.
- **Public UI Hardening:** Removed public `Sign In`, crawl triggers, and rebuild triggers so visitors only run read-only searches and telemetry inspection.

### Completed Seeds, Cloud Automation & Production Setup
- **Curated Seed Catalog (`config/seeds/`):** `essential-web.txt` (`88` everyday web/Gov/AI/shopping/payments/dev hubs), `general-knowledge.txt` (`35` deep tech & reference seeds), and `official-sites.json` (`88` site entries with aliases).
- **Production Containers (`Dockerfile`, `render.yaml`, `docker/entrypoint.sh`, `web/vercel.json`):** API-only multi-stage `Dockerfile` on Render (`SERVE_WEB=false`, `/api/health` check, zero-downtime cutover) downloading `index-latest.tar.gz` from GitHub Releases at boot; React SPA on Vercel.
- **CI/CD & Free Scheduled Crawler (`.github/workflows/`):**
  - `ci-deploy.yml`: Runs C++20 `ctest`, Express `npm test`, and `vite build` on every push/PR to `main`, with optional Render hook trigger, Vercel deploy, and post-deploy smoke test + automatic `vercel rollback --yes`.
  - `crawl-index.yml`: Scheduled weekly (`02:00 UTC` Sundays) + manual `workflow_dispatch` crawler that builds a fresh index, verifies `webscout search "search engine" --json` (`totalHits >= 1`), backs up the old index to `prev-index`, and publishes `latest-index`.

---

## 2. Architecture & Data Flow

```text
User Browser (React + Tailwind on Vercel)
   │ HTTPS (/api/search, /api/suggest, /api/index/stats)
   ▼
Express Modular Monolith API (Render Docker Container, SERVE_WEB=false)
   ├──► SiteDirectory (config/seeds/official-sites.json) ──► #1 Official Site Match
   ├──► Binary Readers (docs.idx, lexicon.bin, crawl.wscr) ─► Telemetry & Autocomplete
   ├──► WebscoutRunner ──► C++20 Binary (/app/bin/webscout) ─► Local BM25F Index (/app/data/index)
   └──► LiveFallback (only if local misses) ────────────────► Direct URL / Wikipedia / DDG

Offline / Scheduled Index Pipeline (GitHub Actions: crawl-index.yml)
   └──► webscout crawl (config/seeds/*.txt) ──► webscout index ──► Validate Search
           └──► GitHub Releases (latest-index / prev-index) ──► Render Boot Sync (entrypoint.sh)
```

---

## 3. Repository Layout

```text
WebScout/
├── .devcontainer/                 # VS Code C++20 DevContainer config
├── .github/workflows/
│   ├── ci-deploy.yml              # C++ / Server / Web CI + deploy & rollback gate
│   └── crawl-index.yml            # Scheduled & manual crawler publishing latest-index
├── config/seeds/
│   ├── essential-web.txt          # 88 essential everyday portal seed URLs
│   ├── general-knowledge.txt      # 35 CS, AI, docs & encyclopedia seed URLs
│   └── official-sites.json        # Official-site directory & query aliases
├── docker/
│   ├── Dockerfile                 # DevContainer Ubuntu C++20 environment
│   └── entrypoint.sh              # Downloads INDEX_BUNDLE_URL & boots Express
├── include/webscout/              # Public C++20 headers
├── src/                           # C++20 search engine implementation & CLI
├── tests/                         # C++20 GoogleTest unit + HTTP integration suites
├── server/                        # Node.js + Express modular monolith backend
│   ├── src/
│   │   ├── config/env.js          # Runtime env loader
│   │   ├── modules/               # health, index, search, crawler modules
│   │   ├── shared/                # WebscoutRunner, binaryReaders, cache, admin guard
│   │   ├── app.js                 # Express composition root
│   │   └── server.js              # HTTP server & graceful shutdown
│   └── tests/api.test.js          # Modular API & binary reader integration tests
├── web/                           # React 18 + Vite + Tailwind CSS frontend
│   ├── src/api/webscoutApi.js     # API client (reads VITE_API_BASE_URL)
│   ├── src/components/            # HomeView, ResultsView, SearchBar, Modals, Logo
│   └── vercel.json                # Vercel SPA rewrites
├── Dockerfile                     # Production API container (C++20 binary + Express)
├── .dockerignore
├── render.yaml                    # Render Blueprint (free Docker service + healthcheck)
└── CMakeLists.txt                 # Root C++20 build & CTest configuration
```

---

## 4. Local Development Setup

### Prerequisites
- Docker + VS Code DevContainers *(for compiling and running the C++20 `webscout` Linux binary on Windows)*
- Node.js >= `22` and npm

### 1. Build & Test the C++20 Core Engine (inside DevContainer / Linux)
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

### 2. Crawl & Build a Local Index
```bash
SEEDS=$(grep -h -E '^https?://' /workspace/config/seeds/essential-web.txt /workspace/config/seeds/general-knowledge.txt | tr '\n' ' ')
/workspace/build/webscout crawl $SEEDS --index-dir /workspace/data/index --max-pages 500 --max-depth 2 --threads 8 --delay-ms 150 --same-origin --auto-index --log-level info
```

To re-index an existing `crawl.wscr` without re-crawling:
```bash
/workspace/build/webscout index --input /workspace/data/index/crawl.wscr --index-dir /workspace/data/index --memory-mb 64
```

### 3. Run the Backend & Frontend Locally (Windows PowerShell)
Keep the DevContainer running so `WebscoutRunner` can invoke `/workspace/build/webscout` automatically:

```powershell
# Terminal 1 — Express backend (http://localhost:3001)
cd server
npm install
npm test
npm run dev
```

```powershell
# Terminal 2 — React + Vite frontend (http://localhost:5173)
cd web
npm install
npm run dev
```

*(Local `web/.env` keeps `VITE_API_BASE_URL=` empty so Vite proxies `/api` to `http://127.0.0.1:3001`. Production builds use `web/.env.production` or Vercel Environment Variables.)*

---

## 5. Production Deployment Summary

- **Index Snapshot Storage:** Built binary indexes are stored as `index-latest.tar.gz` under the GitHub Release tag `latest-index` (outside Git commits). Trigger `.github/workflows/crawl-index.yml` anytime from GitHub Actions to refresh it.
- **Backend on Render (`render.yaml`):** Deployed via Docker (`SERVE_WEB=false`, `healthCheckPath: /api/health`, `INDEX_BUNDLE_URL` pointing to `latest-index`, and `CORS_ORIGIN=https://webscout-alpha.vercel.app`).
- **Frontend on Vercel (`web/vercel.json`):** Root Directory = `web`, `VITE_API_BASE_URL=https://webscout-api-pg2u.onrender.com`.

---

## 6. Planned Future Features (Roadmap)

### Platform & Admin Features
- **Separate Owner Admin Backend & Dashboard:** Authenticated admin UI (using `ADMIN_API_KEY` / OAuth) to add, edit, or delete seed URLs in `config/seeds/`, trigger cloud crawls via GitHub Actions `workflow_dispatch`, monitor job logs, and rebuild/tune `--stem` & `--no-stopwords` index collections without SSHing into servers.
- **Pluggable Open-Web Search Adapter:** Optional `SERPER_API_KEY`, `BRAVE_API_KEY`, or self-hosted `SEARXNG_URL` provider inside `server/src/modules/search/liveFallback.js` for broader real-time news, product, and Q&A fallback results.
- **Crawl Queue & Search Analytics Store:** Lightweight PostgreSQL/Redis integration for distributed URL frontier management, owner crawl history, and query latency/top-query metrics.
- **Automated Deployment Secrets Wiring:** Configure `RENDER_DEPLOY_HOOK_URL`, `PRODUCTION_API_URL`, and Vercel tokens in GitHub Actions so CI gates Render cutovers and triggers `vercel rollback` automatically on smoke-test failure.

### Core C++20 Engine Enhancements
- **Stemmed Index Alignment & Phrase Proximity:** Build production indexes with `--stem --no-stopwords` by default and add proximity/title-exact score boosts for multi-term queries.
- **Benchmarks (`benchmarks/`):** `libbenchmark-dev` microbenchmarks for `Tokenizer`, `InvertedIndex` throughput, and `QueryEngine` p95/p99 latency.
- **Index Scaling Optimizations:** Read-only `mmap` postings/lexicon access and Block-Max WAND pruning for multi-million-document collections.
- **Offline Link Analysis (`src/ranking/`):** Offline PageRank computation over `CrawledPage::outLinks` combined with BM25F.
