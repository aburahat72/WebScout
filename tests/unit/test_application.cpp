#include "webscout/config/config.hpp"
#include "webscout/core/application.hpp"
#include "webscout/storage/crawl_store.hpp"
#include "webscout/utils/logger.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace webscout::core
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

    TEST(ApplicationTest, StartsSuccessfullyWithDefaultConfiguration)
    {
        Application application;

        EXPECT_EQ(application.run(), EXIT_SUCCESS);
    }

    TEST(ApplicationTest, RejectsInvalidConfiguration)
    {
        Application application;
        config::Config config;

        config.maxPages = 0;

        EXPECT_EQ(application.run(config), EXIT_FAILURE);
    }

    TEST(ApplicationTest, RespectsConfiguredLogLevel)
    {
        Application application;
        config::Config config;

        config.logLevel = utils::LogLevel::ERROR;

        EXPECT_EQ(application.run(config), EXIT_SUCCESS);
    }

    TEST(ApplicationTest, PrintsHelpAndRejectsUnknownCommands)
    {
        Application application;

        const char *helpArgs[] = {"webscout", "--help"};
        EXPECT_EQ(application.run(2, helpArgs), EXIT_SUCCESS);

        const char *badCmdArgs[] = {"webscout", "unknown"};
        EXPECT_EQ(application.run(2, badCmdArgs), EXIT_FAILURE);

        const char *missingUrlArgs[] = {"webscout", "crawl"};
        EXPECT_EQ(application.run(2, missingUrlArgs), EXIT_FAILURE);
    }

    TEST(ApplicationTest, ExecutesIndexAndSearchSubcommandsViaCli)
    {
        TempDirGuard dir("webscout_app_cli");
        const std::filesystem::path crawlFile = dir.path() / "crawl.wscr";
        const std::filesystem::path indexDir = dir.path() / "index";
        const std::string crawlStr = crawlFile.string();
        const std::string indexStr = indexDir.string();

        {
            storage::CrawlStoreWriter writer(crawlFile);
            storage::CrawledPage page;
            page.urlHash = 12345;
            page.statusCode = 200;
            page.url = "https://example.com/guide";
            page.title = "WebScout CLI Guide";
            page.text = "Build and search an inverted index from the command line.";
            writer.write(page);
            writer.close();
        }

        Application application;

        const char *indexArgs[] = {
            "webscout", "index",
            "--input", crawlStr.c_str(),
            "--index-dir", indexStr.c_str(),
            "--log-level", "error"
        };
        EXPECT_EQ(application.run(8, indexArgs), EXIT_SUCCESS);

        std::ostringstream captured;
        std::streambuf *oldBuf = std::cout.rdbuf(captured.rdbuf());

        const char *searchArgs[] = {
            "webscout", "search",
            "inverted", "index",
            "--index-dir", indexStr.c_str(),
            "--highlight",
            "--json"
        };
        const int searchExit = application.run(8, searchArgs);
        std::cout.rdbuf(oldBuf);

        EXPECT_EQ(searchExit, EXIT_SUCCESS);
        const std::string json = captured.str();
        EXPECT_NE(json.find("\"totalHits\":1"), std::string::npos);
        EXPECT_NE(json.find("https://example.com/guide"), std::string::npos);
        EXPECT_NE(json.find("[inverted] [index]"), std::string::npos);
    }
} // namespace webscout::core
