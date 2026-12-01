#include "webscout/core/application.hpp"
#include "webscout/crawler/crawler.hpp"
#include "webscout/crawler/http_client.hpp"
#include "webscout/crawler/robots_txt.hpp"
#include "webscout/errors/error.hpp"
#include "webscout/search/query_engine.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unordered_set>

namespace
{
    std::string baseUrl()
    {
        const char *value = std::getenv("WEBSCOUT_TEST_BASE_URL");

        if (value == nullptr)
        {
            throw std::runtime_error(
                "WEBSCOUT_TEST_BASE_URL is not configured."
            );
        }

        return value;
    }
}

namespace webscout::crawler
{
    TEST(HttpClientIntegration, DownloadsSuccessfulResponse)
    {
        HttpClient client;
        const auto response = client.get(baseUrl() + "/ok");

        EXPECT_EQ(response.statusCode, 200);
        EXPECT_EQ(response.body, "WebScout integration response");
        EXPECT_EQ(response.getHeader("content-type").value(), "text/plain");
    }

    TEST(HttpClientIntegration, FollowsRedirectAndKeepsFinalHeaders)
    {
        HttpClient client;
        const auto response = client.get(baseUrl() + "/redirect");

        EXPECT_EQ(response.statusCode, 200);
        EXPECT_EQ(response.body, "WebScout integration response");
        EXPECT_TRUE(response.getHeader("X-Final-Response").has_value());
        EXPECT_FALSE(response.getHeader("X-Redirect-Only").has_value());
    }

    TEST(HttpClientIntegration, RejectsOversizedResponse)
    {
        HttpClientOptions options;
        options.maxResponseBytes = 32;

        HttpClient client{options};

        EXPECT_THROW(
            (void)client.get(baseUrl() + "/large"),
            errors::Error
        );
    }

    TEST(HttpClientIntegration, RejectsOversizedHeaders)
    {
        HttpClientOptions options;
        options.maxResponseHeaderBytes = 1024;

        HttpClient client{options};

        EXPECT_THROW(
            (void)client.get(baseUrl() + "/large-header"),
            errors::Error
        );
    }

    TEST(HttpClientIntegration, DetectsRequestTimeout)
    {
        HttpClientOptions options;
        options.requestTimeout = std::chrono::milliseconds{100};
        options.connectTimeout = std::chrono::milliseconds{50};

        HttpClient client{options};

        try
        {
            (void)client.get(baseUrl() + "/slow");
            FAIL() << "Expected HTTP timeout.";
        }
        catch (const errors::Error &error)
        {
            EXPECT_EQ(
                error.code(),
                errors::ErrorCode::CRAWLER_REQUEST_TIMEOUT
            );
        }
    }

    TEST(HttpClientIntegration, AllowsConfiguredContentTypeAcrossRedirect)
    {
        HttpClientOptions options;
        options.allowedContentTypes = {"text/html", "application/xhtml+xml"};

        HttpClient client{options};
        const auto response = client.get(baseUrl() + "/redirect-to-html");

        EXPECT_EQ(response.statusCode, 200);
        EXPECT_NE(response.body.find("<h1>WebScout</h1>"), std::string::npos);
    }

    TEST(HttpClientIntegration, RejectsDisallowedContentType)
    {
        HttpClientOptions options;
        options.allowedContentTypes = {"text/html"};

        HttpClient client{options};

        EXPECT_THROW(
            (void)client.get(baseUrl() + "/pdf"),
            errors::Error
        );
    }

    TEST(HttpClientIntegration, ReusesClientAcrossMultipleRequests)
    {
        HttpClient client;

        const auto first = client.get(baseUrl() + "/ok");
        const auto second = client.get(Url::parse(baseUrl() + "/html"));

        EXPECT_EQ(first.statusCode, 200);
        EXPECT_EQ(first.body, "WebScout integration response");
        EXPECT_EQ(second.statusCode, 200);
        EXPECT_NE(second.body.find("WebScout"), std::string::npos);
    }

    TEST(HttpClientIntegration, FetchesAndEvaluatesRobotsTxt)
    {
        RobotsCache cache;

        EXPECT_TRUE(cache.isAllowed(Url::parse(baseUrl() + "/ok")));
        EXPECT_FALSE(
            cache.isAllowed(Url::parse(baseUrl() + "/private/secret")));
        EXPECT_TRUE(
            cache.isAllowed(Url::parse(baseUrl() + "/private/open")));
    }

    TEST(HttpClientIntegration, CrawlsMultiPageSiteToStoreEndToEnd)
    {
        const std::filesystem::path storePath =
            std::filesystem::temp_directory_path() /
            ("webscout_e2e_crawl_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count()) +
             ".wscr");

        struct Cleanup
        {
            std::filesystem::path path;
            ~Cleanup()
            {
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        } cleanup{storePath};

        CrawlerOptions options;
        options.workerThreads = 2;
        options.maxPages = 10;
        options.defaultHostDelay = std::chrono::milliseconds{5};
        options.sameOriginOnly = true;

        Crawler crawler(options);
        const CrawlStats stats = crawler.crawlToStore(
            {Url::parse(baseUrl() + "/site")},
            storePath);

        EXPECT_EQ(stats.pagesFetched, 2U);
        EXPECT_EQ(stats.pagesSkippedRobots, 1U);

        storage::CrawlStoreReader reader(storePath);
        storage::CrawledPage page;
        std::unordered_set<std::string> titles;

        while (reader.readNext(page))
        {
            titles.insert(page.title);
        }

        EXPECT_EQ(titles.size(), 2U);
        EXPECT_TRUE(titles.contains("Site Home"));
        EXPECT_TRUE(titles.contains("Site About"));
    }

    TEST(HttpClientIntegration, CrawlsIndexesAndSearchesEndToEndViaCli)
    {
        const std::filesystem::path workDir =
            std::filesystem::temp_directory_path() /
            ("webscout_full_e2e_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count()));

        struct Cleanup
        {
            std::filesystem::path path;
            ~Cleanup()
            {
                std::error_code ec;
                std::filesystem::remove_all(path, ec);
            }
        } cleanup{workDir};

        const std::string seedUrl = baseUrl() + "/site";
        const std::string indexDirStr = workDir.string();

        core::Application app;
        const char *crawlArgs[] = {
            "webscout", "crawl",
            seedUrl.c_str(),
            "--index-dir", indexDirStr.c_str(),
            "--max-pages", "10",
            "--threads", "2",
            "--delay-ms", "5",
            "--same-origin",
            "--auto-index",
            "--log-level", "error"
        };

        ASSERT_EQ(
            app.run(
                static_cast<int>(std::size(crawlArgs)),
                crawlArgs),
            EXIT_SUCCESS);

        const search::QueryEngine engine(workDir);
        EXPECT_EQ(engine.documentCount(), 2U);

        const search::SearchResponse homeResp = engine.search("WebScout Site");
        ASSERT_EQ(homeResp.totalHits, 2U);
        EXPECT_EQ(homeResp.results[0].title, "Site Home");

        const search::SearchResponse exactHomeResp =
            engine.search("\"WebScout Site\"");
        ASSERT_EQ(exactHomeResp.totalHits, 1U);
        EXPECT_EQ(exactHomeResp.results[0].title, "Site Home");

        const search::SearchResponse aboutResp = engine.search("crawler");
        ASSERT_EQ(aboutResp.totalHits, 1U);
        EXPECT_EQ(aboutResp.results[0].title, "Site About");
    }
} // namespace webscout::crawler
