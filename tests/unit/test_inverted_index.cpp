#include "webscout/errors/error.hpp"
#include "webscout/indexer/inverted_index.hpp"
#include "webscout/storage/crawl_store.hpp"
#include "webscout/storage/document_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace webscout::indexer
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
    } // namespace

    TEST(InvertedIndexTest, IndexesAndReadsFieldFreqsAndPositions)
    {
        TempDirGuard dir("webscout_inv_basic");

        {
            InvertedIndexWriter writer(dir.path());
            const auto [t0, b0] = writer.addDocument(
                0,
                "WebScout Search Engine",
                "search engine indexing with fast search postings");
            EXPECT_EQ(t0, 3U);
            EXPECT_EQ(b0, 7U);

            const auto [t1, b1] = writer.addDocument(
                1,
                "Web Crawler",
                "webscout crawler builds inverted index");
            EXPECT_EQ(t1, 2U);
            EXPECT_EQ(b1, 5U);

            const IndexBuildStats stats = writer.finish();
            EXPECT_EQ(stats.documentsIndexed, 2U);
            EXPECT_EQ(stats.segmentsFlushed, 1U);
            EXPECT_GT(stats.uniqueTerms, 0U);
        }

        InvertedIndexReader reader(dir.path());
        EXPECT_FALSE(reader.findTerm("nonexistent").has_value());

        const auto searchInfo = reader.findTerm("search");
        ASSERT_TRUE(searchInfo.has_value());
        EXPECT_EQ(searchInfo->docFreq, 1U);

        const auto searchPostings = reader.readPostings("search");
        ASSERT_EQ(searchPostings.size(), 1U);
        EXPECT_EQ(searchPostings[0].docId, 0U);
        EXPECT_EQ(searchPostings[0].titleFreq, 1U);
        EXPECT_EQ(searchPostings[0].bodyFreq, 2U);

        const auto positional = reader.readPositionalPostings("search");
        ASSERT_EQ(positional.size(), 1U);
        const std::vector<std::uint32_t> expectedPositions{0U, 5U};
        EXPECT_EQ(positional[0].bodyPositions, expectedPositions);

        const auto webscoutPostings = reader.readPostings("webscout");
        ASSERT_EQ(webscoutPostings.size(), 2U);
        EXPECT_EQ(webscoutPostings[0].docId, 0U);
        EXPECT_EQ(webscoutPostings[0].titleFreq, 1U);
        EXPECT_EQ(webscoutPostings[0].bodyFreq, 0U);
        EXPECT_EQ(webscoutPostings[1].docId, 1U);
        EXPECT_EQ(webscoutPostings[1].titleFreq, 0U);
        EXPECT_EQ(webscoutPostings[1].bodyFreq, 1U);
    }

    TEST(InvertedIndexTest, FlushesMultipleSegmentsAndMergesWithKWayMerge)
    {
        TempDirGuard dir("webscout_inv_merge");

        InvertedIndexWriterOptions opts;
        opts.memoryBudgetBytes = 64; // Force frequent segment flushes.

        {
            InvertedIndexWriter writer(dir.path(), Tokenizer{}, opts);

            for (std::uint32_t docId = 0; docId < 12; ++docId)
            {
                (void)writer.addDocument(
                    docId,
                    "Doc " + std::to_string(docId),
                    "common term shared alpha beta " +
                        std::to_string(docId));
            }

            const IndexBuildStats stats = writer.finish();
            EXPECT_EQ(stats.documentsIndexed, 12U);
            EXPECT_GT(stats.segmentsFlushed, 2U);
        }

        // Temporary segment files should be cleaned up after merge.
        EXPECT_FALSE(std::filesystem::exists(dir.path() / "seg_0.lex"));
        EXPECT_TRUE(std::filesystem::exists(dir.path() / "lexicon.bin"));
        EXPECT_TRUE(std::filesystem::exists(dir.path() / "postings.bin"));

        InvertedIndexReader reader(dir.path());
        const auto postings = reader.readPostings("common");
        ASSERT_EQ(postings.size(), 12U);

        for (std::uint32_t i = 0; i < 12; ++i)
        {
            EXPECT_EQ(postings[i].docId, i);
            EXPECT_EQ(postings[i].bodyFreq, 1U);
        }
    }

    TEST(InvertedIndexTest, BuildsFromCrawlStoreWithDocumentStoreIntegration)
    {
        TempDirGuard dir("webscout_inv_pipeline");
        const std::filesystem::path crawlFile = dir.path() / "crawl.wscr";
        const std::filesystem::path indexDir = dir.path() / "index";

        {
            storage::CrawlStoreWriter crawlWriter(crawlFile);

            storage::CrawledPage p0;
            p0.urlHash = 1001;
            p0.statusCode = 200;
            p0.url = "https://example.com/cpp";
            p0.title = "C++20 Systems";
            p0.text = "Modern C++20 systems programming and search engines";
            crawlWriter.write(p0);

            storage::CrawledPage p1;
            p1.urlHash = 1002;
            p1.statusCode = 200;
            p1.url = "https://example.com/search";
            p1.title = "Search Architecture";
            p1.text = "Inverted index and BM25 ranking in search";
            crawlWriter.write(p1);

            crawlWriter.close();
        }

        const IndexBuildStats stats =
            buildIndexFromCrawlStore(crawlFile, indexDir);

        EXPECT_EQ(stats.documentsIndexed, 2U);
        EXPECT_GT(stats.uniqueTerms, 5U);

        storage::DocumentStoreReader docReader(indexDir);
        EXPECT_EQ(docReader.documentCount(), 2U);
        EXPECT_EQ(docReader.getDocument(0).title, "C++20 Systems");
        EXPECT_EQ(docReader.getDocument(1).title, "Search Architecture");

        InvertedIndexReader idxReader(indexDir);
        const auto searchPostings = idxReader.readPostings("search");
        ASSERT_EQ(searchPostings.size(), 2U);
        EXPECT_EQ(searchPostings[0].docId, 0U);
        EXPECT_EQ(searchPostings[1].docId, 1U);
    }

    TEST(InvertedIndexTest, SupportsConcurrentReadsAndValidatesErrors)
    {
        TempDirGuard dir("webscout_inv_concurrent");

        {
            InvertedIndexWriter writer(dir.path());
            (void)writer.addDocument(0, "Alpha", "shared beta");
            EXPECT_THROW(
                (void)writer.addDocument(0, "Dup", "fail"),
                errors::Error);
            (void)writer.addDocument(1, "Gamma", "shared delta");
            (void)writer.finish();
            EXPECT_THROW((void)writer.finish(), errors::Error);
        }

        InvertedIndexReader reader(dir.path());
        std::vector<std::thread> threads;

        for (int t = 0; t < 4; ++t)
        {
            threads.emplace_back([&reader]()
            {
                for (int i = 0; i < 10; ++i)
                {
                    const auto postings = reader.readPostings("shared");
                    ASSERT_EQ(postings.size(), 2U);
                    EXPECT_EQ(postings[0].docId, 0U);
                    EXPECT_EQ(postings[1].docId, 1U);
                }
            });
        }

        for (auto &thread : threads)
        {
            thread.join();
        }
    }
} // namespace webscout::indexer
