import React, { useState } from "react";
import {
  ArrowRight,
  ChevronDown,
  Github,
  GraduationCap,
  Heart,
  Home,
  Image as ImageIcon,
  MapPin,
  MessageSquare,
  Moon,
  Newspaper,
  PlayCircle,
  Sun,
  User,
  Youtube,
  Zap,
} from "lucide-react";
import { SearchBar } from "./SearchBar.jsx";
import { WebScoutEmblem, WebScoutWordmark } from "./WebScoutLogo.jsx";

const CATEGORY_PILLS = [
  { id: "images", label: "Images", Icon: ImageIcon },
  { id: "videos", label: "Videos", Icon: PlayCircle },
  { id: "news", label: "News", Icon: Newspaper },
  { id: "scholar", label: "Scholar", Icon: GraduationCap },
  { id: "maps", label: "Maps", Icon: MapPin },
];

export function HomeView({
  query,
  onQueryChange,
  onSearch,
  activeCategory,
  onSelectCategory,
  collection,
  collections,
  onCollectionChange,
  darkMode,
  onToggleDarkMode,
  onOpenCrawler,
  onOpenStats,
  onToast,
}) {
  const [moreOpen, setMoreOpen] = useState(false);

  return (
    <div className="min-h-screen flex flex-col justify-between relative overflow-hidden bg-white dark:bg-slate-950">
      {/* Subtle diagonal lavender/periwinkle corner waves matching Image 1 */}
      <div
        aria-hidden="true"
        className="pointer-events-none absolute -top-24 -left-24 w-[620px] h-[360px] rounded-full bg-gradient-to-br from-indigo-100/70 via-blue-50/50 to-transparent dark:from-indigo-950/40 dark:via-blue-950/20 blur-2xl"
      />
      <div
        aria-hidden="true"
        className="pointer-events-none absolute -bottom-28 -right-24 w-[660px] h-[380px] rounded-full bg-gradient-to-tl from-indigo-100/80 via-blue-50/60 to-transparent dark:from-indigo-950/40 dark:via-blue-950/20 blur-2xl"
      />

      {/* Top Navigation */}
      <header className="relative z-20 w-full px-5 sm:px-8 h-16 flex items-center justify-between">
        <div className="flex items-center gap-5">
          <button
            type="button"
            onClick={() => onQueryChange("")}
            className="flex items-center gap-2 focus:outline-none"
          >
            <WebScoutEmblem className="w-7 h-7" />
            <WebScoutWordmark size="md" />
          </button>

          <div className="hidden md:block h-5 w-px bg-slate-200 dark:bg-slate-800" />

          <nav className="hidden md:flex items-center gap-6 text-[14px] font-medium">
            <button
              type="button"
              onClick={() => onSelectCategory("all")}
              className={`flex items-center gap-1.5 py-1 border-b-2 transition-colors ${
                activeCategory === "all"
                  ? "text-blue-600 border-blue-600 dark:text-blue-400 dark:border-blue-400"
                  : "text-slate-600 border-transparent hover:text-slate-900 dark:text-slate-300"
              }`}
            >
              <Home className="w-4 h-4" />
              Search
            </button>
            <button
              type="button"
              onClick={() => onSelectCategory("images")}
              className={`py-1 border-b-2 transition-colors ${
                activeCategory === "images"
                  ? "text-blue-600 border-blue-600"
                  : "text-slate-600 border-transparent hover:text-slate-900 dark:text-slate-300"
              }`}
            >
              Images
            </button>
            <button
              type="button"
              onClick={() => onSelectCategory("videos")}
              className={`py-1 border-b-2 transition-colors ${
                activeCategory === "videos"
                  ? "text-blue-600 border-blue-600"
                  : "text-slate-600 border-transparent hover:text-slate-900 dark:text-slate-300"
              }`}
            >
              Videos
            </button>
            <div className="relative">
              <button
                type="button"
                onClick={() => setMoreOpen((v) => !v)}
                className="flex items-center gap-1 py-1 text-slate-600 hover:text-slate-900 dark:text-slate-300 dark:hover:text-white"
              >
                More <ChevronDown className="w-3.5 h-3.5" />
              </button>
              {moreOpen && (
                <div className="absolute left-0 mt-2 w-48 rounded-xl bg-white dark:bg-slate-900 border border-slate-200 dark:border-slate-700 shadow-lg py-1.5 z-30">
                  {["news", "scholar", "maps"].map((cat) => (
                    <button
                      key={cat}
                      type="button"
                      onClick={() => {
                        onSelectCategory(cat);
                        setMoreOpen(false);
                      }}
                      className="w-full text-left px-4 py-2 text-sm capitalize text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800"
                    >
                      {cat}
                    </button>
                  ))}
                  <div className="my-1 border-t border-slate-100 dark:border-slate-800" />
                  <button
                    type="button"
                    onClick={() => {
                      setMoreOpen(false);
                      onOpenCrawler();
                    }}
                    className="w-full text-left px-4 py-2 text-sm text-blue-600 dark:text-blue-400 hover:bg-slate-50 dark:hover:bg-slate-800"
                  >
                    Crawler Studio
                  </button>
                  <button
                    type="button"
                    onClick={() => {
                      setMoreOpen(false);
                      onOpenStats();
                    }}
                    className="w-full text-left px-4 py-2 text-sm text-slate-700 dark:text-slate-200 hover:bg-slate-50 dark:hover:bg-slate-800"
                  >
                    Index Telemetry
                  </button>
                </div>
              )}
            </div>
          </nav>
        </div>

        <div className="flex items-center gap-2.5">
          {collections.length > 0 && (
            <select
              aria-label="Active index collection"
              value={collection}
              onChange={(e) => onCollectionChange(e.target.value)}
              className="hidden sm:block text-xs font-medium px-3 py-1.5 rounded-full bg-slate-100 dark:bg-slate-800 text-slate-700 dark:text-slate-200 border border-slate-200 dark:border-slate-700 focus:outline-none focus:border-blue-500"
            >
              {collections.map((c) => (
                <option key={c.name} value={c.name}>
                  Index: {c.name} ({c.documentCount})
                </option>
              ))}
            </select>
          )}

          <button
            type="button"
            onClick={onToggleDarkMode}
            title="Toggle light/dark theme"
            className="p-2 rounded-full text-slate-600 dark:text-slate-300 hover:bg-slate-100 dark:hover:bg-slate-800 transition-colors"
          >
            {darkMode ? <Sun className="w-[18px] h-[18px]" /> : <Moon className="w-[18px] h-[18px]" />}
          </button>

          <button
            type="button"
            onClick={onOpenCrawler}
            className="flex items-center gap-2 px-4 py-1.5 rounded-full border border-slate-200 dark:border-slate-700 bg-white dark:bg-slate-900 hover:bg-slate-50 dark:hover:bg-slate-800 text-[13px] font-medium text-slate-700 dark:text-slate-200 shadow-sm transition-colors"
          >
            <User className="w-3.5 h-3.5 text-slate-500" />
            <span>Sign In</span>
          </button>
        </div>
      </header>

      {/* Center Hero */}
      <main className="relative z-10 flex-1 flex flex-col items-center justify-center px-4 pb-12">
        <div className="flex flex-col items-center mb-7 text-center">
          <WebScoutEmblem className="w-16 h-16 mb-3" />
          <WebScoutWordmark size="lg" />
          <p className="mt-2.5 text-[15px] text-slate-600 dark:text-slate-400">
            Search Smarter. Discover More.
          </p>
        </div>

        <SearchBar
          value={query}
          onChange={onQueryChange}
          onSubmit={(q) => onSearch(q)}
          collection={collection}
          variant="hero"
          onVisualClick={() => {
            onSelectCategory("images");
            if (query.trim()) onSearch(query, "images");
            else onToast("Switched to Images filter — enter a query to search.");
          }}
          onVoiceUnsupported={() =>
            onToast("Voice recognition is not supported in this browser.")
          }
        />

        {/* Category Pills */}
        <div className="mt-6 flex flex-wrap items-center justify-center gap-2.5">
          {CATEGORY_PILLS.map(({ id, label, Icon }) => {
            const selected = activeCategory === id;
            return (
              <button
                key={id}
                type="button"
                onClick={() => {
                  onSelectCategory(id);
                  if (query.trim()) onSearch(query, id);
                }}
                className={`flex items-center gap-2 px-4 py-1.5 rounded-full border text-[13px] font-medium transition-all ${
                  selected
                    ? "bg-blue-50 border-blue-200 text-blue-700 dark:bg-blue-950/60 dark:border-blue-800 dark:text-blue-300"
                    : "bg-white dark:bg-slate-900 border-slate-200/90 dark:border-slate-700 text-slate-700 dark:text-slate-300 hover:bg-slate-50 dark:hover:bg-slate-800 shadow-xs"
                }`}
              >
                <Icon className="w-3.5 h-3.5 text-slate-500 dark:text-slate-400" />
                {label}
              </button>
            );
          })}
        </div>

        {/* Info Banner Card */}
        <div className="mt-8 w-full max-w-[540px] rounded-2xl border border-slate-200/80 dark:border-slate-800 bg-gradient-to-r from-slate-50/90 via-indigo-50/50 to-blue-50/80 dark:from-slate-900/90 dark:via-indigo-950/30 dark:to-slate-900 px-5 py-3.5 flex items-center justify-between gap-4 shadow-sm">
          <div className="flex items-center gap-3.5 min-w-0">
            <div className="w-9 h-9 rounded-xl bg-violet-100 dark:bg-violet-950/70 flex items-center justify-center shrink-0">
              <Zap className="w-4 h-4 text-violet-600 dark:text-violet-400" />
            </div>
            <div className="min-w-0">
              <p className="text-[13px] font-semibold text-slate-800 dark:text-slate-100">
                Fast. Reliable. Built for everyone.
              </p>
              <p className="text-[12px] text-slate-500 dark:text-slate-400 truncate">
                Powered by C++20 Inverted Index &amp; BM25F Ranking.
              </p>
            </div>
          </div>
          <button
            type="button"
            onClick={onOpenStats}
            className="flex items-center gap-1 text-[13px] font-semibold text-blue-600 hover:text-blue-700 dark:text-blue-400 shrink-0"
          >
            Learn More <ArrowRight className="w-3.5 h-3.5" />
          </button>
        </div>
      </main>

      {/* Bottom Footer */}
      <footer className="relative z-10 w-full border-t border-slate-100 dark:border-slate-800/80 bg-white/70 dark:bg-slate-950/70 backdrop-blur-sm px-6 sm:px-8 py-3.5 flex flex-col sm:flex-row items-center justify-between gap-3 text-[13px] text-slate-500 dark:text-slate-400">
        <div className="flex items-center gap-2.5">
          <WebScoutEmblem className="w-5 h-5" />
          <span className="font-semibold text-slate-700 dark:text-slate-200">WebScout</span>
          <span className="text-slate-300 dark:text-slate-700">|</span>
          <span className="flex items-center gap-1">
            A next-gen search engine by Aburahat72
            <Heart className="w-3.5 h-3.5 text-rose-500 fill-rose-500 inline" />
          </span>
        </div>

        <div className="flex items-center gap-5">
          <button type="button" onClick={onOpenStats} className="hover:text-slate-800 dark:hover:text-slate-200">
            Privacy
          </button>
          <span className="text-slate-300 dark:text-slate-700">|</span>
          <button type="button" onClick={onOpenStats} className="hover:text-slate-800 dark:hover:text-slate-200">
            Terms
          </button>
          <span className="text-slate-300 dark:text-slate-700">|</span>
          <button type="button" onClick={onOpenStats} className="hover:text-slate-800 dark:hover:text-slate-200">
            About
          </button>

          <div className="flex items-center gap-3 ml-2">
            <a
              href="https://github.com/aburahat72/WebScout"
              target="_blank"
              rel="noreferrer"
              title="WebScout on GitHub"
              className="hover:text-slate-900 dark:hover:text-white"
            >
              <Github className="w-4 h-4" />
            </a>
            <button
              type="button"
              onClick={onOpenCrawler}
              title="Crawler Studio"
              className="hover:text-slate-900 dark:hover:text-white"
            >
              <MessageSquare className="w-4 h-4" />
            </button>
            <a
              href="https://github.com/aburahat72/WebScout"
              target="_blank"
              rel="noreferrer"
              title="Project Docs"
              className="hover:text-slate-900 dark:hover:text-white"
            >
              <Youtube className="w-4 h-4" />
            </a>
          </div>
        </div>
      </footer>
    </div>
  );
}
