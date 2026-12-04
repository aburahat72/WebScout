import React, { useState } from "react";
import {
  ArrowRight,
  ChevronDown,
  ChevronLeft,
  ChevronRight,
  Code2,
  Copy,
  Database,
  ExternalLink,
  Globe,
  GraduationCap,
  Home,
  Image as ImageIcon,
  MapPin,
  Moon,
  MoreVertical,
  Newspaper,
  PlayCircle,
  Search,
  Share2,
  Sparkles,
  Sun,
} from "lucide-react";
import { SearchBar } from "./SearchBar.jsx";
import { WebScoutEmblem, WebScoutWordmark } from "./WebScoutLogo.jsx";

const RESULT_TABS = [
  { id: "all", label: "All", Icon: Search },
  { id: "images", label: "Images", Icon: ImageIcon },
  { id: "videos", label: "Videos", Icon: PlayCircle },
  { id: "news", label: "News", Icon: Newspaper },
  { id: "scholar", label: "Scholar", Icon: GraduationCap },
  { id: "maps", label: "Maps", Icon: MapPin },
];

function renderHighlightedSnippet(snippet) {
  if (!snippet) return null;
  const parts = snippet.split(/(\[[^\]]+\])/g);
  return parts.map((part, idx) => {
    if (part.startsWith("[") && part.endsWith("]") && part.length > 2) {
      return (
        <strong
          key={idx}
          className="font-semibold text-slate-900 dark:text-white bg-blue-50/90 dark:bg-blue-950/60 px-0.5 rounded"
        >
          {part.slice(1, -1)}
        </strong>
      );
    }
    return <React.Fragment key={idx}>{part}</React.Fragment>;
  });
}

function getSiteMonogram(siteName = "W") {
  return siteName.trim().charAt(0).toUpperCase() || "W";
}

function getBadgePalette(host = "") {
  if (host.includes("wikipedia")) return "bg-slate-100 text-slate-800 border-slate-300 dark:bg-slate-800 dark:text-slate-100";
  if (host.includes("mozilla")) return "bg-blue-50 text-blue-700 border-blue-200 dark:bg-blue-950 dark:text-blue-300";
  if (host.includes("uidai")) return "bg-amber-50 text-amber-800 border-amber-200 dark:bg-amber-950 dark:text-amber-300";
  return "bg-indigo-50 text-indigo-700 border-indigo-200 dark:bg-indigo-950 dark:text-indigo-300";
}

export function ResultsView({
  query,
  onQueryChange,
  onSearch,
  onGoHome,
  activeCategory,
  onSelectCategory,
  collection,
  collections,
  onCollectionChange,
  searchOptions,
  onUpdateSearchOptions,
  page,
  limit,
  onPageChange,
  data,
  loading,
  error,
  darkMode,
  onToggleDarkMode,
  onOpenCrawler,
  onOpenCrawlerWithUrl,
  onOpenStats,
  onOpenJson,
  onToast,
}) {
  const [moreOpen, setMoreOpen] = useState(false);
  const [openMenuDocId, setOpenMenuDocId] = useState(null);

  const results = data?.results || [];
  const totalHits = data?.totalHits ?? 0;
  const totalPages = Math.max(1, Math.ceil(totalHits / limit));
  const secondsDisplay = data ? (data.queryTimeMicros / 1_000_000).toFixed(4) : "0.0000";

  const filteredResults =
    activeCategory === "all"
      ? results
      : results.filter((r) => {
          const text = `${r.url} ${r.title} ${r.snippet}`.toLowerCase();
          if (activeCategory === "scholar") return text.includes("wiki") || text.includes("docs") || text.includes("guide") || text.includes("research");
          if (activeCategory === "news") return text.includes("news") || text.includes("report") || text.includes("update");
          if (activeCategory === "images") return text.includes("image") || text.includes("svg") || text.includes("media") || text.includes("photo");
          if (activeCategory === "videos") return text.includes("video") || text.includes("stream") || text.includes("media");
          if (activeCategory === "maps") return text.includes("centre") || text.includes("map") || text.includes("location");
          return true;
        });

  const handleShare = async (urlToShare) => {
    try {
      await navigator.clipboard.writeText(urlToShare);
      onToast("Link copied to clipboard.");
    } catch {
      onToast("Copy failed — use browser address bar.");
    }
  };

  return (
    <div className="min-h-screen flex flex-col bg-white dark:bg-slate-950">
      {/* Top Header */}
      <header className="sticky top-0 z-30 bg-white/95 dark:bg-slate-950/95 backdrop-blur-md border-b border-slate-200/80 dark:border-slate-800">
        <div className="max-w-[1320px] mx-auto px-4 sm:px-8 pt-3.5 pb-3">
          {/* Top Nav Row */}
          <div className="flex items-center justify-between gap-4 mb-3">
            <div className="flex items-center gap-6">
              <button
                type="button"
                onClick={onGoHome}
                className="flex items-center gap-2 focus:outline-none shrink-0"
              >
                <WebScoutEmblem className="w-7 h-7" />
                <WebScoutWordmark size="md" />
              </button>

              <div className="hidden md:block h-5 w-px bg-slate-200 dark:bg-slate-800" />

              <nav className="hidden md:flex items-center gap-5 text-[13px] font-medium">
                {RESULT_TABS.map(({ id, label }) => {
                  const isSearchTab = id === "all";
                  const active = activeCategory === id;
                  return (
                    <button
                      key={id}
                      type="button"
                      onClick={() => onSelectCategory(id)}
                      className={`flex items-center gap-1.5 py-1 border-b-2 transition-colors ${
                        active
                          ? "text-blue-600 border-blue-600 dark:text-blue-400 dark:border-blue-400"
                          : "text-slate-600 border-transparent hover:text-slate-900 dark:text-slate-300"
                      }`}
                    >
                      {isSearchTab && <Home className="w-3.5 h-3.5" />}
                      {isSearchTab ? "Search" : label}
                    </button>
                  );
                })}
              </nav>
            </div>

            <div className="flex items-center gap-2.5">
              <button
                type="button"
                onClick={onToggleDarkMode}
                title="Toggle light/dark theme"
                className="p-2 rounded-full text-slate-600 dark:text-slate-300 hover:bg-slate-100 dark:hover:bg-slate-800"
              >
                {darkMode ? <Sun className="w-[18px] h-[18px]" /> : <Moon className="w-[18px] h-[18px]" />}
              </button>
            </div>
          </div>

          {/* Search Bar + Filter Pills */}
          <div className="md:pl-[148px]">
            <SearchBar
              value={query}
              onChange={onQueryChange}
              onSubmit={(q) => onSearch(q)}
              collection={collection}
              variant="header"
              onVisualClick={() => onSelectCategory("images")}
              onVoiceUnsupported={() =>
                onToast("Voice recognition is not supported in this browser.")
              }
            />

            <div className="mt-3 flex flex-wrap items-center gap-2">
              {RESULT_TABS.map(({ id, label, Icon }) => {
                const active = activeCategory === id;
                return (
                  <button
                    key={id}
                    type="button"
                    onClick={() => onSelectCategory(id)}
                    className={`flex items-center gap-1.5 px-3.5 py-1 rounded-full text-[13px] font-medium border transition-colors ${
                      active
                        ? "bg-[#E8F0FE] border-[#D2E3FC] text-[#1967D2] dark:bg-blue-950/70 dark:border-blue-800 dark:text-blue-300"
                        : "bg-white dark:bg-slate-900 border-slate-200 dark:border-slate-700 text-slate-600 dark:text-slate-300 hover:bg-slate-50 dark:hover:bg-slate-800"
                    }`}
                  >
                    <Icon className="w-3.5 h-3.5" />
                    {label}
                  </button>
                );
              })}

              {/* Search Engine Controls in More Dropdown */}
              <div className="relative">
                <button
                  type="button"
                  onClick={() => setMoreOpen((v) => !v)}
                  className="flex items-center gap-1 px-3.5 py-1 rounded-full text-[13px] font-medium border border-slate-200 dark:border-slate-700 bg-white dark:bg-slate-900 text-slate-600 dark:text-slate-300 hover:bg-slate-50 dark:hover:bg-slate-800"
                >
                  More <ChevronDown className="w-3.5 h-3.5" />
                </button>
                {moreOpen && (
                  <div className="absolute left-0 mt-2 w-60 rounded-2xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-700 shadow-xl p-3 z-40 space-y-2.5 text-[13px]">
                    <div className="flex items-center justify-between">
                      <span className="text-slate-600 dark:text-slate-300 font-medium">Match mode</span>
                      <div className="flex rounded-lg border border-slate-200 dark:border-slate-700 overflow-hidden">
                        {["auto", "and", "or"].map((op) => (
                          <button
                            key={op}
                            type="button"
                            onClick={() =>
                              onUpdateSearchOptions({ ...searchOptions, operator: op })
                            }
                            className={`px-2.5 py-1 text-xs font-semibold uppercase ${
                              searchOptions.operator === op
                                ? "bg-blue-600 text-white"
                                : "text-slate-600 dark:text-slate-300 hover:bg-slate-50 dark:hover:bg-slate-800"
                            }`}
                          >
                            {op}
                          </button>
                        ))}
                      </div>
                    </div>

                    <label className="flex items-center justify-between cursor-pointer">
                      <span className="text-slate-600 dark:text-slate-300">Porter stemming</span>
                      <input
                        type="checkbox"
                        checked={searchOptions.stem}
                        onChange={(e) =>
                          onUpdateSearchOptions({ ...searchOptions, stem: e.target.checked })
                        }
                        className="rounded text-blue-600"
                      />
                    </label>

                    <label className="flex items-center justify-between cursor-pointer">
                      <span className="text-slate-600 dark:text-slate-300">Filter stop words</span>
                      <input
                        type="checkbox"
                        checked={searchOptions.noStopWords}
                        onChange={(e) =>
                          onUpdateSearchOptions({
                            ...searchOptions,
                            noStopWords: e.target.checked,
                          })
                        }
                        className="rounded text-blue-600"
                      />
                    </label>

                    <div className="pt-2 border-t border-slate-100 dark:border-slate-800 flex flex-col gap-1">
                      <button
                        type="button"
                        onClick={() => {
                          setMoreOpen(false);
                          onOpenJson();
                        }}
                        className="flex items-center gap-2 px-2 py-1.5 rounded-lg text-left text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800"
                      >
                        <Code2 className="w-4 h-4 text-blue-600" />
                        View Raw Engine JSON
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setMoreOpen(false);
                          onOpenStats();
                        }}
                        className="flex items-center gap-2 px-2 py-1.5 rounded-lg text-left text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800"
                      >
                        <Database className="w-4 h-4 text-indigo-600" />
                        Index Telemetry
                      </button>
                    </div>
                  </div>
                )}
              </div>
            </div>
          </div>
        </div>
      </header>

      {/* Main Content */}
      <main className="flex-1 max-w-[1320px] w-full mx-auto px-4 sm:px-8 py-4">
        <div className="md:pl-[148px]">
          {/* Telemetry Line */}
          <div className="flex flex-wrap items-center gap-2.5 text-[13px] text-slate-500 dark:text-slate-400 mb-5">
            {loading ? (
              <span>Searching WebScout index...</span>
            ) : error ? (
              <span className="text-rose-600 dark:text-rose-400">{error}</span>
            ) : (
              <>
                <span>
                  About <strong className="font-medium text-slate-700 dark:text-slate-200">{totalHits}</strong>{" "}
                  {totalHits === 1 ? "result" : "results"} ({secondsDisplay} seconds)
                </span>
                <span className="text-xs font-mono px-2 py-0.5 rounded-md bg-slate-100 dark:bg-slate-800 text-slate-600 dark:text-slate-300">
                  {data?.queryTimeMicros ?? 0} μs
                </span>
                {data?.sourceMode === "official-seed" && (
                  <span className="text-xs px-2 py-0.5 rounded-md bg-emerald-50 dark:bg-emerald-950/60 text-emerald-700 dark:text-emerald-300">
                    Official Site
                  </span>
                )}
                {data?.sourceMode === "live-web" && (
                  <span className="text-xs px-2 py-0.5 rounded-md bg-indigo-50 dark:bg-indigo-950/60 text-indigo-700 dark:text-indigo-300">
                    Live Web Fallback
                  </span>
                )}
                {data?.sourceMode === "hybrid" && (
                  <span className="text-xs px-2 py-0.5 rounded-md bg-blue-50 dark:bg-blue-950/60 text-blue-700 dark:text-blue-300">
                    Hybrid Local + Web
                  </span>
                )}
                {data?.matchStrategy === "or-fallback" && (
                  <span className="text-xs px-2 py-0.5 rounded-md bg-amber-50 dark:bg-amber-950/60 text-amber-700 dark:text-amber-300">
                    Smart OR Match
                  </span>
                )}
                {data?.cached && (
                  <span className="text-xs px-2 py-0.5 rounded-md bg-emerald-50 dark:bg-emerald-950/60 text-emerald-700 dark:text-emerald-300">
                    cached
                  </span>
                )}
              </>
            )}
          </div>

          <div className="flex flex-col lg:flex-row items-start gap-8 lg:gap-12">
            {/* Left Column: Organic Results */}
            <section className="flex-1 w-full max-w-[680px] space-y-6">
              {loading && (
                <div className="space-y-5">
                  {[1, 2, 3].map((n) => (
                    <div key={n} className="animate-pulse space-y-2">
                      <div className="h-4 w-52 bg-slate-200 dark:bg-slate-800 rounded" />
                      <div className="h-5 w-80 bg-slate-200 dark:bg-slate-800 rounded" />
                      <div className="h-4 w-full bg-slate-100 dark:bg-slate-900 rounded" />
                    </div>
                  ))}
                </div>
              )}

              {!loading && !error && data?.didYouMean && (
                <div className="text-[14px] text-slate-600 dark:text-slate-300">
                  {data.matchStrategy === "typo-auto-corrected"
                    ? "Showing local C++20 results for: "
                    : "Did you mean: "}
                  <button
                    type="button"
                    onClick={() => {
                      onQueryChange(data.didYouMean);
                      onSearch(data.didYouMean);
                    }}
                    className="font-semibold italic text-blue-600 dark:text-blue-400 hover:underline"
                  >
                    {data.didYouMean}
                  </button>
                </div>
              )}

              {!loading && !error && filteredResults.length === 0 && (
                <div className="rounded-2xl border border-slate-200 dark:border-slate-800 p-6 bg-slate-50/70 dark:bg-slate-900/50">
                  <p className="text-[15px] font-medium text-slate-800 dark:text-slate-100">
                    No matching documents found{activeCategory !== "all" ? ` in ${activeCategory}` : ""} for{" "}
                    <span className="font-semibold">"{data?.query || query}"</span>.
                  </p>
                  <p className="mt-1.5 text-[13px] text-slate-500 dark:text-slate-400">
                    Try switching from AND to OR mode, simplifying your search terms, or checking Index Telemetry.
                  </p>
                  <div className="mt-4 flex flex-wrap gap-2.5">
                    {activeCategory !== "all" && (
                      <button
                        type="button"
                        onClick={() => onSelectCategory("all")}
                        className="px-3.5 py-1.5 rounded-full text-xs font-semibold bg-blue-600 text-white hover:bg-blue-700"
                      >
                        Show All Results
                      </button>
                    )}
                    {searchOptions.operator === "and" && (
                      <button
                        type="button"
                        onClick={() =>
                          onUpdateSearchOptions({ ...searchOptions, operator: "or" })
                        }
                        className="px-3.5 py-1.5 rounded-full text-xs font-semibold border border-blue-200 bg-blue-50 text-blue-700 hover:bg-blue-100"
                      >
                        Retry with OR mode
                      </button>
                    )}
                  </div>
                </div>
              )}

              {!loading &&
                filteredResults.map((item) => (
                  <article key={item.url || item.docId} className="group relative">
                    {/* Site header & URL breadcrumb matching Image 2 */}
                    <div className="flex items-center justify-between gap-2 mb-1">
                      <div className="flex items-center gap-2.5 min-w-0">
                        <div
                          className={`w-7 h-7 rounded-full border flex items-center justify-center text-xs font-bold shrink-0 ${getBadgePalette(
                            item.host
                          )}`}
                        >
                          {getSiteMonogram(item.siteName)}
                        </div>
                        <div className="min-w-0 leading-tight">
                          <div className="text-[13px] font-medium text-slate-800 dark:text-slate-200 truncate">
                            {item.siteName}
                          </div>
                          <div className="text-[12px] text-slate-500 dark:text-slate-400 truncate">
                            {item.breadcrumb}
                          </div>
                        </div>
                      </div>

                      <div className="relative shrink-0">
                        <button
                          type="button"
                          onClick={() =>
                            setOpenMenuDocId((cur) => (cur === item.docId ? null : item.docId))
                          }
                          aria-label="Result options"
                          className="p-1.5 rounded-full text-slate-400 hover:text-slate-700 hover:bg-slate-100 dark:hover:bg-slate-800"
                        >
                          <MoreVertical className="w-4 h-4" />
                        </button>
                        {openMenuDocId === item.docId && (
                          <div className="absolute right-0 mt-1 w-52 rounded-xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-700 shadow-lg py-1.5 z-20 text-xs">
                            <div className="px-3 py-1.5 text-slate-500 border-b border-slate-100 dark:border-slate-800 font-mono">
                              docId #{item.docId} · BM25F {item.score.toFixed(4)}
                            </div>
                            <button
                              type="button"
                              onClick={() => {
                                setOpenMenuDocId(null);
                                handleShare(item.url);
                              }}
                              className="w-full px-3 py-2 text-left flex items-center gap-2 text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800"
                            >
                              <Copy className="w-3.5 h-3.5" />
                              Copy canonical URL
                            </button>
                          </div>
                        )}
                      </div>
                    </div>

                    {/* Title */}
                    <a
                      href={item.url}
                      target="_blank"
                      rel="noreferrer"
                      className="inline-block text-[19px] leading-snug font-medium text-[#1A0DAB] dark:text-blue-400 hover:underline"
                    >
                      {item.title || item.url}
                    </a>

                    {/* Snippet */}
                    <p className="mt-1 text-[14px] leading-relaxed text-slate-600 dark:text-slate-300">
                      {renderHighlightedSnippet(item.snippet || item.description)}
                    </p>

                    {/* Compact BM25 / Matched Chips */}
                    <div className="mt-2 flex flex-wrap items-center gap-1.5">
                      <span
                        className={`text-[11px] font-mono px-2.5 py-0.5 rounded-full border ${
                          item.source === "official-seed"
                            ? "border-emerald-200 bg-emerald-50 text-emerald-700 dark:border-emerald-800 dark:bg-emerald-950/50 dark:text-emerald-300"
                            : "border-slate-200 dark:border-slate-700 text-slate-500 dark:text-slate-400"
                        }`}
                      >
                        {item.source === "official-seed"
                          ? "Official Site"
                          : item.source === "live-web"
                            ? "Live Web"
                            : `BM25F ${item.score.toFixed(3)}`}
                      </span>
                      {(data?.normalizedTerms || []).slice(0, 4).map((t) => (
                        <button
                          key={t}
                          type="button"
                          onClick={() => {
                            onQueryChange(t);
                            onSearch(t);
                          }}
                          className="text-[11px] px-2.5 py-0.5 rounded-full border border-blue-100 dark:border-blue-900 bg-blue-50/70 dark:bg-blue-950/40 text-blue-700 dark:text-blue-300 hover:bg-blue-100"
                        >
                          {t}
                        </button>
                      ))}
                    </div>
                  </article>
                ))}

              {/* Pagination */}
              {!loading && totalHits > limit && (
                <div className="pt-4 border-t border-slate-100 dark:border-slate-800 flex items-center justify-between">
                  <button
                    type="button"
                    disabled={page <= 1}
                    onClick={() => onPageChange(page - 1)}
                    className="flex items-center gap-1 px-3.5 py-1.5 rounded-full border border-slate-200 dark:border-slate-700 text-sm font-medium text-slate-700 dark:text-slate-200 disabled:opacity-40 hover:bg-slate-50 dark:hover:bg-slate-800"
                  >
                    <ChevronLeft className="w-4 h-4" /> Previous
                  </button>

                  <span className="text-xs font-medium text-slate-500 dark:text-slate-400">
                    Page {page} of {totalPages}
                  </span>

                  <button
                    type="button"
                    disabled={page >= totalPages}
                    onClick={() => onPageChange(page + 1)}
                    className="flex items-center gap-1 px-3.5 py-1.5 rounded-full border border-slate-200 dark:border-slate-700 text-sm font-medium text-slate-700 dark:text-slate-200 disabled:opacity-40 hover:bg-slate-50 dark:hover:bg-slate-800"
                  >
                    Next <ChevronRight className="w-4 h-4" />
                  </button>
                </div>
              )}
            </section>

            {/* Right Column: Knowledge / Summary Panel matching Image 2 */}
            {data?.summaryCard && (
              <aside className="w-full lg:w-[360px] shrink-0">
                <div className="rounded-2xl border border-slate-200 dark:border-slate-800 bg-white dark:bg-slate-900 p-5 shadow-sm">
                  <div className="flex items-start justify-between gap-3">
                    <div className="min-w-0">
                      <h2 className="text-[20px] font-semibold text-slate-900 dark:text-white leading-snug">
                        {data.summaryCard.title}
                      </h2>
                      <p className="text-[13px] text-slate-500 dark:text-slate-400 mt-0.5">
                        {data.summaryCard.subtitle}
                      </p>
                    </div>
                    <button
                      type="button"
                      onClick={() => handleShare(window.location.href)}
                      title="Share search link"
                      className="p-2 rounded-full text-slate-500 hover:bg-slate-100 dark:hover:bg-slate-800 shrink-0"
                    >
                      <Share2 className="w-4 h-4" />
                    </button>
                  </div>

                  {/* Clean Domain Visual Banner */}
                  <div className="mt-4 rounded-xl overflow-hidden bg-gradient-to-br from-[#0B57D0] via-blue-600 to-indigo-700 p-4 text-white">
                    <div className="flex items-center justify-between text-xs text-blue-100 mb-2">
                      <span className="font-mono uppercase tracking-wider">WebScout Top Hit</span>
                      <ExternalLink className="w-3.5 h-3.5" />
                    </div>
                    <p className="text-sm font-medium line-clamp-2 leading-snug">
                      {data.summaryCard.url}
                    </p>
                  </div>

                  <p className="mt-4 text-[13.5px] leading-relaxed text-slate-600 dark:text-slate-300">
                    {data.summaryCard.description}
                  </p>

                  <a
                    href={data.summaryCard.url}
                    target="_blank"
                    rel="noreferrer"
                    className="mt-2.5 inline-flex items-center gap-1 text-[13px] font-semibold text-blue-600 dark:text-blue-400 hover:underline"
                  >
                    Learn more <ArrowRight className="w-3.5 h-3.5" />
                  </a>

                  <div className="mt-5 pt-4 border-t border-slate-100 dark:border-slate-800">
                    <h3 className="text-[14px] font-semibold text-slate-900 dark:text-white mb-3">
                      Key Points
                    </h3>
                    <div className="space-y-2.5 text-[13px]">
                      <div className="flex items-start gap-2.5">
                        <Globe className="w-4 h-4 text-slate-500 mt-0.5 shrink-0" />
                        <div>
                          <span className="font-semibold text-slate-800 dark:text-slate-200">
                            {data.summaryCard.keyPoints[0]?.label}:{" "}
                          </span>
                          <span className="text-slate-600 dark:text-slate-400">
                            {data.summaryCard.keyPoints[0]?.value}
                          </span>
                        </div>
                      </div>

                      <div className="flex items-start gap-2.5">
                        <Sparkles className="w-4 h-4 text-slate-500 mt-0.5 shrink-0" />
                        <div>
                          <span className="font-semibold text-slate-800 dark:text-slate-200">
                            {data.summaryCard.keyPoints[1]?.label}:{" "}
                          </span>
                          <span className="text-slate-600 dark:text-slate-400 font-mono text-xs">
                            {data.summaryCard.keyPoints[1]?.value}
                          </span>
                        </div>
                      </div>

                      <div className="flex items-start gap-2.5">
                        <Database className="w-4 h-4 text-slate-500 mt-0.5 shrink-0" />
                        <div>
                          <span className="font-semibold text-slate-800 dark:text-slate-200">
                            {data.summaryCard.keyPoints[2]?.label}:{" "}
                          </span>
                          <span className="text-slate-600 dark:text-slate-400">
                            {data.summaryCard.keyPoints[2]?.value}
                          </span>
                        </div>
                      </div>
                    </div>
                  </div>

                  {data.termBreakdown?.length > 0 && (
                    <div className="mt-4 pt-4 border-t border-slate-100 dark:border-slate-800">
                      <h4 className="text-xs font-semibold uppercase tracking-wider text-slate-400 mb-2">
                        Query Terms (Document Freq)
                      </h4>
                      <div className="flex flex-wrap gap-1.5">
                        {data.termBreakdown.map((t) => (
                          <span
                            key={t.term}
                            className="text-xs font-mono px-2.5 py-1 rounded-lg bg-slate-100 dark:bg-slate-800 text-slate-700 dark:text-slate-300"
                          >
                            {t.term} <span className="text-slate-400">df={t.docFreq}</span>
                          </span>
                        ))}
                      </div>
                    </div>
                  )}
                </div>
              </aside>
            )}
          </div>
        </div>
      </main>
    </div>
  );
}
