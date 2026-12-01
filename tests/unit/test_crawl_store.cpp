#include "webscout/errors/error.hpp"
#include "webscout/storage/crawl_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace webscout::storage
{
    namespace
    {
        class TempFileGuard
        {
        public:
            explicit TempFileGuard(std::string name)
                : path_(std::filesystem::temp_directory_path() /
                        (name + "_" +
                         std::to_string(std::chrono::steady_clock::now()
                                            .time_since_epoch()
                                            .count()) +
                         ".wscr"))
            {
            }

            ~TempFileGuard()
            {
                std::error_code ec;
                std::filesystem::remove(path_, ec);
            }

            const std::filesystem::path &path() const noexcept { return path_; }

        private:
            std::filesystem::path path_;
        };
    } // namespace

    TEST(CrawlStoreTest, RoundTripsMultipleCrawledPages)
    {
        TempFileGuard file("webscout_store_roundtrip");

        CrawledPage first;
        first.urlHash = 101;
        first.statusCode = 200;
        first.fetchedAtEpochSeconds = 1700000000;
        first.url = "https://example.com/";
        first.canonicalUrl = "https://example.com/";
        first.title = "Home";
        first.description = "Landing page";
        first.language = "en";
        first.text = "Welcome to WebScout";
        first.outLinks = {
            "https://example.com/about",
            "https://example.com/docs"
        };

        CrawledPage second;
        second.urlHash = 202;
        second.statusCode = 200;
        second.fetchedAtEpochSeconds = 1700000010;
        second.url = "https://example.com/about";
        second.title = "About";
        second.text = "Search engine from scratch";

        {
            CrawlStoreWriter writer(file.path());
            writer.write(first);
            writer.write(second);
            EXPECT_EQ(writer.recordCount(), 2U);
            writer.close();
        }

        CrawlStoreReader reader(file.path());
        CrawledPage loaded;

        ASSERT_TRUE(reader.readNext(loaded));
        EXPECT_EQ(loaded.urlHash, first.urlHash);
        EXPECT_EQ(loaded.statusCode, first.statusCode);
        EXPECT_EQ(loaded.fetchedAtEpochSeconds, first.fetchedAtEpochSeconds);
        EXPECT_EQ(loaded.url, first.url);
        EXPECT_EQ(loaded.canonicalUrl, first.canonicalUrl);
        EXPECT_EQ(loaded.title, first.title);
        EXPECT_EQ(loaded.description, first.description);
        EXPECT_EQ(loaded.language, first.language);
        EXPECT_EQ(loaded.text, first.text);
        EXPECT_EQ(loaded.outLinks, first.outLinks);

        ASSERT_TRUE(reader.readNext(loaded));
        EXPECT_EQ(loaded.urlHash, second.urlHash);
        EXPECT_EQ(loaded.url, second.url);
        EXPECT_EQ(loaded.title, second.title);
        EXPECT_EQ(loaded.text, second.text);
        EXPECT_TRUE(loaded.outLinks.empty());

        EXPECT_FALSE(reader.readNext(loaded));
    }

    TEST(CrawlStoreTest, DetectsCorruptedChecksumAndInvalidHeader)
    {
        TempFileGuard file("webscout_store_corrupt");

        {
            CrawlStoreWriter writer(file.path());
            CrawledPage page;
            page.urlHash = 1;
            page.statusCode = 200;
            page.url = "https://example.com/";
            page.text = "Integrity check";
            writer.write(page);
            writer.close();
        }

        // Flip a byte inside the payload.
        {
            std::fstream mutate(
                file.path(),
                std::ios::binary | std::ios::in | std::ios::out);
            ASSERT_TRUE(mutate.is_open());
            mutate.seekp(20);
            char byte = 0;
            mutate.read(&byte, 1);
            mutate.seekp(20);
            byte ^= 0x55;
            mutate.write(&byte, 1);
        }

        CrawlStoreReader reader(file.path());
        CrawledPage out;
        EXPECT_THROW((void)reader.readNext(out), errors::Error);

        TempFileGuard badHeader("webscout_store_bad_header");
        {
            std::ofstream raw(badHeader.path(), std::ios::binary);
            raw << "BAD!1234";
        }
        EXPECT_THROW((void)CrawlStoreReader(badHeader.path()), errors::Error);
    }
} // namespace webscout::storage
