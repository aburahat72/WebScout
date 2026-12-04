import path from "node:path";
import { AppError } from "../../shared/errors.js";
import {
  readDocumentStoreStats,
  readLexiconSummary,
} from "../../shared/binaryReaders.js";
import { sanitizeCollectionName } from "../index/index.service.js";

function parseDisplayMeta(rawUrl) {
  try {
    const u = new URL(rawUrl);
    const host = u.hostname.replace(/^www\./, "");
    const parts = u.pathname.split("/").filter(Boolean);
    const breadcrumb = parts.length > 0 ? `${u.origin} › ${parts.join(" › ")}` : u.origin;

    let siteName = host;
    if (host === "en.wikipedia.org") siteName = "Wikipedia";
    else if (host === "developer.mozilla.org") siteName = "MDN Web Docs";
    else if (host === "uidai.gov.in") siteName = "UIDAI · Aadhaar";
    else if (host.includes(".")) {
      const base = host.split(".")[0];
      siteName = base.charAt(0).toUpperCase() + base.slice(1);
    }

    return { host, siteName, breadcrumb };
  } catch {
    return { host: "webscout", siteName: "WebScout", breadcrumb: rawUrl };
  }
}

function parseBoolFlag(value, defaultValue = false) {
  if (value === undefined || value === null || value === "") return defaultValue;
  return value === true || value === "true" || value === "1";
}

function parseIntBounded(value, fallback, min, max) {
  if (value === undefined || value === null || value === "") return fallback;
  const parsed = Number.parseInt(String(value), 10);
  if (!Number.isInteger(parsed)) return fallback;
  return Math.max(min, Math.min(max, parsed));
}

export class SearchService {
  constructor({ config, runner, searchCache }) {
    this.config = config;
    this.runner = runner;
    this.searchCache = searchCache;
  }

  async search(params = {}) {
    const rawQuery = typeof params.q === "string" ? params.q.trim() : "";
    if (!rawQuery) {
      throw new AppError(400, "MISSING_QUERY", "Query parameter 'q' is required.");
    }
    if (rawQuery.length > 512) {
      throw new AppError(400, "QUERY_TOO_LONG", "Query must be 512 characters or fewer.");
    }

    const collection = sanitizeCollectionName(params.collection, this.config.defaultCollection);
    const limit = parseIntBounded(params.limit, 10, 1, 50);
    const offset = parseIntBounded(params.offset, 0, 0, 10_000);
    const operator = params.operator === "or" ? "or" : "and";
    const stem = parseBoolFlag(params.stem, false);
    const noStopWords = parseBoolFlag(params.noStopWords, false);
    const highlight = parseBoolFlag(params.highlight, true);

    const cacheKey = JSON.stringify({
      q: rawQuery,
      collection,
      limit,
      offset,
      operator,
      stem,
      noStopWords,
      highlight,
    });

    const cached = this.searchCache.get(cacheKey);
    if (cached) {
      return { ...cached, cached: true };
    }

    const indexDir = path.join(this.config.dataDir, collection);
    let docStats;
    let lexSummary;
    try {
      [docStats, lexSummary] = await Promise.all([
        readDocumentStoreStats(indexDir),
        readLexiconSummary(indexDir),
      ]);
    } catch (err) {
      if (err.code === "ENOENT") {
        throw new AppError(404, "INDEX_NOT_FOUND", `Index collection '${collection}' not found.`);
      }
      throw err;
    }

    const target = await this.runner.detectExecutionTarget();
    const indexDirArg = target.type === "docker" ? this.runner.toContainerPath(indexDir) : indexDir;

    const args = [
      "search",
      rawQuery,
      "--index-dir",
      indexDirArg,
      "--limit",
      String(limit),
      "--offset",
      String(offset),
      "--json",
      "--log-level",
      "error",
    ];
    if (operator === "or") args.push("--or");
    if (stem) args.push("--stem");
    if (noStopWords) args.push("--no-stopwords");
    if (highlight) args.push("--highlight");

    let stdout;
    try {
      ({ stdout } = await this.runner.run(args, { timeoutMs: 10_000 }));
    } catch (err) {
      throw new AppError(502, "ENGINE_EXECUTION_FAILED", err.stderr || err.message);
    }

    let enginePayload;
    try {
      enginePayload = JSON.parse(stdout);
    } catch {
      throw new AppError(502, "INVALID_ENGINE_OUTPUT", "Failed to parse JSON from WebScout engine.");
    }

    const results = (enginePayload.results || []).map((item) => {
      const meta = parseDisplayMeta(item.url);
      return {
        ...item,
        ...meta,
      };
    });

    const normalizedTerms = enginePayload.normalizedTerms || [];
    const termBreakdown = normalizedTerms.map((term) => ({
      term,
      docFreq: lexSummary.termFreqMap.get(term) ?? 0,
    }));

    const topResult = results[0] ?? null;
    const summaryCard = topResult
      ? {
          title: topResult.title || rawQuery,
          subtitle: `${topResult.siteName} · Top Ranked Match`,
          url: topResult.url,
          description:
            topResult.description ||
            topResult.snippet.replace(/\[([^\]]+)\]/g, "$1"),
          keyPoints: [
            {
              label: "Source Origin",
              value: topResult.host,
            },
            {
              label: "Relevance Score",
              value: `BM25F ${topResult.score.toFixed(4)}`,
            },
            {
              label: "Index Coverage",
              value: `${docStats.documentCount.toLocaleString()} docs · ${lexSummary.termCount.toLocaleString()} terms`,
            },
          ],
        }
      : null;

    const response = {
      query: rawQuery,
      collection,
      operator,
      limit,
      offset,
      totalHits: enginePayload.totalHits ?? 0,
      queryTimeMicros: enginePayload.queryTimeMicros ?? 0,
      normalizedTerms,
      termBreakdown,
      results,
      summaryCard,
      cached: false,
    };

    this.searchCache.set(cacheKey, response);
    return response;
  }

  async suggest({ q = "", collection, limit = 8 } = {}) {
    const prefix = String(q).trim().toLowerCase();
    const safeCollection = sanitizeCollectionName(collection, this.config.defaultCollection);
    const maxItems = parseIntBounded(limit, 8, 1, 20);
    const indexDir = path.join(this.config.dataDir, safeCollection);

    let lexSummary;
    try {
      lexSummary = await readLexiconSummary(indexDir);
    } catch (err) {
      if (err.code === "ENOENT") {
        return { collection: safeCollection, suggestions: [] };
      }
      throw err;
    }

    if (!prefix) {
      return {
        collection: safeCollection,
        suggestions: lexSummary.topTermsByDf.slice(0, maxItems).map((t) => ({
          term: t.term,
          docFreq: t.docFreq,
        })),
      };
    }

    const tokens = prefix.split(/\s+/).filter(Boolean);
    const lastToken = tokens[tokens.length - 1] ?? "";
    const leading = tokens.slice(0, -1).join(" ");

    const matches = lexSummary.terms
      .filter((t) => t.term.startsWith(lastToken))
      .sort((a, b) => b.docFreq - a.docFreq || a.term.localeCompare(b.term))
      .slice(0, maxItems)
      .map((t) => ({
        term: leading ? `${leading} ${t.term}` : t.term,
        docFreq: t.docFreq,
      }));

    return { collection: safeCollection, suggestions: matches };
  }
}
