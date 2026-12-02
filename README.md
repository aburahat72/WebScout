# WebScout

### A High-Performance Search Engine Built from Scratch in C++20

WebScout is an independent, single-process search engine written in modern **C++20** with zero search-provider wrappers. It implements the full end-to-end search stack from scratch: polite concurrent web crawling, HTML parsing, persistent binary document storage, compressed segmented inverted indexing, field-weighted BM25F ranking, phrase & snippet retrieval, and a CLI interface.

---

## 1. Project Vision & Current Status

**Development Stage: Core Search Engine Complete (Phases 1–4 Implemented & Verified)**

WebScout is developed incrementally with strict compiler warnings (`-Wall -Wextra -Wpedantic -Wconversion -Wshadow` / `/W4 /permissive-`), unit + live HTTP integration tests, and AddressSanitizer + UndefinedBehaviorSanitizer validation.

### Implementation Status

| Component | Status | Module |
|---|---|---|
| C++20 Project Foundation & CMake / Ninja Build | Completed | `CMakeLists.txt` |
| Docker & VS Code DevContainer Environment | Completed | `docker/Dockerfile`, `.devcontainer/` |
| Configuration Structure & Validation | Completed | `include/webscout/config/` |
| Categorized Error Codes & Thread-Safe Logger | Completed | `errors/`, `utils/` |
| Hardened HTTP Client (Connection Pool, TLS, MIME Filter) | Completed | `crawler/http_client.*` |
| HTML Parser (libxml2, Metadata, Robots Meta, Links) | Completed | `crawler/html_parser.*` |
| Canonical RFC 3986 URL Model & Hasher | Completed | `crawler/url.*` |
| RFC 9309 `robots.txt` Parser & Single-Flight LRU Cache | Completed | `crawler/robots_txt.*` |
| Host-Polite `UrlFrontier` & Deduplication | Completed | `crawler/url_frontier.*` |
| Multi-Threaded `Crawler` Coordinator | Completed | `crawler/crawler.*` |
| Checksummed Binary `CrawlStore` (`WSCR`) | Completed | `storage/crawl_store.*` |
| UTF-8 `Tokenizer`, Normalizer & Porter Stemmer | Completed | `indexer/tokenizer.*` |
| Random-Access `DocumentStore` (`docs.idx` + `docs.bin`) | Completed | `storage/document_store.*` |
| Compressed Segmented `InvertedIndex` + K-Way Merge | Completed | `indexer/inverted_index.*` |
| Field-Weighted `Bm25Scorer` (BM25F) | Completed | `ranking/bm25.*` |
| `QueryEngine` (`AND`/`OR`, Phrases, Top-K Heap, Snippets) | Completed | `search/query_engine.*` |
| CLI Subcommands (`crawl`, `index`, `search`, `--json`) | Completed | `core/application.*`, `src/main.cpp` |
| Unit & Live HTTP End-to-End Test Suites | Completed | `tests/` (`111` CTest targets passing) |
| ASan + UBSan Validation | Passed | `build-sanitize/` |
| Google Benchmark Performance Suite | Planned | `benchmarks/` |
| Memory-Mapped (`mmap`) Postings & Block-Max WAND | Planned | `indexer/`, `search/` |
| Offline PageRank Link Analysis | Planned | `ranking/` |
| HTTP JSON Search API (`webscout serve`) & Web UI | Planned | `search/` |
| Semantic / Vector Hybrid Search | Deferred | — |

---

## 2. Architecture & Data Flow

WebScout cleanly separates **Crawling**, **Storage/Indexing**, and **Query Execution** through immutable, checksummed disk artifacts so each stage scales and tests independently:

```text
Seed URLs
   │
   ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ Crawler Subsystem (Multi-threaded)                                      │
│  UrlFrontier (dedup + per-host cooldown) ──► RobotsCache (LRU + TTL)    │
│        │                                                                │
│        ▼                                                                │
│  HttpClient (libcurl pool + MIME filter) ──► HtmlParser (libxml2 + Url) │
└────────────────────────────────────┬────────────────────────────────────┘
                                     │ CrawledPage stream
                                     ▼
                           crawl.wscr (CrawlStore)
                                     │
                                     ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ Indexing Pipeline                                                       │
│  Tokenizer (UTF-8 + Porter stem) ─┬─► DocumentStore (docs.idx/docs.bin) │
│                                   └─► InvertedIndex (lexicon/postings)  │
│                                       [delta+varint, K-way seg merge]   │
└────────────────────────────────────┬────────────────────────────────────┘
                                     │
                                     ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ Retrieval & Ranking                                                     │
│  QueryEngine ──► Bm25Scorer (BM25F) + Phrase Filter + Top-K Min-Heap    │
│        │                                                                │
│        ▼                                                                │
│  DocumentStore::getDocument() (top-K only) ─► Snippet Highlighter / CLI │
└─────────────────────────────────────────────────────────────────────────┘
```

---

## 3. Repository Layout

```text
WebScout/
├── .devcontainer/
│   └── devcontainer.json              # VS Code DevContainer configuration
├── docker/
│   └── Dockerfile                     # Ubuntu C++20 build/test image
├── include/webscout/                  # Public C++20 headers
│   ├── config/config.hpp              # Runtime configuration & validation
│   ├── core/application.hpp           # Application lifecycle & CLI entry
│   ├── crawler/
│   │   ├── crawler.hpp                # Multi-threaded crawl coordinator
│   │   ├── html_parser.hpp            # libxml2 DOM, metadata, robots & links
│   │   ├── http_client.hpp            # Pooled libcurl GET client
│   │   ├── http_response.hpp          # Status, headers, body, effective URL
│   │   ├── robots_txt.hpp             # RFC 9309 policy parser & LRU cache
│   │   ├── url.hpp                    # Canonical RFC 3986 URL & 64-bit hash
│   │   └── url_frontier.hpp           # Host-partitioned frontier & dedup
│   ├── errors/
│   │   ├── error.hpp                  # WebScout exception class
│   │   └── error_code.hpp             # Categorized ErrorCode enum
│   ├── indexer/
│   │   ├── inverted_index.hpp         # Segmented index writer/reader & merge
│   │   └── tokenizer.hpp              # UTF-8 tokenizer, stop words & stemmer
│   ├── ranking/
│   │   └── bm25.hpp                   # Field-weighted BM25F scorer
│   ├── search/
│   │   └── query_engine.hpp           # Query parser, intersection & snippets
│   ├── storage/
│   │   ├── crawl_store.hpp            # Binary crawl batch format (.wscr)
│   │   └── document_store.hpp         # Random-access docs.idx + docs.bin
│   └── utils/logger.hpp               # Thread-safe leveled logger
├── src/                               # Library implementations & main.cpp
├── tests/
│   ├── integration/
│   │   ├── http_test_server.py        # Local Python ThreadingHTTPServer
│   │   └── test_http_client_integration.cpp
│   └── unit/                          # GoogleTest unit suites (14 test files)
├── CMakeLists.txt                     # Root build & test configuration
└── README.md
```

---

## 4. Key Components & Binary Formats

### Crawler (`webscout::crawler`)
- **`Url`**: Zero-regex RFC 3986 parser/canonicalizer (lowercases scheme/host, strips `:80`/`:443`, resolves dot segments, normalizes percent-encoding, supports IPv4/IPv6, rejects credentials/control bytes) with zero-allocation `std::string_view` slices (`origin()`, `pathAndQuery()`) and a precomputed 64-bit FNV-1a `hash()`.
- **`HttpClient`**: Thread-safe `HandlePool` (reusing up to 16 `CURL*` handles for keep-alive & DNS caching), strict `http`/`https`-only redirects, TLS verification, body/header byte limits, and early `Content-Type` header abort before downloading non-HTML payloads.
- **`HtmlParser`**: Bounded `libxml2` parser with thread-safe `xmlInitParser()` init, UTF-8-safe text extraction skipping `<script>`/`<style>`/`<noscript>`/`<template>`/`<svg>`/`<canvas>`, canonical URL & `<base href>` resolution, and `<meta name="robots">` (`noindex`, `nofollow`, `none`) extraction.
- **`RobotsPolicy` & `RobotsCache`**: RFC 9309 longest-match `User-agent` selection, iterative `*` and `$` wildcard matching (`Allow` wins length ties), `Crawl-delay` capping, LRU/TTL eviction, and `std::shared_future` single-flight fetching per origin.
- **`UrlFrontier` & `Crawler`**: Min-heap host scheduling enforcing `maxConcurrentPerHost` and `defaultHostDelay`/`Crawl-delay`, `maxDepth`, `maxUrlsPerHost`, exponential retry backoff (`429`/`5xx`/timeouts), canonical/redirect deduplication, and atomic `maxPages` slot claiming.

### Storage & Indexing (`webscout::storage`, `webscout::indexer`)
- **`CrawlStore` (`crawl.wscr`)**: Buffered binary stream (`WSCR` v1) with length-prefixed `CrawledPage` records and per-record FNV-1a32 checksums.
- **`DocumentStore` (`docs.idx` + `docs.bin`)**: Fixed-width 40-byte `DocumentMetadata` entries (`docs.idx`, `WSIX` v1) loaded into RAM for $O(1)$ `docLength` lookups during scoring, paired with checksummed UTF-8-truncated document payloads (`docs.bin`, `WSDB` v1) read only for top-$K$ winners.
- **`Tokenizer`**: Zero-regex UTF-8 decoder with byte-offset tracking (`startOffset`, `endOffset`) for snippets, ASCII/Latin case folding, number retention, optional English stop-word removal, and optional in-place Porter stemming.
- **`InvertedIndex` (`lexicon.bin` + `postings.bin`)**: Accumulates `(docId, titleFreq, bodyFreq, bodyPositions)` up to `memoryBudgetBytes`, flushes sorted segments, and runs a streaming $K$-way min-heap merge into `lexicon.bin` (`WSLX` v1, loaded into a contiguous term arena for binary search) and `postings.bin` (`WSPS` v1, delta-encoded `docId`s + positions compressed with LEB128 varints).

### Ranking & Search (`webscout::ranking`, `webscout::search`)
- **`Bm25Scorer`**: Smoothed non-negative IDF + independent `title` (`weight=2.5`, `b=0.5`) and `body` (`weight=1.0`, `b=0.75`) BM25F length normalization.
- **`QueryEngine`**: Supports `AND` (rarest-`docFreq`-first sorted intersection), `OR`, quoted `"phrase"` verification (body positions + title tokens), top-$K$ min-heap selection, pagination (`offset`, `limit`), and UTF-8-safe density-anchored snippet highlighting.

---

## 5. Developer Setup & Building

### Dependencies
- CMake >= `3.20`
- Ninja (recommended) or Make
- C++20 compiler (`g++` or `clang++`)
- `libcurl` development headers (`libcurl4-openssl-dev`)
- `libxml2` development headers (`libxml2-dev`)
- GoogleTest (`libgtest-dev`)
- Python 3 (`python3`, used by the HTTP integration test harness)

### Option A: Docker / VS Code DevContainer (Recommended)

1. **VS Code DevContainer**: Open the repository in VS Code and run **Dev Containers: Reopen in Container** (uses [.devcontainer/devcontainer.json](.devcontainer/devcontainer.json) and [docker/Dockerfile](docker/Dockerfile)).
2. **Or build and run manually with Docker**:
   ```bash
   docker build -f docker/Dockerfile -t webscout-dev .
   docker run -it --rm -v "$(pwd):/workspace" webscout-dev
   ```

### Option B: Native Linux (Ubuntu/Debian)

Install dependencies:
```bash
sudo apt-get update && sudo apt-get install -y \
  build-essential cmake ninja-build pkg-config \
  libcurl4-openssl-dev libxml2-dev libgtest-dev python3
```

### Configure & Build

**Debug build:**
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

**Release build (optimized):**
```bash
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
```

**Sanitizer build (AddressSanitizer + UndefinedBehaviorSanitizer):**
```bash
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-sanitize
```

---

## 6. Running Tests

Run all unit + HTTP integration/end-to-end tests (`111` CTest targets):

```bash
# Debug suite
ctest --test-dir build --output-on-failure

# Sanitizer suite (ASan + UBSan)
ctest --test-dir build-sanitize --output-on-failure
```

Run specific suites:
```bash
# Unit tests by filter
./build/tests/unit/webscout_unit_tests --gtest_filter="QueryEngineTest.*:Bm25Test.*"

# Verbose HTTP & end-to-end CLI integration tests
ctest --test-dir build -R HttpClientIntegration -V
```

---

## 7. CLI Usage

Show all available commands and flags:
```bash
./build/webscout --help
```

### 1. Crawl & Auto-Index Websites
```bash
./build/webscout crawl \
  https://developer.mozilla.org/en-US/docs/Web/HTTP \
  https://en.wikipedia.org/wiki/Search_engine \
  --index-dir data/index \
  --max-pages 50 \
  --max-depth 2 \
  --threads 2 \
  --delay-ms 500 \
  --same-origin \
  --auto-index \
  --log-level info
```

### 2. Index an Existing Crawl Store Separately
```bash
./build/webscout index \
  --input data/index/crawl.wscr \
  --index-dir data/index \
  --memory-mb 64 \
  --stem \
  --no-stopwords
```

*(Note: If `--stem` or `--no-stopwords` is passed during `index`, pass the matching flags to `search`.)*

### 3. Search the Index
```bash
# Default AND query with snippet highlighting
./build/webscout search "search engine" --index-dir data/index --highlight

# Exact quoted phrase search
./build/webscout search "\"web crawler\"" --index-dir data/index --highlight

# OR query with pagination and JSON output
./build/webscout search "http headers" --index-dir data/index --or --limit 5 --offset 0 --json
```

---

## 8. Roadmap (Remaining Enhancements)

- **Benchmarks (`benchmarks/`)**: Add `libbenchmark-dev` microbenchmarks for `Tokenizer`, `InvertedIndex` throughput, and `QueryEngine` p95/p99 latency.
- **Query & Index Optimizations**: Read-only `mmap` postings/lexicon access and Block-Max WAND pruning for multi-million-document collections.
- **Link Analysis (`src/ranking/`)**: Offline PageRank computation over `CrawledPage::outLinks` combined with BM25F.
- **Serving & UI (`src/search/`)**: Lightweight HTTP JSON API (`webscout serve`) and web search frontend.
