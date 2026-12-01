#include "webscout/errors/error.hpp"
#include "webscout/indexer/inverted_index.hpp"
#include "webscout/search/query_engine.hpp"
#include "webscout/storage/crawl_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace webscout::search
{
    namespace
    {
        class TempDirGuard
        {
        public:
            explicit TempDirGuard(std::string prefix)
                : path_(std::filesystem::temp_directory_path() /
                        (prefix + "_" +
                         std::to_string(std::chrono::steady_clock::now()
                                            .time_since_epoch()
                                            .count())))
            {
            }

            ~TempDirGuard()
            {
                std::error_code ec;
                std::filesystem::remove_all(path_, ec);
            }

            const std::filesystem::path &path() const noexcept { return path_; }

        private:
            std::filesystem::path path_;
        };

        void buildSampleIndex(const std::filesystem::path &root)
        {
            const std::filesystem::path crawlFile = root / "crawl.wscr";
            const std::filesystem::path indexDir = root / "index";

            storage::CrawlStoreWriter crawlWriter(crawlFile);

            storage::CrawledPage p0;
            p0.urlHash = 1;
            p0.statusCode = 200;
            p0.url = "https://example.com/intro";
            p0.title = "Search Engine Architecture";
            p0.description = "Overview of search engines";
            p0.text = "Modern systems build a search engine using an inverted "
                      "index and BM25 ranking for fast retrieval.";
            crawlWriter.write(p0);

            storage::CrawledPage p1;
            p1.urlHash = 2;
            p1.statusCode = 200;
            p1.url = "https://example.com/crawler";
            p1.title = "Web Crawler Guide";
            p1.text = "A polite web crawler fetches pages and extracts "
                      "links for the search pipeline.";
            crawlWriter.write(p1);

            storage::CrawledPage p2;
            p2.urlHash = 3;
            p2.statusCode = 200;
            p2.url = "https://example.com/bm25";
            p2.title = "BM25 Ranking";
            p2.text = "BM25 scores documents based on term frequency and "
                      "inverse document frequency. The engine uses search "
                      "scores to rank results.";
            crawlWriter.write(p2);

            crawlWriter.close();
            (void)indexer::buildIndexFromCrawlStore(crawlFile, indexDir);
        }
    } // namespace

    TEST(QueryEngineTest, RanksTitleAndMultiTermMatchesWithBm25)
    {
        TempDirGuard dir("webscout_qe_rank");
        buildSampleIndex(dir.path());

        const QueryEngine engine(dir.path() / "index");
        EXPECT_EQ(engine.documentCount(), 3U);
        EXPECT_GT(engine.termCount(), 10U);

        SearchOptions opts;
        opts.highlightPrefix = "[";
        opts.highlightSuffix = "]";

        const SearchResponse resp = engine.search("search engine", opts);
        ASSERT_EQ(resp.totalHits, 2U);
        ASSERT_EQ(resp.results.size(), 2U);

        // Doc 0 has "Search Engine" in title + exact phrase in body -> must rank #1.
        EXPECT_EQ(resp.results[0].url, "https://example.com/intro");
        EXPECT_EQ(resp.results[1].url, "https://example.com/bm25");
        EXPECT_GT(resp.results[0].score, resp.results[1].score);
        EXPECT_NE(resp.results[0].snippet.find("[search]"), std::string::npos);
        EXPECT_NE(resp.results[0].snippet.find("[engine]"), std::string::npos);
    }

    TEST(QueryEngineTest, SupportsOrOperatorPaginationAndQuotedPhrases)
    {
        TempDirGuard dir("webscout_qe_phrase");
        buildSampleIndex(dir.path());

        const QueryEngine engine(dir.path() / "index");

        // Exact phrase in body ("search engine") matches only doc 0.
        const SearchResponse bodyPhrase = engine.search("\"search engine\"");
        ASSERT_EQ(bodyPhrase.totalHits, 1U);
        EXPECT_EQ(bodyPhrase.results[0].url, "https://example.com/intro");

        // Exact phrase in title ("web crawler") matches doc 1.
        const SearchResponse titlePhrase = engine.search("\"web crawler\"");
        ASSERT_EQ(titlePhrase.totalHits, 1U);
        EXPECT_EQ(titlePhrase.results[0].url, "https://example.com/crawler");

        // Non-contiguous words fail phrase filter.
        const SearchResponse missPhrase = engine.search("\"engine crawler\"");
        EXPECT_EQ(missPhrase.totalHits, 0U);

        // OR operator matches all 3 docs for "search", paginated cleanly.
        SearchOptions page2Opts;
        page2Opts.defaultOperator = QueryOperator::Or;
        page2Opts.offset = 1;
        page2Opts.limit = 1;

        const SearchResponse page2 = engine.search("search", page2Opts);
        EXPECT_EQ(page2.totalHits, 3U);
        ASSERT_EQ(page2.results.size(), 1U);
    }

    TEST(QueryEngineTest, HandlesEmptyQueriesUnknownTermsAndConcurrentSearch)
    {
        TempDirGuard dir("webscout_qe_concurrent");
        buildSampleIndex(dir.path());

        const QueryEngine engine(dir.path() / "index");

        EXPECT_EQ(engine.search("").totalHits, 0U);
        EXPECT_EQ(engine.search("   !!!   ").totalHits, 0U);
        EXPECT_EQ(engine.search("nonexistentterm").totalHits, 0U);

        SearchOptions badOpts;
        badOpts.limit = 0;
        EXPECT_THROW((void)engine.search("search", badOpts), errors::Error);

        std::vector<std::thread> threads;

        for (int t = 0; t < 4; ++t)
        {
            threads.emplace_back([&engine]()
            {
                for (int i = 0; i < 10; ++i)
                {
                    const SearchResponse resp = engine.search("bm25");
                    ASSERT_EQ(resp.totalHits, 2U);
                    EXPECT_EQ(resp.results[0].url, "https://example.com/bm25");
                    EXPECT_EQ(resp.results[1].url, "https://example.com/intro");
                }
            });
        }

        for (auto &thread : threads)
        {
            thread.join();
        }
    }
} // namespace webscout::search
