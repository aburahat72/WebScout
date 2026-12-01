#include "webscout/errors/error.hpp"
#include "webscout/storage/document_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace webscout::storage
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

    TEST(DocumentStoreTest, WritesAndReadsDocumentsInRandomAccessOrder)
    {
        TempDirGuard dir("webscout_docstore");

        CrawledPage page0;
        page0.urlHash = 1111;
        page0.fetchedAtEpochSeconds = 1700000100;
        page0.url = "https://example.com/";
        page0.canonicalUrl = "https://example.com/";
        page0.title = "Home Page";
        page0.description = "Main entry";
        page0.language = "en";
        page0.text = "WebScout search engine home content";
        page0.outLinks = {"https://example.com/a", "https://example.com/b"};

        CrawledPage page1;
        page1.urlHash = 2222;
        page1.fetchedAtEpochSeconds = 1700000200;
        page1.url = "https://example.com/a";
        page1.title = "Doc A";
        page1.text = "Inverted index details";

        {
            DocumentStoreWriter writer(dir.path());
            EXPECT_EQ(writer.addDocument(page0, 2U, 5U), 0U);
            EXPECT_EQ(writer.addDocument(page1, 2U, 3U), 1U);

            const DocumentCollectionStats writerStats = writer.stats();
            EXPECT_EQ(writerStats.documentCount, 2U);
            EXPECT_EQ(writerStats.totalTitleTokens, 4U);
            EXPECT_EQ(writerStats.totalBodyTokens, 8U);
            writer.close();
        }

        DocumentStoreReader reader(dir.path());
        EXPECT_EQ(reader.documentCount(), 2U);
        EXPECT_DOUBLE_EQ(reader.stats().avgTitleTokens(), 2.0);
        EXPECT_DOUBLE_EQ(reader.stats().avgBodyTokens(), 4.0);

        const DocumentMetadata &meta1 = reader.getMeta(1);
        EXPECT_EQ(meta1.urlHash, 2222U);
        EXPECT_EQ(meta1.titleTokenCount, 2U);
        EXPECT_EQ(meta1.bodyTokenCount, 3U);

        // Read out of order (doc 1 then doc 0).
        const StoredDocument doc1 = reader.getDocument(1);
        EXPECT_EQ(doc1.url, page1.url);
        EXPECT_EQ(doc1.title, page1.title);
        EXPECT_EQ(doc1.text, page1.text);

        const StoredDocument doc0 = reader.getDocument(0);
        EXPECT_EQ(doc0.url, page0.url);
        EXPECT_EQ(doc0.canonicalUrl, page0.canonicalUrl);
        EXPECT_EQ(doc0.title, page0.title);
        EXPECT_EQ(doc0.description, page0.description);
        EXPECT_EQ(doc0.language, page0.language);
        EXPECT_EQ(doc0.text, page0.text);
        EXPECT_EQ(doc0.meta.outLinkCount, 2U);

        EXPECT_FALSE(reader.tryGetMeta(2).has_value());
        EXPECT_THROW((void)reader.getMeta(2), errors::Error);
    }

    TEST(DocumentStoreTest, TruncatesStoredTextOnUtf8Boundary)
    {
        TempDirGuard dir("webscout_docstore_utf8");

        DocumentStoreWriterOptions opts;
        opts.maxStoredTextBytes = 4;

        CrawledPage page;
        page.urlHash = 42;
        page.url = "https://example.com/utf8";
        page.text = "\xC3\xA9\xC3\xA9\xC3\xA9"; // "ééé" (6 bytes)

        {
            DocumentStoreWriter writer(dir.path(), opts);
            EXPECT_EQ(writer.addDocument(page, 0U, 1U), 0U);
            writer.close();
        }

        DocumentStoreReader reader(dir.path());
        const StoredDocument doc = reader.getDocument(0);
        EXPECT_EQ(doc.text, "\xC3\xA9\xC3\xA9");
    }

    TEST(DocumentStoreTest, SupportsConcurrentReadsAndDetectsCorruption)
    {
        TempDirGuard dir("webscout_docstore_concurrent");

        {
            DocumentStoreWriter writer(dir.path());

            for (std::uint32_t i = 0; i < 8; ++i)
            {
                CrawledPage page;
                page.urlHash = i + 1;
                page.url = "https://example.com/" + std::to_string(i);
                page.title = "Title " + std::to_string(i);
                page.text = "Body " + std::to_string(i);
                (void)writer.addDocument(page, 2U, 2U);
            }

            writer.close();
        }

        DocumentStoreReader reader(dir.path());
        std::vector<std::thread> threads;

        for (int t = 0; t < 4; ++t)
        {
            threads.emplace_back([&reader]()
            {
                for (std::uint32_t i = 0; i < 8; ++i)
                {
                    const StoredDocument doc = reader.getDocument(i);
                    EXPECT_EQ(doc.title, "Title " + std::to_string(i));
                }
            });
        }

        for (auto &thread : threads)
        {
            thread.join();
        }

        // Corrupt a byte in docs.bin and verify checksum detects it.
        {
            const std::filesystem::path dataPath = dir.path() / "docs.bin";
            std::fstream mutate(
                dataPath,
                std::ios::binary | std::ios::in | std::ios::out);
            ASSERT_TRUE(mutate.is_open());
            mutate.seekp(16);
            char byte = 0;
            mutate.read(&byte, 1);
            mutate.seekp(16);
            byte ^= 0x3C;
            mutate.write(&byte, 1);
        }

        EXPECT_THROW((void)reader.getDocument(0), errors::Error);
    }

    TEST(DocumentStoreTest, HandlesEmptyCollectionAndInvalidOptions)
    {
        TempDirGuard dir("webscout_docstore_empty");

        DocumentStoreWriterOptions bad;
        bad.maxStoredTextBytes = 0;
        EXPECT_THROW((void)DocumentStoreWriter(dir.path(), bad), errors::Error);

        {
            DocumentStoreWriter writer(dir.path());
            writer.close();
        }

        DocumentStoreReader reader(dir.path());
        EXPECT_EQ(reader.documentCount(), 0U);
        EXPECT_DOUBLE_EQ(reader.stats().avgBodyTokens(), 0.0);
    }
} // namespace webscout::storage
