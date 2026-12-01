#include "webscout/crawler/crawler.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace webscout::crawler
{
    namespace
    {
        HttpResponse makeHtmlResponse(std::string body, long status = 200)
        {
            HttpResponse response;
            response.statusCode = status;
            response.headers.push_back(
                {"Content-Type", "text/html; charset=utf-8"});
            response.body = std::move(body);
            return response;
        }
    } // namespace

    TEST(CrawlerTest, CrawlsGraphRespectingRobotsNoIndexNoFollowAndRetries)
    {
        std::atomic<int> flakyCalls{0};

        CrawlerOptions options;
        options.workerThreads = 2;
        options.maxPages = 10;
        options.maxDepth = 3;
        options.maxRetries = 1;
        options.retryBaseDelay = std::chrono::milliseconds{1};
        options.defaultHostDelay = std::chrono::milliseconds{1};
        options.sameOriginOnly = true;

        auto pageFetcher = [&flakyCalls](const Url &url) -> HttpResponse
        {
            const std::string path(url.path());

            if (path == "/")
            {
                return makeHtmlResponse(
                    "<html><head><title>Home</title></head><body>"
                    "<a href='/docs'>Docs</a>"
                    "<a href='/private'>Private</a>"
                    "<a href='/noindex'>NoIndex</a>"
                    "<a href='/untrusted' rel='nofollow'>Untrusted</a>"
                    "<a href='/flaky'>Flaky</a>"
                    "<a href='https://external.example/'>External</a>"
                    "</body></html>");
            }

            if (path == "/docs")
            {
                return makeHtmlResponse(
                    "<html><head><title>Docs</title></head>"
                    "<body><p>Documentation text</p>"
                    "<a href='/docs/sub'>Sub</a></body></html>");
            }

            if (path == "/docs/sub")
            {
                return makeHtmlResponse(
                    "<html><head><title>Sub</title></head>"
                    "<body><p>Subpage</p></body></html>");
            }

            if (path == "/noindex")
            {
                return makeHtmlResponse(
                    "<html><head><meta name='robots' content='noindex'>"
                    "<title>Hidden</title></head>"
                    "<body><a href='/from-noindex'>Linked</a></body></html>");
            }

            if (path == "/from-noindex")
            {
                return makeHtmlResponse(
                    "<html><head><title>From NoIndex</title></head>"
                    "<body><p>Indexed child</p></body></html>");
            }

            if (path == "/flaky")
            {
                if (flakyCalls.fetch_add(1) == 0)
                {
                    return makeHtmlResponse("Busy", 503);
                }

                return makeHtmlResponse(
                    "<html><head><title>Recovered</title></head>"
                    "<body><p>OK after retry</p></body></html>");
            }

            HttpResponse notFound;
            notFound.statusCode = 404;
            return notFound;
        };

        auto robotsFetcher = [](const Url &) -> HttpResponse
        {
            HttpResponse response;
            response.statusCode = 200;
            response.headers.push_back({"Content-Type", "text/plain"});
            response.body = "User-agent: *\nDisallow: /private\n";
            return response;
        };

        Crawler crawler(options, pageFetcher, robotsFetcher);

        std::mutex collectedMutex;
        std::unordered_map<std::string, storage::CrawledPage> collected;

        const CrawlStats stats = crawler.crawl(
            {Url::parse("https://site.example/")},
            [&](const storage::CrawledPage &page)
            {
                std::lock_guard<std::mutex> lock(collectedMutex);
                collected.emplace(page.url, page);
            });

        EXPECT_EQ(stats.pagesFetched, 5U);
        EXPECT_EQ(stats.pagesSkippedRobots, 1U);
        EXPECT_EQ(stats.pagesSkippedNoIndex, 1U);
        EXPECT_EQ(stats.pagesRetried, 1U);
        EXPECT_EQ(stats.pagesFailed, 0U);

        EXPECT_TRUE(collected.contains("https://site.example/"));
        EXPECT_TRUE(collected.contains("https://site.example/docs"));
        EXPECT_TRUE(collected.contains("https://site.example/docs/sub"));
        EXPECT_TRUE(collected.contains("https://site.example/from-noindex"));
        EXPECT_TRUE(collected.contains("https://site.example/flaky"));
        EXPECT_FALSE(collected.contains("https://site.example/private"));
        EXPECT_FALSE(collected.contains("https://site.example/noindex"));
        EXPECT_FALSE(collected.contains("https://site.example/untrusted"));
        EXPECT_FALSE(collected.contains("https://external.example/"));
    }

    TEST(CrawlerTest, EnforcesMaxPagesAndWritesToCrawlStore)
    {
        const std::filesystem::path storePath =
            std::filesystem::temp_directory_path() /
            ("webscout_crawler_store_" +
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
        options.workerThreads = 3;
        options.maxPages = 3;
        options.defaultHostDelay = std::chrono::milliseconds{1};
        options.respectRobotsTxt = false;

        auto pageFetcher = [](const Url &url) -> HttpResponse
        {
            if (url.path() == "/")
            {
                return makeHtmlResponse(
                    "<a href='/1'>1</a><a href='/2'>2</a>"
                    "<a href='/3'>3</a><a href='/4'>4</a>");
            }

            return makeHtmlResponse(
                "<html><head><title>Page</title></head>"
                "<body><p>Content</p></body></html>");
        };

        Crawler crawler(options, pageFetcher);
        const CrawlStats stats = crawler.crawlToStore(
            {Url::parse("https://limit.example/")},
            storePath);

        EXPECT_EQ(stats.pagesFetched, 3U);

        storage::CrawlStoreReader reader(storePath);
        storage::CrawledPage page;
        std::size_t readCount = 0;

        while (reader.readNext(page))
        {
            ++readCount;
        }

        EXPECT_EQ(readCount, 3U);
    }

    TEST(CrawlerTest, DeduplicatesCanonicalAndRedirectTargets)
    {
        CrawlerOptions options;
        options.workerThreads = 1;
        options.maxPages = 10;
        options.defaultHostDelay = std::chrono::milliseconds{1};
        options.respectRobotsTxt = false;

        auto pageFetcher = [](const Url &url) -> HttpResponse
        {
            if (url.path() == "/")
            {
                return makeHtmlResponse(
                    "<a href='/canonical'>C</a>"
                    "<a href='/alias'>A</a>"
                    "<a href='/redir'>R</a>");
            }

            if (url.path() == "/alias")
            {
                return makeHtmlResponse(
                    "<html><head><link rel='canonical' href='/canonical'>"
                    "<title>Alias</title></head><body>Alias</body></html>");
            }

            if (url.path() == "/redir")
            {
                HttpResponse response = makeHtmlResponse(
                    "<html><head><title>Canonical</title></head>"
                    "<body>Target</body></html>");
                response.effectiveUrl = "https://canon.example/canonical";
                return response;
            }

            return makeHtmlResponse(
                "<html><head><title>Canonical</title></head>"
                "<body>Target</body></html>");
        };

        Crawler crawler(options, pageFetcher);
        std::vector<std::string> storedUrls;

        const CrawlStats stats = crawler.crawl(
            {Url::parse("https://canon.example/")},
            [&](const storage::CrawledPage &page)
            {
                storedUrls.push_back(page.url);
            });

        EXPECT_EQ(stats.pagesFetched, 2U);
        EXPECT_EQ(stats.pagesSkippedDuplicateCanonical, 2U);
    }

    TEST(CrawlerTest, BuildsOptionsFromConfigAndRejectsInvalidInputs)
    {
        config::Config cfg;
        cfg.maxConcurrentRequests = 6;
        cfg.maxPages = 250;
        cfg.userAgent = "CustomBot/1.0";

        const CrawlerOptions opts = CrawlerOptions::fromConfig(cfg);
        EXPECT_EQ(opts.workerThreads, 6U);
        EXPECT_EQ(opts.maxPages, 250U);
        EXPECT_EQ(opts.userAgent, "CustomBot/1.0");

        Crawler crawler;
        EXPECT_THROW(
            (void)crawler.crawl({}, [](const storage::CrawledPage &) {}),
            errors::Error);

        CrawlerOptions badOpts;
        badOpts.workerThreads = 0;
        EXPECT_THROW((void)Crawler(badOpts), errors::Error);
    }
} // namespace webscout::crawler
