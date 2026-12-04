import React, { useCallback, useEffect, useState } from "react";
import { fetchCollections, searchIndex } from "./api/webscoutApi.js";
import { HomeView } from "./components/HomeView.jsx";
import { CrawlerModal, IndexStatsModal, JsonModal } from "./components/Modals.jsx";
import { ResultsView } from "./components/ResultsView.jsx";

function readUrlState() {
  const params = new URLSearchParams(window.location.search);
  return {
    q: params.get("q") || "",
    collection: params.get("collection") || "index",
    category: params.get("tab") || "all",
    page: Math.max(1, Number.parseInt(params.get("page") || "1", 10) || 1),
  };
}

export function App() {
  const initial = readUrlState();

  const [queryInput, setQueryInput] = useState(initial.q);
  const [submittedQuery, setSubmittedQuery] = useState(initial.q);
  const [collection, setCollection] = useState(initial.collection);
  const [collections, setCollections] = useState([]);
  const [activeCategory, setActiveCategory] = useState(initial.category);
  const [page, setPage] = useState(initial.page);
  const [searchOptions, setSearchOptions] = useState({
    operator: "and",
    stem: false,
    noStopWords: false,
  });

  const [searchData, setSearchData] = useState(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState("");

  const [darkMode, setDarkMode] = useState(false);
  const [crawlerOpen, setCrawlerOpen] = useState(false);
  const [statsOpen, setStatsOpen] = useState(false);
  const [jsonOpen, setJsonOpen] = useState(false);
  const [toast, setToast] = useState("");

  const limit = 10;

  useEffect(() => {
    document.documentElement.classList.toggle("dark", darkMode);
  }, [darkMode]);

  useEffect(() => {
    if (!toast) return undefined;
    const t = setTimeout(() => setToast(""), 3000);
    return () => clearTimeout(t);
  }, [toast]);

  const loadCollections = useCallback(async () => {
    try {
      const res = await fetchCollections();
      const list = res.collections || [];
      setCollections(list);
      if (list.length > 0 && !list.some((c) => c.name === collection)) {
        setCollection(list[0].name);
      }
    } catch {
      // Backend might still be booting.
    }
  }, [collection]);

  useEffect(() => {
    loadCollections();
  }, [loadCollections]);

  const syncUrl = useCallback((nextQ, nextCol, nextCat, nextPage) => {
    const params = new URLSearchParams();
    if (nextQ) params.set("q", nextQ);
    if (nextCol && nextCol !== "index") params.set("collection", nextCol);
    if (nextCat && nextCat !== "all") params.set("tab", nextCat);
    if (nextPage > 1) params.set("page", String(nextPage));

    const qs = params.toString();
    const target = qs ? `${window.location.pathname}?${qs}` : window.location.pathname;
    window.history.pushState({}, "", target);
  }, []);

  useEffect(() => {
    const onPopState = () => {
      const st = readUrlState();
      setQueryInput(st.q);
      setSubmittedQuery(st.q);
      setCollection(st.collection);
      setActiveCategory(st.category);
      setPage(st.page);
    };
    window.addEventListener("popstate", onPopState);
    return () => window.removeEventListener("popstate", onPopState);
  }, []);

  const executeSearch = useCallback(
    async (qValue, colValue, pageValue, optsValue) => {
      const trimmed = qValue.trim();
      if (!trimmed) return;

      setLoading(true);
      setError("");
      try {
        const res = await searchIndex({
          q: trimmed,
          collection: colValue,
          limit,
          offset: (pageValue - 1) * limit,
          operator: optsValue.operator,
          stem: optsValue.stem,
          noStopWords: optsValue.noStopWords,
        });
        setSearchData(res);
      } catch (err) {
        setError(err.message);
      } finally {
        setLoading(false);
      }
    },
    []
  );

  useEffect(() => {
    if (submittedQuery.trim()) {
      executeSearch(submittedQuery, collection, page, searchOptions);
    }
  }, [submittedQuery, collection, page, searchOptions, executeSearch]);

  const handleSearchSubmit = (rawQ, overrideCategory) => {
    const trimmed = (rawQ ?? queryInput).trim();
    if (!trimmed) {
      setToast("Enter a search query first.");
      return;
    }
    const nextCat = overrideCategory || activeCategory;
    setQueryInput(trimmed);
    setSubmittedQuery(trimmed);
    setActiveCategory(nextCat);
    setPage(1);
    syncUrl(trimmed, collection, nextCat, 1);
  };

  const handleGoHome = () => {
    setSubmittedQuery("");
    setQueryInput("");
    setSearchData(null);
    setActiveCategory("all");
    setPage(1);
    syncUrl("", collection, "all", 1);
  };

  const handleCollectionChange = (nextCol) => {
    setCollection(nextCol);
    setPage(1);
    syncUrl(submittedQuery, nextCol, activeCategory, 1);
  };

  const handleCategoryChange = (nextCat) => {
    setActiveCategory(nextCat);
    if (submittedQuery) {
      syncUrl(submittedQuery, collection, nextCat, page);
    }
  };

  const handlePageChange = (nextPage) => {
    setPage(nextPage);
    syncUrl(submittedQuery, collection, activeCategory, nextPage);
    window.scrollTo({ top: 0, behavior: "smooth" });
  };

  const isResultsView = Boolean(submittedQuery.trim());

  return (
    <>
      {isResultsView ? (
        <ResultsView
          query={queryInput}
          onQueryChange={setQueryInput}
          onSearch={handleSearchSubmit}
          onGoHome={handleGoHome}
          activeCategory={activeCategory}
          onSelectCategory={handleCategoryChange}
          collection={collection}
          collections={collections}
          onCollectionChange={handleCollectionChange}
          searchOptions={searchOptions}
          onUpdateSearchOptions={(opts) => {
            setSearchOptions(opts);
            setPage(1);
          }}
          page={page}
          limit={limit}
          onPageChange={handlePageChange}
          data={searchData}
          loading={loading}
          error={error}
          darkMode={darkMode}
          onToggleDarkMode={() => setDarkMode((d) => !d)}
          onOpenCrawler={() => setCrawlerOpen(true)}
          onOpenStats={() => setStatsOpen(true)}
          onOpenJson={() => setJsonOpen(true)}
          onToast={setToast}
        />
      ) : (
        <HomeView
          query={queryInput}
          onQueryChange={setQueryInput}
          onSearch={handleSearchSubmit}
          activeCategory={activeCategory}
          onSelectCategory={handleCategoryChange}
          collection={collection}
          collections={collections}
          onCollectionChange={handleCollectionChange}
          darkMode={darkMode}
          onToggleDarkMode={() => setDarkMode((d) => !d)}
          onOpenCrawler={() => setCrawlerOpen(true)}
          onOpenStats={() => setStatsOpen(true)}
          onToast={setToast}
        />
      )}

      <CrawlerModal
        open={crawlerOpen}
        onClose={() => setCrawlerOpen(false)}
        defaultCollection={collection}
        onCrawlCompleted={(crawledCol) => {
          loadCollections();
          setCollection(crawledCol);
          setToast(`Crawl & index complete in '${crawledCol}'.`);
        }}
      />

      <IndexStatsModal
        open={statsOpen}
        onClose={() => setStatsOpen(false)}
        collection={collection}
        onRebuilt={() => {
          loadCollections();
          setToast(`Rebuilt index '${collection}'.`);
        }}
      />

      <JsonModal
        open={jsonOpen}
        onClose={() => setJsonOpen(false)}
        payload={searchData}
      />

      {toast && (
        <div className="fixed bottom-5 right-5 z-50 px-4 py-2.5 rounded-full bg-slate-900 dark:bg-white text-white dark:text-slate-900 text-xs font-medium shadow-lg">
          {toast}
        </div>
      )}
    </>
  );
}

export default App;
