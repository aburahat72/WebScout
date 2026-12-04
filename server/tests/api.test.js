import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import test from "node:test";

import { createApp } from "../src/app.js";
import { REPO_ROOT } from "../src/config/env.js";
import { parseQueryIntent } from "../src/modules/search/liveFallback.js";
import {
  readCrawlSummary,
  readDocumentStoreStats,
  readLexiconSummary,
} from "../src/shared/binaryReaders.js";

function createTempIndexFixture() {
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), "webscout-test-"));
  const indexDir = path.join(dataDir, "index");
  fs.mkdirSync(indexDir, { recursive: true });

  // Write valid docs.idx header (WSIX v1, 2 docs)
  const idxBuf = Buffer.alloc(32);
  idxBuf.write("WSIX", 0, 4, "ascii");
  idxBuf.writeUInt32LE(1, 4);
  idxBuf.writeUInt32LE(2, 8);
  idxBuf.writeBigUInt64LE(10n, 16);
  idxBuf.writeBigUInt64LE(200n, 24);
  fs.writeFileSync(path.join(indexDir, "docs.idx"), idxBuf);

  // Write valid lexicon.bin (WSLX v1, 3 terms: search, engine, why)
  const entries = [
    { term: "search", df: 2 },
    { term: "engine", df: 1 },
    { term: "why", df: 1 },
  ];
  const lexParts = [];
  const lexHeader = Buffer.alloc(24);
  lexHeader.write("WSLX", 0, 4, "ascii");
  lexHeader.writeUInt32LE(1, 4);
  lexHeader.writeBigUInt64LE(BigInt(entries.length), 8);
  lexHeader.writeBigUInt64LE(4n, 16);
  lexParts.push(lexHeader);

  for (const entry of entries) {
    const termBuf = Buffer.from(entry.term, "utf8");
    const rec = Buffer.alloc(2 + termBuf.length + 16);
    rec.writeUInt16LE(termBuf.length, 0);
    termBuf.copy(rec, 2);
    rec.writeUInt32LE(entry.df, 2 + termBuf.length);
    lexParts.push(rec);
  }
  fs.writeFileSync(path.join(indexDir, "lexicon.bin"), Buffer.concat(lexParts));

  return {
    dataDir,
    cleanup() {
      fs.rmSync(dataDir, { recursive: true, force: true });
    },
  };
}

test("binaryReaders decode real DocumentStore, Lexicon, and CrawlStore stats", async () => {
  assert.ok(fs.existsSync(path.join(REPO_ROOT, "CMakeLists.txt")));
  const indexDir = path.join(REPO_ROOT, "data", "index");
  if (!fs.existsSync(path.join(indexDir, "docs.idx"))) {
    return;
  }

  const docStats = await readDocumentStoreStats(indexDir);
  assert.ok(docStats.documentCount > 0);
  assert.ok(docStats.avgBodyTokens > 0);

  const lexStats = await readLexiconSummary(indexDir);
  assert.ok(lexStats.termCount > 0);
  assert.ok(lexStats.terms.length === lexStats.termCount);

  const crawlStats = await readCrawlSummary(indexDir);
  assert.ok(crawlStats.crawledRecords > 0);
  assert.ok(crawlStats.topOrigins.length > 0);
});

test("Express modular monolith routes handle stats, suggest, search, and validation", async () => {
  const mockRunner = {
    async detectExecutionTarget() {
      return { type: "local", bin: "/mock/webscout" };
    },
    toContainerPath(p) {
      return p;
    },
    async run(args) {
      assert.equal(args[0], "search");
      return {
        stdout: JSON.stringify({
          totalHits: 1,
          queryTimeMicros: 420,
          normalizedTerms: ["search", "engine"],
          results: [
            {
              docId: 0,
              score: 2.8412,
              url: "https://en.wikipedia.org/wiki/Search_engine",
              title: "Search engine - Wikipedia",
              description: "A web search engine retrieves documents across the web.",
              snippet: "A web [search] [engine] is a software system.",
            },
          ],
        }),
        stderr: "",
      };
    },
  };

  const fixture = createTempIndexFixture();
  const { app } = createApp({ runner: mockRunner, dataDir: fixture.dataDir });
  const server = app.listen(0);
  const { port } = server.address();
  const baseUrl = `http://127.0.0.1:${port}`;

  try {
    const healthRes = await fetch(`${baseUrl}/api/health`);
    assert.equal(healthRes.status, 200);
    const health = await healthRes.json();
    assert.equal(health.status, "ok");
    assert.equal(health.architecture, "modular-monolith");

    const colsRes = await fetch(`${baseUrl}/api/index/collections`);
    assert.equal(colsRes.status, 200);
    const cols = await colsRes.json();
    assert.ok(Array.isArray(cols.collections));

    const badSearchRes = await fetch(`${baseUrl}/api/search?q=`);
    assert.equal(badSearchRes.status, 400);

    if (cols.collections.length > 0) {
      const colName = cols.collections[0].name;

      const suggestRes = await fetch(`${baseUrl}/api/suggest?q=se&collection=${colName}`);
      assert.equal(suggestRes.status, 200);
      const suggest = await suggestRes.json();
      assert.ok(Array.isArray(suggest.suggestions));

      const searchRes = await fetch(
        `${baseUrl}/api/search?q=${encodeURIComponent("search engine")}&collection=${colName}`
      );
      assert.equal(searchRes.status, 200);
      const payload = await searchRes.json();
      assert.equal(payload.totalHits, 1);
      assert.equal(payload.results[0].siteName, "Wikipedia");
      assert.ok(payload.summaryCard !== null);

      // Second identical call should hit in-memory LRU cache.
      const cachedRes = await fetch(
        `${baseUrl}/api/search?q=${encodeURIComponent("search engine")}&collection=${colName}`
      );
      const cachedPayload = await cachedRes.json();
      assert.equal(cachedPayload.cached, true);
    }

    // Public crawl & index rebuild are blocked (403) when ADMIN_API_KEY is unset.
    const publicCrawlRes = await fetch(`${baseUrl}/api/crawl`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ seedUrls: ["https://example.com"] }),
    });
    assert.equal(publicCrawlRes.status, 403);

    const publicRebuildRes = await fetch(`${baseUrl}/api/index/rebuild`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ collection: "index" }),
    });
    assert.equal(publicRebuildRes.status, 403);
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fixture.cleanup();
  }
});

test("Google-style query relaxation, URL normalization, and live fallback work together", async () => {
  const wikiIntent = parseQueryIntent("https://en.wikipedia.org/wiki/Artificial_intelligence");
  assert.equal(wikiIntent.isUrl, true);
  assert.equal(wikiIntent.wikiTitle, "Artificial intelligence");
  assert.equal(wikiIntent.engineQuery, "Artificial intelligence");

  const calls = [];
  const mockRunner = {
    async detectExecutionTarget() {
      return { type: "local", bin: "/mock/webscout" };
    },
    toContainerPath(p) {
      return p;
    },
    async run(args) {
      calls.push(args);
      const query = args[1];
      const hasOr = args.includes("--or");
      const hasNoStop = args.includes("--no-stopwords");

      // Simulate stopword-only query ("why"): fails with --no-stopwords, matches when relaxed
      if (query === "why" && hasNoStop) {
        return {
          stdout: JSON.stringify({ totalHits: 0, queryTimeMicros: 50, normalizedTerms: [], results: [] }),
          stderr: "",
        };
      }
      if (query === "why" && !hasNoStop) {
        return {
          stdout: JSON.stringify({
            totalHits: 1,
            queryTimeMicros: 90,
            normalizedTerms: ["why"],
            results: [
              {
                docId: 3,
                score: 1.5,
                url: "https://developer.mozilla.org/en-US/docs/Learn",
                title: "Learn web development | MDN",
                snippet: "[Why] learn web standards.",
              },
            ],
          }),
          stderr: "",
        };
      }

      // Simulate multi-word query returning 0 in AND mode, 1 in OR fallback
      if (query === "compiler engine" && !hasOr) {
        return {
          stdout: JSON.stringify({ totalHits: 0, queryTimeMicros: 80, normalizedTerms: ["compiler", "engine"], results: [] }),
          stderr: "",
        };
      }
      if (query === "compiler engine" && hasOr) {
        return {
          stdout: JSON.stringify({
            totalHits: 1,
            queryTimeMicros: 110,
            normalizedTerms: ["compiler", "engine"],
            results: [
              {
                docId: 2,
                score: 2.1,
                url: "https://en.wikipedia.org/wiki/Search_engine",
                title: "Search engine - Wikipedia",
                snippet: "A web search [engine].",
              },
            ],
          }),
          stderr: "",
        };
      }

      // Unindexed topic triggers live fallback
      return {
        stdout: JSON.stringify({ totalHits: 0, queryTimeMicros: 40, normalizedTerms: ["quantum"], results: [] }),
        stderr: "",
      };
    },
  };

  const mockLiveFallback = {
    async searchLiveWeb({ queryIntent, parseDisplayMeta }) {
      const url = "https://en.wikipedia.org/wiki/Quantum_computing";
      return {
        totalHits: 1,
        normalizedTerms: [queryIntent.engineQuery.toLowerCase()],
        results: [
          {
            docId: "live-0",
            score: 9.5,
            url,
            title: "Quantum computing - Wikipedia",
            description: "Quantum computing uses quantum-mechanical phenomena.",
            snippet: "[Quantum] computing uses quantum mechanics.",
            source: "live-web",
            ...parseDisplayMeta(url),
          },
        ],
        summaryCard: {
          title: "Quantum computing",
          subtitle: "Wikipedia · Live Web Fallback",
          url,
          description: "Quantum computing uses quantum-mechanical phenomena.",
          keyPoints: [],
        },
      };
    },
    async fetchLiveSuggestions() {
      return [{ term: "Quantum computing", docFreq: null, source: "live-web" }];
    },
  };

  const fixture = createTempIndexFixture();
  const { app } = createApp({
    runner: mockRunner,
    liveFallback: mockLiveFallback,
    adminApiKey: "test-secret",
    dataDir: fixture.dataDir,
  });
  const server = app.listen(0);
  const { port } = server.address();
  const baseUrl = `http://127.0.0.1:${port}`;

  try {
    const unauthPresets = await fetch(`${baseUrl}/api/crawl/presets`);
    assert.equal(unauthPresets.status, 401);

    const presetsRes = await fetch(`${baseUrl}/api/crawl/presets`, {
      headers: { "x-admin-key": "test-secret" },
    });
    const presetsJson = await presetsRes.json();
    assert.equal(presetsRes.status, 200);
    assert.ok(presetsJson.presets.some((p) => p.id === "general-knowledge" && p.urls.length >= 20));
    assert.ok(presetsJson.presets.some((p) => p.id === "essential-web" && p.urls.length >= 75));

    const badCrawlRes = await fetch(`${baseUrl}/api/crawl`, {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        "x-admin-key": "test-secret",
      },
      body: JSON.stringify({ seedUrls: ["ftp://bad.example"] }),
    });
    assert.equal(badCrawlRes.status, 400);

    // Official brand/service searches rank the exact official site #1 above Wikipedia.
    const officialChecks = [
      ["meesho", "https://www.meesho.com/"],
      ["flipkart", "https://www.flipkart.com/"],
      ["amazon", "https://www.amazon.in/"],
      ["aadhar card", "https://uidai.gov.in/en/"],
      ["pan card", "https://www.incometax.gov.in/iec/foportal/"],
      ["chat gpt", "https://chatgpt.com/"],
      ["gemini", "https://gemini.google.com/"],
      ["claude", "https://claude.ai/"],
      ["deepseek", "https://www.deepseek.com/"],
      ["razorpay", "https://razorpay.com/"],
      ["apple", "https://www.apple.com/"],
      ["maps", "https://maps.google.com/"],
      ["github", "https://github.com/"],
      ["mdn docs", "https://developer.mozilla.org/en-US/"],
    ];
    for (const [q, expectedUrl] of officialChecks) {
      const r = await fetch(`${baseUrl}/api/search?q=${encodeURIComponent(q)}&collection=index`);
      const j = await r.json();
      assert.equal(r.status, 200);
      assert.equal(j.results[0].url, expectedUrl, `Expected ${expectedUrl} at #1 for "${q}"`);
      assert.equal(j.results[0].source, "official-seed");
    }

    const meeshoSug = await (await fetch(`${baseUrl}/api/suggest?q=meesh&collection=index`)).json();
    assert.equal(meeshoSug.suggestions[0].term, "Meesho");

    const whyRes = await fetch(`${baseUrl}/api/search?q=why&collection=index`);
    const whyJson = await whyRes.json();
    assert.equal(whyRes.status, 200);
    assert.equal(whyJson.totalHits, 1);
    assert.equal(whyJson.matchStrategy, "stopword-relaxed");

    // Explicit fallback=false isolates pure local C++20 OR relaxation.
    const orRes = await fetch(
      `${baseUrl}/api/search?q=${encodeURIComponent("compiler engine")}&collection=index&fallback=false`
    );
    const orJson = await orRes.json();
    assert.equal(orRes.status, 200);
    assert.equal(orJson.totalHits, 1);
    assert.equal(orJson.sourceMode, "local-index");
    assert.equal(orJson.operator, "or");
    assert.equal(orJson.matchStrategy, "or-fallback");

    // Typo in pure local mode produces Did-You-Mean from lexicon.bin.
    const typoRes = await fetch(`${baseUrl}/api/search?q=serch&collection=index&fallback=false`);
    const typoJson = await typoRes.json();
    assert.equal(typoRes.status, 200);
    assert.equal(typoJson.totalHits, 0);
    assert.equal(typoJson.didYouMean, "search");

    // Safety net is ON by default so missed/unindexed searches never fail.
    const hybridRes = await fetch(
      `${baseUrl}/api/search?q=${encodeURIComponent("compiler engine")}&collection=index`
    );
    const hybridJson = await hybridRes.json();
    assert.equal(hybridRes.status, 200);
    assert.equal(hybridJson.sourceMode, "hybrid");
    assert.equal(hybridJson.matchStrategy, "or-live-hybrid");

    const liveRes = await fetch(
      `${baseUrl}/api/search?q=${encodeURIComponent("quantum computing")}&collection=index`
    );
    const liveJson = await liveRes.json();
    assert.equal(liveRes.status, 200);
    assert.equal(liveJson.sourceMode, "live-web");
    assert.equal(liveJson.results[0].url, "https://en.wikipedia.org/wiki/Quantum_computing");

    const sugRes = await fetch(`${baseUrl}/api/suggest?q=quantum&collection=index`);
    const sugJson = await sugRes.json();
    assert.equal(sugRes.status, 200);
    assert.ok(sugJson.suggestions.some((s) => s.term === "Quantum computing"));
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fixture.cleanup();
  }
});
