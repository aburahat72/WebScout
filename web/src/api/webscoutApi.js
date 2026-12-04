const API_BASE = import.meta.env.VITE_API_BASE_URL || "";

async function request(path, options = {}) {
  const res = await fetch(`${API_BASE}${path}`, {
    headers: {
      "Content-Type": "application/json",
      ...(options.headers || {}),
    },
    ...options,
  });

  const data = await res.json().catch(() => ({}));
  if (!res.ok) {
    throw new Error(data?.error?.message || `Request failed (${res.status})`);
  }
  return data;
}

export function fetchHealth() {
  return request("/api/health");
}

export function fetchCollections() {
  return request("/api/index/collections");
}

export function fetchIndexStats(collection) {
  const params = new URLSearchParams();
  if (collection) params.set("collection", collection);
  return request(`/api/index/stats?${params.toString()}`);
}

export function searchIndex({
  q,
  collection,
  limit = 10,
  offset = 0,
  operator = "auto",
  stem = false,
  noStopWords = true,
}) {
  const params = new URLSearchParams({
    q,
    limit: String(limit),
    offset: String(offset),
    operator,
    stem: String(stem),
    noStopWords: String(noStopWords),
    highlight: "true",
  });
  if (collection) params.set("collection", collection);
  return request(`/api/search?${params.toString()}`);
}

export function fetchSuggestions({ q, collection, limit = 7 }) {
  const params = new URLSearchParams({ q, limit: String(limit) });
  if (collection) params.set("collection", collection);
  return request(`/api/suggest?${params.toString()}`);
}

export function startCrawl(payload) {
  return request("/api/crawl", {
    method: "POST",
    body: JSON.stringify(payload),
  });
}

export function fetchCrawlJob(jobId) {
  return request(`/api/crawl/${encodeURIComponent(jobId)}`);
}

export function fetchCrawlPresets() {
  return request("/api/crawl/presets");
}

export function rebuildIndex(payload) {
  return request("/api/index/rebuild", {
    method: "POST",
    body: JSON.stringify(payload),
  });
}
