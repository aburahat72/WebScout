import React, { useEffect, useState } from "react";
import {
  CheckCircle2,
  Database,
  Globe,
  Loader2,
  Play,
  RefreshCw,
  X,
  XCircle,
} from "lucide-react";
import {
  fetchCrawlJob,
  fetchCrawlPresets,
  fetchIndexStats,
  rebuildIndex,
  startCrawl,
} from "../api/webscoutApi.js";

export function CrawlerModal({
  open,
  onClose,
  defaultCollection,
  initialSeedsText,
  onCrawlCompleted,
}) {
  const [seedsText, setSeedsText] = useState(
    initialSeedsText ||
      "https://developer.mozilla.org/en-US/docs/Web/HTTP\nhttps://en.wikipedia.org/wiki/Search_engine"
  );
  const [presets, setPresets] = useState([]);
  const [collection, setCollection] = useState(defaultCollection || "index");
  const [maxPages, setMaxPages] = useState(30);
  const [maxDepth, setMaxDepth] = useState(1);
  const [sameOrigin, setSameOrigin] = useState(true);
  const [autoIndex, setAutoIndex] = useState(true);
  const [job, setJob] = useState(null);
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    if (!open) return;
    if (initialSeedsText) {
      setSeedsText(initialSeedsText);
    }
    fetchCrawlPresets()
      .then((res) => setPresets(res.presets || []))
      .catch(() => {});
  }, [open, initialSeedsText]);

  useEffect(() => {
    if (!job || job.status !== "running") return undefined;
    const timer = setInterval(async () => {
      try {
        const res = await fetchCrawlJob(job.id);
        setJob(res.job);
        if (res.job.status === "completed") {
          onCrawlCompleted?.(res.job.collection);
        }
      } catch {
        // Ignore transient poll errors.
      }
    }, 1000);
    return () => clearInterval(timer);
  }, [job, onCrawlCompleted]);

  if (!open) return null;

  const handleSubmit = async (e) => {
    e.preventDefault();
    setError("");
    setSubmitting(true);
    try {
      const seedUrls = seedsText
        .split(/[\n,\s]+/)
        .map((s) => s.trim())
        .filter(Boolean);
      const res = await startCrawl({
        seedUrls,
        collection,
        maxPages,
        maxDepth,
        sameOrigin,
        autoIndex,
      });
      setJob(res.job);
    } catch (err) {
      setError(err.message);
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <div className="fixed inset-0 z-50 bg-slate-950/50 backdrop-blur-xs flex items-center justify-center p-4">
      <div className="w-full max-w-xl rounded-2xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-800 shadow-2xl overflow-hidden">
        <div className="px-5 py-4 border-b border-slate-100 dark:border-slate-800 flex items-center justify-between">
          <div className="flex items-center gap-2.5">
            <Globe className="w-5 h-5 text-blue-600" />
            <h2 className="font-semibold text-slate-900 dark:text-white">
              WebScout Crawler Studio
            </h2>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="p-1 rounded-full text-slate-400 hover:bg-slate-100 dark:hover:bg-slate-800"
          >
            <X className="w-5 h-5" />
          </button>
        </div>

        <form onSubmit={handleSubmit} className="p-5 space-y-4 text-sm">
          <div>
            <div className="flex items-center justify-between mb-1.5">
              <label className="font-medium text-slate-700 dark:text-slate-200">
                Seed URLs (one per line)
              </label>
              <div className="flex flex-wrap gap-2 text-xs">
                {presets.length > 0 ? (
                  presets.map((p) => (
                    <button
                      key={p.id}
                      type="button"
                      onClick={() => {
                        setCollection(p.collection);
                        setSeedsText(p.urls.join("\n"));
                        setMaxPages(Math.max(30, Math.min(200, p.urls.length * 4)));
                      }}
                      className="text-blue-600 hover:underline"
                    >
                      {p.label}
                    </button>
                  ))
                ) : (
                  <>
                    <button
                      type="button"
                      onClick={() => {
                        setCollection("index");
                        setSeedsText(
                          "https://developer.mozilla.org/en-US/docs/Web/HTTP\nhttps://en.wikipedia.org/wiki/Search_engine"
                        );
                      }}
                      className="text-blue-600 hover:underline"
                    >
                      MDN + Wiki
                    </button>
                    <button
                      type="button"
                      onClick={() => {
                        setCollection("uidai");
                        setSeedsText("https://uidai.gov.in/en/");
                      }}
                      className="text-blue-600 hover:underline"
                    >
                      UIDAI (EN)
                    </button>
                  </>
                )}
              </div>
            </div>
            <textarea
              rows={3}
              value={seedsText}
              onChange={(e) => setSeedsText(e.target.value)}
              className="w-full rounded-xl border border-slate-200 dark:border-slate-700 bg-slate-50 dark:bg-slate-950 p-3 font-mono text-xs focus:outline-none focus:border-blue-500"
            />
          </div>

          <div className="grid grid-cols-3 gap-3">
            <div>
              <label className="block text-xs font-medium text-slate-500 mb-1">
                Collection
              </label>
              <input
                type="text"
                value={collection}
                onChange={(e) => setCollection(e.target.value)}
                className="w-full rounded-lg border border-slate-200 dark:border-slate-700 bg-white dark:bg-slate-950 px-3 py-1.5 text-sm"
              />
            </div>
            <div>
              <label className="block text-xs font-medium text-slate-500 mb-1">
                Max Pages
              </label>
              <input
                type="number"
                min={1}
                max={500}
                value={maxPages}
                onChange={(e) => setMaxPages(Number(e.target.value))}
                className="w-full rounded-lg border border-slate-200 dark:border-slate-700 bg-white dark:bg-slate-950 px-3 py-1.5 text-sm"
              />
            </div>
            <div>
              <label className="block text-xs font-medium text-slate-500 mb-1">
                Max Depth
              </label>
              <input
                type="number"
                min={0}
                max={5}
                value={maxDepth}
                onChange={(e) => setMaxDepth(Number(e.target.value))}
                className="w-full rounded-lg border border-slate-200 dark:border-slate-700 bg-white dark:bg-slate-950 px-3 py-1.5 text-sm"
              />
            </div>
          </div>

          <div className="flex items-center gap-5 text-xs text-slate-600 dark:text-slate-300">
            <label className="flex items-center gap-2 cursor-pointer">
              <input
                type="checkbox"
                checked={sameOrigin}
                onChange={(e) => setSameOrigin(e.target.checked)}
              />
              Same origin only
            </label>
            <label className="flex items-center gap-2 cursor-pointer">
              <input
                type="checkbox"
                checked={autoIndex}
                onChange={(e) => setAutoIndex(e.target.checked)}
              />
              Auto-build search index
            </label>
          </div>

          {error && (
            <div className="rounded-xl bg-rose-50 dark:bg-rose-950/50 border border-rose-200 dark:border-rose-800 px-3.5 py-2.5 text-xs text-rose-700 dark:text-rose-300">
              {error}
            </div>
          )}

          {job && (
            <div className="rounded-xl border border-slate-200 dark:border-slate-800 bg-slate-50 dark:bg-slate-950 p-3.5 space-y-2">
              <div className="flex items-center justify-between text-xs font-semibold">
                <span className="flex items-center gap-1.5">
                  {job.status === "running" && (
                    <Loader2 className="w-4 h-4 animate-spin text-blue-600" />
                  )}
                  {job.status === "completed" && (
                    <CheckCircle2 className="w-4 h-4 text-emerald-600" />
                  )}
                  {job.status === "failed" && (
                    <XCircle className="w-4 h-4 text-rose-600" />
                  )}
                  Job #{job.id} · {job.status.toUpperCase()}
                </span>
                {job.stats?.pagesFetched != null && (
                  <span className="font-mono text-slate-500">
                    {job.stats.pagesFetched} pages · {job.stats.uniqueTerms ?? 0} terms
                  </span>
                )}
              </div>
              {job.logs?.length > 0 && (
                <pre className="max-h-32 overflow-auto text-[11px] font-mono text-slate-600 dark:text-slate-400 whitespace-pre-wrap">
                  {job.logs.slice(-10).join("\n")}
                </pre>
              )}
              {job.error && (
                <p className="text-xs text-rose-600">{job.error}</p>
              )}
            </div>
          )}

          <div className="flex justify-end gap-2 pt-2">
            <button
              type="button"
              onClick={onClose}
              className="px-4 py-2 rounded-full border border-slate-200 dark:border-slate-700 text-slate-600 dark:text-slate-300 hover:bg-slate-50 dark:hover:bg-slate-800"
            >
              Close
            </button>
            <button
              type="submit"
              disabled={submitting || job?.status === "running"}
              className="flex items-center gap-2 px-5 py-2 rounded-full bg-[#0B57D0] hover:bg-[#0842A0] text-white font-medium disabled:opacity-50"
            >
              <Play className="w-3.5 h-3.5" />
              {job?.status === "running" ? "Crawling..." : "Start Crawl"}
            </button>
          </div>
        </form>
      </div>
    </div>
  );
}

export function IndexStatsModal({ open, onClose, collection, onRebuilt }) {
  const [stats, setStats] = useState(null);
  const [loading, setLoading] = useState(false);
  const [rebuilding, setRebuilding] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    if (!open) return;
    let cancelled = false;
    setLoading(true);
    setError("");
    fetchIndexStats(collection)
      .then((res) => {
        if (!cancelled) setStats(res);
      })
      .catch((err) => {
        if (!cancelled) setError(err.message);
      })
      .finally(() => {
        if (!cancelled) setLoading(false);
      });
    return () => {
      cancelled = true;
    };
  }, [open, collection]);

  if (!open) return null;

  const handleRebuild = async () => {
    setRebuilding(true);
    setError("");
    try {
      const res = await rebuildIndex({ collection });
      setStats(res.stats);
      onRebuilt?.();
    } catch (err) {
      setError(err.message);
    } finally {
      setRebuilding(false);
    }
  };

  return (
    <div className="fixed inset-0 z-50 bg-slate-950/50 backdrop-blur-xs flex items-center justify-center p-4">
      <div className="w-full max-w-2xl rounded-2xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-800 shadow-2xl overflow-hidden">
        <div className="px-5 py-4 border-b border-slate-100 dark:border-slate-800 flex items-center justify-between">
          <div className="flex items-center gap-2.5">
            <Database className="w-5 h-5 text-indigo-600" />
            <h2 className="font-semibold text-slate-900 dark:text-white">
              Engine &amp; Index Telemetry ({collection})
            </h2>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="p-1 rounded-full text-slate-400 hover:bg-slate-100 dark:hover:bg-slate-800"
          >
            <X className="w-5 h-5" />
          </button>
        </div>

        <div className="p-5 space-y-4 text-sm max-h-[75vh] overflow-y-auto">
          {loading && <p className="text-slate-500">Reading binary index headers...</p>}
          {error && <p className="text-rose-600 text-xs">{error}</p>}

          {stats && (
            <>
              <div className="grid grid-cols-2 sm:grid-cols-4 gap-3">
                <div className="rounded-xl border border-slate-200 dark:border-slate-800 p-3">
                  <div className="text-xs text-slate-500">Documents</div>
                  <div className="text-xl font-bold text-slate-900 dark:text-white">
                    {stats.documentCount}
                  </div>
                </div>
                <div className="rounded-xl border border-slate-200 dark:border-slate-800 p-3">
                  <div className="text-xs text-slate-500">Unique Terms</div>
                  <div className="text-xl font-bold text-slate-900 dark:text-white">
                    {stats.termCount.toLocaleString()}
                  </div>
                </div>
                <div className="rounded-xl border border-slate-200 dark:border-slate-800 p-3">
                  <div className="text-xs text-slate-500">Total Postings</div>
                  <div className="text-xl font-bold text-slate-900 dark:text-white">
                    {stats.totalPostings.toLocaleString()}
                  </div>
                </div>
                <div className="rounded-xl border border-slate-200 dark:border-slate-800 p-3">
                  <div className="text-xs text-slate-500">Avg Body Tokens</div>
                  <div className="text-xl font-bold text-slate-900 dark:text-white">
                    {Math.round(stats.avgBodyTokens)}
                  </div>
                </div>
              </div>

              {stats.topOrigins?.length > 0 && (
                <div>
                  <h3 className="text-xs font-semibold uppercase tracking-wider text-slate-400 mb-2">
                    Top Crawled Origins (from crawl.wscr)
                  </h3>
                  <div className="space-y-1.5">
                    {stats.topOrigins.map((origin) => (
                      <div
                        key={origin.host}
                        className="flex items-center justify-between text-xs px-3 py-1.5 rounded-lg bg-slate-50 dark:bg-slate-950"
                      >
                        <span className="font-mono text-slate-700 dark:text-slate-300">
                          {origin.host}
                        </span>
                        <span className="font-semibold text-blue-600">
                          {origin.pages} pages
                        </span>
                      </div>
                    ))}
                  </div>
                </div>
              )}

              {stats.topTerms?.length > 0 && (
                <div>
                  <h3 className="text-xs font-semibold uppercase tracking-wider text-slate-400 mb-2">
                    Most Frequent Lexicon Terms
                  </h3>
                  <div className="flex flex-wrap gap-1.5">
                    {stats.topTerms.map((t) => (
                      <span
                        key={t.term}
                        className="text-xs font-mono px-2.5 py-1 rounded-lg bg-slate-100 dark:bg-slate-800 text-slate-700 dark:text-slate-300"
                      >
                        {t.term} ({t.docFreq})
                      </span>
                    ))}
                  </div>
                </div>
              )}
            </>
          )}
        </div>

        <div className="px-5 py-3.5 border-t border-slate-100 dark:border-slate-800 flex justify-end items-center">
          <button
            type="button"
            onClick={onClose}
            className="px-4 py-1.5 rounded-full bg-slate-900 dark:bg-white text-white dark:text-slate-900 text-xs font-semibold"
          >
            Done
          </button>
        </div>
      </div>
    </div>
  );
}

export function JsonModal({ open, onClose, payload }) {
  if (!open) return null;
  return (
    <div className="fixed inset-0 z-50 bg-slate-950/50 backdrop-blur-xs flex items-center justify-center p-4">
      <div className="w-full max-w-2xl rounded-2xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-800 shadow-2xl overflow-hidden">
        <div className="px-5 py-3.5 border-b border-slate-100 dark:border-slate-800 flex items-center justify-between">
          <h2 className="font-semibold text-sm text-slate-900 dark:text-white">
            Raw QueryEngine JSON Response
          </h2>
          <button
            type="button"
            onClick={onClose}
            className="p-1 rounded-full text-slate-400 hover:bg-slate-100 dark:hover:bg-slate-800"
          >
            <X className="w-5 h-5" />
          </button>
        </div>
        <pre className="p-4 text-xs font-mono max-h-[70vh] overflow-auto bg-slate-50 dark:bg-slate-950 text-slate-800 dark:text-slate-200">
          {JSON.stringify(payload, null, 2)}
        </pre>
      </div>
    </div>
  );
}
