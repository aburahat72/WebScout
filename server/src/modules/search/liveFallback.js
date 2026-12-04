import net from "node:net";

const WIKI_API = "https://en.wikipedia.org/w/api.php";
const DDG_API = "https://api.duckduckgo.com/";
const USER_AGENT = "WebScoutSearchEngine/1.0 (+https://github.com/Aburahat72/Webscout)";

const URL_NOISE_SEGMENTS = new Set([
  "wiki",
  "docs",
  "doc",
  "en",
  "en-us",
  "en-gb",
  "article",
  "articles",
  "index.html",
  "index.php",
]);

function isPrivateOrLoopbackHost(hostname) {
  const lower = hostname.toLowerCase();
  if (
    lower === "localhost" ||
    lower.endsWith(".local") ||
    lower.endsWith(".internal") ||
    lower === "::1"
  ) {
    return true;
  }
  const ipType = net.isIP(lower);
  if (ipType === 4) {
    const parts = lower.split(".").map((n) => Number.parseInt(n, 10));
    if (parts[0] === 10 || parts[0] === 127 || parts[0] === 0) return true;
    if (parts[0] === 169 && parts[1] === 254) return true;
    if (parts[0] === 192 && parts[1] === 168) return true;
    if (parts[0] === 172 && parts[1] >= 16 && parts[1] <= 31) return true;
  }
  if (ipType === 6 && (lower.startsWith("fc") || lower.startsWith("fd") || lower.startsWith("fe80"))) {
    return true;
  }
  return false;
}

export function parseQueryIntent(rawQuery) {
  const trimmed = String(rawQuery || "").trim();
  const hasExplicitScheme = /^https?:\/\//i.test(trimmed);
  const looksLikeBareDomain =
    !trimmed.includes(" ") &&
    /^[a-z0-9-]+(\.[a-z0-9-]+)+([/:?#].*)?$/i.test(trimmed);

  if (!hasExplicitScheme && !looksLikeBareDomain) {
    return {
      isUrl: false,
      rawQuery: trimmed,
      normalizedUrl: null,
      host: null,
      path: null,
      engineQuery: trimmed,
      wikiTitle: null,
    };
  }

  let parsed = null;
  try {
    parsed = new URL(hasExplicitScheme ? trimmed : `https://${trimmed}`);
  } catch {
    return {
      isUrl: false,
      rawQuery: trimmed,
      normalizedUrl: null,
      host: null,
      path: null,
      engineQuery: trimmed,
      wikiTitle: null,
    };
  }

  if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
    return {
      isUrl: false,
      rawQuery: trimmed,
      normalizedUrl: null,
      host: null,
      path: null,
      engineQuery: trimmed,
      wikiTitle: null,
    };
  }

  const host = parsed.hostname.replace(/^www\./i, "");
  const pathname = parsed.pathname || "/";
  const pathSegments = decodeURIComponent(pathname)
    .split("/")
    .map((s) => s.trim())
    .filter(Boolean);

  let wikiTitle = null;
  if (host.endsWith("wikipedia.org") && pathSegments[0]?.toLowerCase() === "wiki" && pathSegments[1]) {
    wikiTitle = pathSegments.slice(1).join(" ").replace(/_/g, " ");
  }

  const meaningfulPathWords = pathSegments
    .filter((seg) => !URL_NOISE_SEGMENTS.has(seg.toLowerCase()))
    .join(" ")
    .replace(/[-_+.:~]+/g, " ")
    .replace(/\s+/g, " ")
    .trim();

  const hostBrand = host
    .replace(/^en\./i, "")
    .replace(/\.(org|com|net|edu|gov|io|dev|in|co\.uk)$/i, "")
    .replace(/\./g, " ")
    .trim();

  const engineQuery = meaningfulPathWords || hostBrand || host;

  return {
    isUrl: true,
    rawQuery: trimmed,
    normalizedUrl: parsed.toString(),
    host,
    path: pathname,
    engineQuery,
    wikiTitle,
  };
}

function stripHtml(html = "") {
  return String(html)
    .replace(/<[^>]+>/g, " ")
    .replace(/&quot;/g, '"')
    .replace(/&#0?39;/g, "'")
    .replace(/&amp;/g, "&")
    .replace(/&lt;/g, "<")
    .replace(/&gt;/g, ">")
    .replace(/\s+/g, " ")
    .trim();
}

export function highlightQueryTerms(text, query) {
  const clean = String(text || "");
  const terms = String(query || "")
    .toLowerCase()
    .split(/[^a-z0-9]+/i)
    .filter((t) => t.length >= 2);
  if (!clean || terms.length === 0) return clean;

  const escaped = [...new Set(terms)].map((t) => t.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
  const re = new RegExp(`\\b(${escaped.join("|")})\\b`, "gi");
  return clean.replace(re, "[$1]");
}

async function fetchJsonWithTimeout(url, timeoutMs = 4500) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const res = await fetch(url, {
      signal: controller.signal,
      headers: {
        "User-Agent": USER_AGENT,
        Accept: "application/json",
      },
    });
    if (!res.ok) return null;
    return await res.json();
  } catch {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

async function fetchDirectUrlPreview(targetUrl, timeoutMs = 2500) {
  let parsed;
  try {
    parsed = new URL(targetUrl);
  } catch {
    return null;
  }
  if (isPrivateOrLoopbackHost(parsed.hostname)) {
    return null;
  }

  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const res = await fetch(parsed.toString(), {
      signal: controller.signal,
      redirect: "follow",
      headers: {
        "User-Agent": USER_AGENT,
        Accept: "text/html,application/xhtml+xml",
      },
    });
    if (!res.ok) return null;
    const contentType = res.headers.get("content-type") || "";
    if (!contentType.includes("text/html")) {
      return {
        url: res.url || parsed.toString(),
        title: `${parsed.hostname}${parsed.pathname !== "/" ? parsed.pathname : ""}`,
        description: `Direct URL (${contentType || "resource"})`,
      };
    }

    const html = (await res.text()).slice(0, 64_000);
    const titleMatch = html.match(/<title[^>]*>([\s\S]*?)<\/title>/i);
    const descMatch =
      html.match(/<meta[^>]+name=["']description["'][^>]+content=["']([\s\S]*?)["']/i) ||
      html.match(/<meta[^>]+content=["']([\s\S]*?)["'][^>]+name=["']description["']/i) ||
      html.match(/<meta[^>]+property=["']og:description["'][^>]+content=["']([\s\S]*?)["']/i);

    const title = stripHtml(titleMatch?.[1] || "") || parsed.hostname;
    const description =
      stripHtml(descMatch?.[1] || "") || `Live web page at ${res.url || parsed.toString()}`;

    return {
      url: res.url || parsed.toString(),
      title,
      description,
    };
  } catch {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

async function queryWikipedia(searchText, { exactTitle = null, limit = 10 } = {}) {
  const results = [];
  const seenUrls = new Set();

  if (exactTitle) {
    const exactParams = new URLSearchParams({
      action: "query",
      titles: exactTitle,
      prop: "extracts|info",
      exintro: "1",
      explaintext: "1",
      exchars: "320",
      inprop: "url",
      redirects: "1",
      format: "json",
    });
    const exactData = await fetchJsonWithTimeout(`${WIKI_API}?${exactParams.toString()}`);
    const pages = Object.values(exactData?.query?.pages || {});
    for (const p of pages) {
      if (p.missing !== undefined || !p.fullurl) continue;
      seenUrls.add(p.fullurl);
      results.push({
        url: p.fullurl,
        title: `${p.title} - Wikipedia`,
        description: p.extract || `Wikipedia article for ${p.title}.`,
        score: 10.0,
      });
    }
  }

  const searchParams = new URLSearchParams({
    action: "query",
    list: "search",
    srsearch: searchText,
    srlimit: String(Math.min(10, limit)),
    srprop: "snippet|wordcount",
    format: "json",
  });
  const searchData = await fetchJsonWithTimeout(`${WIKI_API}?${searchParams.toString()}`);
  const items = searchData?.query?.search || [];

  items.forEach((item, idx) => {
    const slug = encodeURIComponent(item.title.replace(/ /g, "_"));
    const url = `https://en.wikipedia.org/wiki/${slug}`;
    if (seenUrls.has(url)) return;
    seenUrls.add(url);
    const cleanSnippet = stripHtml(item.snippet || "");
    results.push({
      url,
      title: `${item.title} - Wikipedia`,
      description: cleanSnippet || `Wikipedia encyclopedia article on ${item.title}.`,
      score: Math.max(1.0, 9.5 - idx * 0.65),
    });
  });

  return results;
}

async function queryDuckDuckGo(searchText) {
  const params = new URLSearchParams({
    q: searchText,
    format: "json",
    no_html: "1",
    skip_disambig: "1",
  });
  const ddg = await fetchJsonWithTimeout(`${DDG_API}?${params.toString()}`);
  if (!ddg) return { abstract: null, items: [] };

  const items = [];
  if (Array.isArray(ddg.Results)) {
    for (const r of ddg.Results) {
      if (r.FirstURL && r.Text) {
        items.push({
          url: r.FirstURL,
          title: r.Text,
          description: ddg.AbstractText || `Official website: ${r.FirstURL}`,
          score: 10.8,
        });
      }
    }
  }
  if (ddg.AbstractURL && ddg.AbstractText) {
    items.push({
      url: ddg.AbstractURL,
      title: ddg.Heading ? `${ddg.Heading} (${ddg.AbstractSource || "Instant Answer"})` : ddg.AbstractURL,
      description: ddg.AbstractText,
      score: 9.8,
    });
  }

  const flattenTopics = (list = []) => {
    for (const entry of list) {
      if (entry.FirstURL && entry.Text) {
        items.push({
          url: entry.FirstURL,
          title: entry.Text.split(" - ")[0].slice(0, 90),
          description: entry.Text,
          score: 7.2,
        });
      } else if (Array.isArray(entry.Topics)) {
        flattenTopics(entry.Topics);
      }
      if (items.length >= 6) break;
    }
  };
  flattenTopics(ddg.RelatedTopics);

  return {
    abstract: ddg.AbstractText
      ? {
          title: ddg.Heading || searchText,
          source: ddg.AbstractSource || "DuckDuckGo",
          url: ddg.AbstractURL,
          text: ddg.AbstractText,
        }
      : null,
    items,
  };
}

export async function searchLiveWeb({ queryIntent, limit = 10, parseDisplayMeta }) {
  const searchQuery = queryIntent.wikiTitle || queryIntent.engineQuery || queryIntent.rawQuery;

  const [wikiResults, ddgPayload, directPage] = await Promise.all([
    queryWikipedia(searchQuery, { exactTitle: queryIntent.wikiTitle, limit }),
    queryDuckDuckGo(searchQuery),
    queryIntent.isUrl && !queryIntent.wikiTitle
      ? fetchDirectUrlPreview(queryIntent.normalizedUrl)
      : Promise.resolve(null),
  ]);

  const combined = [];
  const seen = new Set();

  const pushUnique = (entry) => {
    if (!entry?.url || seen.has(entry.url)) return;
    seen.add(entry.url);
    combined.push(entry);
  };

  if (directPage) {
    pushUnique({
      ...directPage,
      score: 10.5,
    });
  }
  for (const w of wikiResults) pushUnique(w);
  for (const d of ddgPayload.items) pushUnique(d);

  // If a pasted unknown URL blocked preview and slug matched nothing, search host info + expose direct card.
  if (queryIntent.isUrl && combined.length === 0) {
    const hostResults = await queryWikipedia(queryIntent.host, { limit: 4 });
    pushUnique({
      url: queryIntent.normalizedUrl,
      title: queryIntent.host,
      description: `Direct link for ${queryIntent.normalizedUrl}. Open link directly or crawl it into WebScout.`,
      score: 9.0,
    });
    for (const h of hostResults) pushUnique(h);
  }

  const formatted = combined.slice(0, limit).map((item, idx) => {
    const meta = parseDisplayMeta(item.url);
    return {
      docId: `live-${idx}`,
      score: item.score,
      url: item.url,
      title: item.title,
      description: item.description,
      snippet: highlightQueryTerms(item.description, searchQuery),
      source: "live-web",
      ...meta,
    };
  });

  const top = formatted[0] ?? null;
  const summaryCard = top
    ? {
        title: ddgPayload.abstract?.title || top.title.replace(/ - Wikipedia$/, ""),
        subtitle: `${top.siteName} · Live Web Fallback`,
        url: ddgPayload.abstract?.url || top.url,
        description: ddgPayload.abstract?.text || top.description,
        keyPoints: [
          { label: "Source Origin", value: top.host },
          { label: "Retrieval Mode", value: "Live Web Fallback (Wikipedia + DDG)" },
          { label: "Live Matches", value: `${formatted.length} web results returned` },
        ],
      }
    : null;

  return {
    results: formatted,
    summaryCard,
    totalHits: formatted.length,
    normalizedTerms: searchQuery
      .toLowerCase()
      .split(/[^a-z0-9]+/i)
      .filter(Boolean)
      .slice(0, 8),
  };
}

export async function fetchLiveSuggestions(prefix, limit = 7) {
  const clean = String(prefix || "").trim();
  if (clean.length < 2) return [];

  const params = new URLSearchParams({
    action: "opensearch",
    search: clean,
    limit: String(Math.min(10, limit)),
    namespace: "0",
    format: "json",
  });
  const data = await fetchJsonWithTimeout(`${WIKI_API}?${params.toString()}`, 2200);
  if (!Array.isArray(data) || !Array.isArray(data[1])) return [];

  return data[1].slice(0, limit).map((title) => ({
    term: title,
    docFreq: null,
    source: "live-web",
  }));
}
