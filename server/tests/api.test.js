import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import test from "node:test";

import { createApp } from "../src/app.js";
import { REPO_ROOT } from "../src/config/env.js";
import {
  readCrawlSummary,
  readDocumentStoreStats,
  readLexiconSummary,
} from "../src/shared/binaryReaders.js";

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

  const { app } = createApp({ runner: mockRunner });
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

    const badCrawlRes = await fetch(`${baseUrl}/api/crawl`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ seedUrls: ["ftp://bad.example"] }),
    });
    assert.equal(badCrawlRes.status, 400);
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
});
