import path from "node:path";
import { AppError } from "../../shared/errors.js";
import {
  readDocumentStoreStats,
  readLexiconSummary,
} from "../../shared/binaryReaders.js";
import { sanitizeCollectionName } from "../index/index.service.js";
import {
  fetchLiveSuggestions,
  highlightQueryTerms,
  parseQueryIntent,
  searchLiveWeb,
} from "./liveFallback.js";
import { SiteDirectory } from "./siteDirectory.js";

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

function normalizeUrlForCompare(raw) {
  try {
    const u = new URL(raw);
    const host = u.hostname.replace(/^www\./i, "").toLowerCase();
    const pathname = u.pathname.replace(/\/+$/, "") || "/";
    return `${host}${pathname}${u.search}`;
  } catch {
    return String(raw || "").trim().toLowerCase();
  }
}

function levenshteinBounded(a, b, maxDist = 2) {
  const m = a.length;
  const n = b.length;
  if (Math.abs(m - n) > maxDist) return maxDist + 1;

  let prev = Array.from({ length: n + 1 }, (_, j) => j);
  for (let i = 1; i <= m; i += 1) {
    const curr = [i];
    let rowMin = i;
    for (let j = 1; j <= n; j += 1) {
      const cost = a[i - 1] === b[j - 1] ? 0 : 1;
      const val = Math.min(prev[j] + 1, curr[j - 1] + 1, prev[j - 1] + cost);
      curr.push(val);
      if (val < rowMin) rowMin = val;
    }
    if (rowMin > maxDist) return maxDist + 1;
    prev = curr;
  }
  return prev[n];
}

function buildDidYouMean(rawQuery, lexSummary, parseIntentResult) {
  if (!lexSummary?.terms?.length || parseIntentResult?.isUrl) return null;
  const tokens = rawQuery
    .toLowerCase()
    .split(/\s+/)
    .map((t) => t.replace(/^[^a-z0-9]+|[^a-z0-9]+$/gi, ""))
    .filter(Boolean);
  if (tokens.length === 0) return null;

  let changed = false;
  const corrected = tokens.map((tok) => {
    if (tok.length < 3 || lexSummary.termFreqMap.has(tok)) return tok;

    let bestTerm = tok;
    let bestDist = 3;
    let bestDf = 0;

    for (const candidate of lexSummary.terms) {
      if (Math.abs(candidate.term.length - tok.length) > 2) continue;
      if (candidate.term[0] !== tok[0]) continue;
      const d = levenshteinBounded(tok, candidate.term, 2);
      if (d < bestDist || (d === bestDist && candidate.docFreq > bestDf)) {
        bestDist = d;
        bestTerm = candidate.term;
        bestDf = candidate.docFreq;
      }
    }

    if (bestTerm !== tok) changed = true;
    return bestTerm;
  });

  if (!changed) return null;
  const suggestion = corrected.join(" ");
  return suggestion !== rawQuery.toLowerCase() ? suggestion : null;
}

export class SearchService {
  constructor({ config, runner, searchCache, liveFallback, siteDirectory }) {
    this.config = config;
    this.runner = runner;
    this.searchCache = searchCache;
    this.liveFallback = liveFallback ?? {
      searchLiveWeb,
      fetchLiveSuggestions,
    };
    this.siteDirectory = siteDirectory ?? new SiteDirectory(config.repoRoot);
  }

  async runEngineQuery({
    queryText,
    indexDirArg,
    limit,
    offset,
    operator,
    stem,
    noStopWords,
    highlight,
  }) {
    const args = [
      "search",
      queryText,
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

    try {
      return JSON.parse(stdout);
    } catch {
      throw new AppError(502, "INVALID_ENGINE_OUTPUT", "Failed to parse JSON from WebScout engine.");
    }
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
    const requestedOperator =
      params.operator === "and" || params.operator === "or" ? params.operator : "auto";
    const stem = parseBoolFlag(params.stem, false);
    const noStopWords =
      params.noStopWords === undefined || params.noStopWords === ""
        ? requestedOperator === "auto"
        : parseBoolFlag(params.noStopWords, false);
    const highlight = parseBoolFlag(params.highlight, true);
    const enableFallback = parseBoolFlag(params.fallback, true);

    const cacheKey = JSON.stringify({
      q: rawQuery,
      collection,
      limit,
      offset,
      operator: requestedOperator,
      stem,
      noStopWords,
      highlight,
      enableFallback,
    });

    const cached = this.searchCache.get(cacheKey);
    if (cached) {
      return { ...cached, cached: true };
    }

    const indexDir = path.join(this.config.dataDir, collection);
    let docStats = { documentCount: 0, totalTitleTokens: 0, totalBodyTokens: 0, avgTitleTokens: 0, avgBodyTokens: 0 };
    let lexSummary = { termCount: 0, totalPostings: 0, terms: [], termFreqMap: new Map(), topTermsByDf: [] };
    let hasLocalIndex = true;
    try {
      [docStats, lexSummary] = await Promise.all([
        readDocumentStoreStats(indexDir),
        readLexiconSummary(indexDir),
      ]);
    } catch (err) {
      if (err.code === "ENOENT") {
        hasLocalIndex = false;
      } else {
        throw err;
      }
    }

    const queryIntent = parseQueryIntent(rawQuery);
    const engineQuery = queryIntent.engineQuery || rawQuery;

    if (!hasLocalIndex && !enableFallback && this.siteDirectory.findMatches(rawQuery, queryIntent, 1).length === 0) {
      throw new AppError(404, "INDEX_NOT_FOUND", `Index collection '${collection}' not found.`);
    }

    let effectiveOperator = requestedOperator === "or" ? "or" : "and";
    let effectiveNoStopWords = noStopWords;
    let matchStrategy = queryIntent.isUrl ? "url-normalized" : "local-exact";
    let enginePayload = { totalHits: 0, queryTimeMicros: 0, normalizedTerms: [], results: [] };

    if (hasLocalIndex) {
      const target = await this.runner.detectExecutionTarget();
      const indexDirArg = target.type === "docker" ? this.runner.toContainerPath(indexDir) : indexDir;

      enginePayload = await this.runEngineQuery({
        queryText: engineQuery,
        indexDirArg,
        limit,
        offset,
        operator: effectiveOperator,
        stem,
        noStopWords: effectiveNoStopWords,
        highlight,
      });

      // Google-style automatic relaxation when auto mode returns 0 hits.
      if (requestedOperator === "auto" && (enginePayload.totalHits ?? 0) === 0) {
        const orPayload = await this.runEngineQuery({
          queryText: engineQuery,
          indexDirArg,
          limit,
          offset,
          operator: "or",
          stem,
          noStopWords: effectiveNoStopWords,
          highlight,
        });

        if ((orPayload.totalHits ?? 0) > 0) {
          enginePayload = orPayload;
          effectiveOperator = "or";
          matchStrategy = "or-fallback";
        } else if (effectiveNoStopWords) {
          // Handles stop-word-only queries like "why" or "how to".
          const relaxedPayload = await this.runEngineQuery({
            queryText: engineQuery,
            indexDirArg,
            limit,
            offset,
            operator: "or",
            stem,
            noStopWords: false,
            highlight,
          });
          if ((relaxedPayload.totalHits ?? 0) > 0) {
            enginePayload = relaxedPayload;
            effectiveOperator = "or";
            effectiveNoStopWords = false;
            matchStrategy = "stopword-relaxed";
          }
        }
      }
    }

    let results = (enginePayload.results || []).map((item) => {
      const meta = parseDisplayMeta(item.url);
      return {
        ...item,
        source: "local-index",
        ...meta,
      };
    });

    let totalHits = enginePayload.totalHits ?? 0;
    let queryTimeMicros = enginePayload.queryTimeMicros ?? 0;
    let normalizedTerms = enginePayload.normalizedTerms || [];
    let summaryCard = null;
    let sourceMode = "local-index";

    // Check lexicon for a typo fix and retry local C++20 engine first before external fallback.
    const didYouMean =
      hasLocalIndex && totalHits === 0 ? buildDidYouMean(rawQuery, lexSummary, queryIntent) : null;
    if (hasLocalIndex && totalHits === 0 && didYouMean && requestedOperator === "auto") {
      const target = await this.runner.detectExecutionTarget();
      const indexDirArg = target.type === "docker" ? this.runner.toContainerPath(indexDir) : indexDir;
      const correctedPayload = await this.runEngineQuery({
        queryText: didYouMean,
        indexDirArg,
        limit,
        offset,
        operator: "and",
        stem,
        noStopWords: true,
        highlight,
      });
      if ((correctedPayload.totalHits ?? 0) > 0) {
        enginePayload = correctedPayload;
        results = (correctedPayload.results || []).map((item) => ({
          ...item,
          source: "local-index",
          ...parseDisplayMeta(item.url),
        }));
        totalHits = correctedPayload.totalHits;
        normalizedTerms = correctedPayload.normalizedTerms || [];
        queryTimeMicros += correctedPayload.queryTimeMicros ?? 0;
        matchStrategy = "typo-auto-corrected";
      }
    }

    // Boost exact URL matches when the user pasted a link.
    let hasExactLocalUrlMatch = false;
    if (queryIntent.isUrl && results.length > 0) {
      const wantedUrl = normalizeUrlForCompare(queryIntent.normalizedUrl);
      const wantedHostOnly = !queryIntent.path || queryIntent.path === "/";
      results.sort((a, b) => {
        const aNorm = normalizeUrlForCompare(a.url);
        const bNorm = normalizeUrlForCompare(b.url);
        const aExact = wantedHostOnly
          ? a.host.toLowerCase() === queryIntent.host.toLowerCase()
          : aNorm === wantedUrl;
        const bExact = wantedHostOnly
          ? b.host.toLowerCase() === queryIntent.host.toLowerCase()
          : bNorm === wantedUrl;
        if (aExact !== bExact) return aExact ? -1 : 1;
        return b.score - a.score;
      });
      const topNorm = normalizeUrlForCompare(results[0].url);
      hasExactLocalUrlMatch = wantedHostOnly
        ? results[0].host.toLowerCase() === queryIntent.host.toLowerCase()
        : topNorm === wantedUrl;
    }

    const shouldUseLiveFallback =
      enableFallback &&
      offset === 0 &&
      (totalHits === 0 ||
        (queryIntent.isUrl && !hasExactLocalUrlMatch) ||
        (requestedOperator === "auto" && matchStrategy === "or-fallback"));

    if (shouldUseLiveFallback) {
      const t0 = process.hrtime.bigint();
      const liveData = await this.liveFallback.searchLiveWeb({
        queryIntent,
        limit,
        parseDisplayMeta,
      });
      const liveMicros = Number((process.hrtime.bigint() - t0) / 1000n);

      if (liveData.results.length > 0) {
        if (totalHits === 0) {
          results = liveData.results;
          totalHits = liveData.totalHits;
          normalizedTerms = liveData.normalizedTerms;
          summaryCard = liveData.summaryCard;
          sourceMode = "live-web";
          matchStrategy = "live-web-fallback";
          queryTimeMicros += liveMicros;
        } else {
          // Put exact URL / full-query live web hits first while keeping local partial matches below.
          const seen = new Set();
          const merged = [];
          const liveSliceCount = queryIntent.isUrl ? 3 : Math.max(3, Math.ceil(limit * 0.6));
          for (const item of [...liveData.results.slice(0, liveSliceCount), ...results]) {
            if (seen.has(item.url)) continue;
            seen.add(item.url);
            merged.push(item);
          }
          results = merged.slice(0, limit);
          totalHits = Math.max(totalHits, results.length);
          if (liveData.summaryCard) {
            summaryCard = liveData.summaryCard;
          }
          sourceMode = "hybrid";
          matchStrategy =
            queryIntent.isUrl && !hasExactLocalUrlMatch ? "url-live-hybrid" : "or-live-hybrid";
          queryTimeMicros += liveMicros;
        }
      }
    }

    // Prioritize exact official seeded websites (e.g. Meesho, Flipkart, ChatGPT, UIDAI, PAN Card) at #1.
    const officialHits =
      offset === 0 ? this.siteDirectory.findMatches(rawQuery, queryIntent, 3) : [];
    if (officialHits.length > 0) {
      const officialCards = officialHits.map((site) => {
        const meta = parseDisplayMeta(site.url);
        return {
          docId: `seed-${site._id}`,
          score: site.matchScore,
          url: site.url,
          title: site.name,
          description: site.description,
          snippet: highlightQueryTerms(site.description, rawQuery),
          source: "official-seed",
          category: site.category,
          ...meta,
        };
      });

      const seenUrls = new Set();
      const mergedOfficial = [];
      for (const item of [...officialCards, ...results]) {
        const key = normalizeUrlForCompare(item.url);
        if (seenUrls.has(key)) continue;
        seenUrls.add(key);
        mergedOfficial.push(item);
      }
      results = mergedOfficial.slice(0, limit);
      totalHits = Math.max(totalHits, results.length);
      if (normalizedTerms.length === 0) {
        normalizedTerms = rawQuery
          .toLowerCase()
          .split(/[^a-z0-9.+]+/i)
          .filter(Boolean);
      }

      const lead = officialCards[0];
      summaryCard = {
        title: lead.title.split("·")[0].trim(),
        subtitle: `${lead.host} · Official Seed Site`,
        url: lead.url,
        description: lead.description,
        keyPoints: [
          { label: "Official URL", value: lead.url },
          { label: "Category", value: lead.category || "Official Portal" },
          {
            label: "Index Coverage",
            value: `${docStats.documentCount.toLocaleString()} local docs · Seed Catalog`,
          },
        ],
      };

      sourceMode = results.some((r) => r.source === "local-index") ? "hybrid" : "official-seed";
      matchStrategy = "official-seed-first";
    }

    const termBreakdown = normalizedTerms.map((term) => ({
      term,
      docFreq: lexSummary.termFreqMap.get(term) ?? 0,
    }));

    if (!summaryCard) {
      const topResult = results[0] ?? null;
      summaryCard = topResult
        ? {
            title: topResult.title || rawQuery,
            subtitle: `${topResult.siteName} · ${
              topResult.source === "live-web" ? "Live Web Match" : "Top Ranked Match"
            }`,
            url: topResult.url,
            description:
              topResult.description ||
              (topResult.snippet || "").replace(/\[([^\]]+)\]/g, "$1"),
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
    }

    const response = {
      query: rawQuery,
      resolvedQuery: engineQuery !== rawQuery ? engineQuery : undefined,
      collection,
      operator: effectiveOperator,
      requestedOperator,
      noStopWords: effectiveNoStopWords,
      matchStrategy,
      sourceMode,
      limit,
      offset,
      totalHits,
      queryTimeMicros,
      normalizedTerms,
      termBreakdown,
      didYouMean,
      results,
      summaryCard,
      cached: false,
    };

    this.searchCache.set(cacheKey, response);
    return response;
  }

  async suggest({ q = "", collection, limit = 8, fallback = true } = {}) {
    const raw = String(q).trim();
    const prefix = raw.toLowerCase();
    const enableFallback = parseBoolFlag(fallback, true);
    const safeCollection = sanitizeCollectionName(collection, this.config.defaultCollection);
    const maxItems = parseIntBounded(limit, 8, 1, 20);
    const indexDir = path.join(this.config.dataDir, safeCollection);

    let lexSummary = null;
    try {
      lexSummary = await readLexiconSummary(indexDir);
    } catch (err) {
      if (err.code !== "ENOENT") {
        throw err;
      }
    }

    if (!prefix) {
      return {
        collection: safeCollection,
        suggestions: lexSummary
          ? lexSummary.topTermsByDf.slice(0, maxItems).map((t) => ({
              term: t.term,
              docFreq: t.docFreq,
            }))
          : [],
      };
    }

    const tokens = prefix.split(/\s+/).filter(Boolean);
    const lastToken = tokens[tokens.length - 1] ?? "";
    const leading = tokens.slice(0, -1).join(" ");

    const localMatches = lexSummary
      ? lexSummary.terms
          .filter((t) => t.term.startsWith(lastToken))
          .sort((a, b) => b.docFreq - a.docFreq || a.term.localeCompare(b.term))
          .slice(0, maxItems)
          .map((t) => ({
            term: leading ? `${leading} ${t.term}` : t.term,
            docFreq: t.docFreq,
            source: "local-index",
          }))
      : [];

    const officialMatches = !raw.startsWith("http")
      ? this.siteDirectory.suggest(raw, Math.min(4, maxItems))
      : [];

    const mergedBase = [...officialMatches];
    const seenBase = new Set(officialMatches.map((m) => m.term.toLowerCase()));
    for (const item of localMatches) {
      const k = item.term.toLowerCase();
      if (seenBase.has(k)) continue;
      seenBase.add(k);
      mergedBase.push(item);
      if (mergedBase.length >= maxItems) break;
    }

    if (!enableFallback || mergedBase.length >= 4 || raw.startsWith("http")) {
      return { collection: safeCollection, suggestions: mergedBase.slice(0, maxItems) };
    }

    const liveMatches = await this.liveFallback.fetchLiveSuggestions(raw, maxItems);
    const seen = new Set(mergedBase.map((m) => m.term.toLowerCase()));
    const merged = [...mergedBase];
    for (const item of liveMatches) {
      const key = item.term.toLowerCase();
      if (seen.has(key)) continue;
      seen.add(key);
      merged.push(item);
      if (merged.length >= maxItems) break;
    }

    return { collection: safeCollection, suggestions: merged };
  }
}
