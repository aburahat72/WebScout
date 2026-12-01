#include "webscout/crawler/robots_txt.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace webscout::crawler
{
    TEST(RobotsPolicyTest, SelectsLongestMatchingUserAgentGroup)
    {
        const std::string robots =
            "User-agent: *\n"
            "Disallow: /\n"
            "\n"
            "User-agent: WebScout\n"
            "Disallow: /private/\n"
            "Allow: /private/public.html\n"
            "Crawl-delay: 1.5\n"
            "Sitemap: https://example.com/sitemap.xml\n";

        const RobotsPolicy policy =
            RobotsPolicy::parse(robots, "WebScout/0.1.0");

        EXPECT_TRUE(policy.isAllowed(Url::parse("https://example.com/")));
        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/private/secret")));
        EXPECT_TRUE(policy.isAllowed(
            Url::parse("https://example.com/private/public.html")));

        ASSERT_TRUE(policy.crawlDelay().has_value());
        EXPECT_EQ(*policy.crawlDelay(), std::chrono::milliseconds{1500});
        ASSERT_EQ(policy.sitemaps().size(), 1U);
        EXPECT_EQ(policy.sitemaps()[0], "https://example.com/sitemap.xml");
    }

    TEST(RobotsPolicyTest, FallsBackToWildcardGroupAndMergesSameSpecificity)
    {
        const std::string robots =
            "\xEF\xBB\xBF"
            "# Comment line\n"
            "User-agent: OtherBot\n"
            "Disallow: /\n"
            "\n"
            "User-agent: *\n"
            "Disallow: /admin/ # inline comment\n"
            "\n"
            "User-agent: *\n"
            "Disallow: /tmp/\n";

        const RobotsPolicy policy =
            RobotsPolicy::parse(robots, "WebScout/0.1.0");

        EXPECT_TRUE(policy.isAllowed(Url::parse("https://example.com/blog")));
        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/admin/users")));
        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/tmp/data")));
    }

    TEST(RobotsPolicyTest, SupportsWildcardsEndAnchorsAndTieBreak)
    {
        const std::string robots =
            "User-agent: *\n"
            "Disallow: /search*\n"
            "Allow: /search/docs$\n"
            "Disallow: /*.pdf$\n"
            "Allow: /public/*.pdf$\n"
            "Disallow: /exact\n"
            "Allow: /exact\n";

        const RobotsPolicy policy =
            RobotsPolicy::parse(robots, "WebScout/0.1.0");

        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/search?q=test")));
        EXPECT_TRUE(
            policy.isAllowed(Url::parse("https://example.com/search/docs")));
        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/search/docs?v=1")));

        EXPECT_FALSE(
            policy.isAllowed(Url::parse("https://example.com/a/report.pdf")));
        EXPECT_TRUE(policy.isAllowed(
            Url::parse("https://example.com/public/report.pdf")));
        EXPECT_TRUE(policy.isAllowed(
            Url::parse("https://example.com/a/report.pdf?download=1")));

        // Equal length Allow vs Disallow: Allow wins per RFC 9309.
        EXPECT_TRUE(policy.isAllowed(Url::parse("https://example.com/exact")));
    }

    TEST(RobotsPolicyTest, IgnoresEmptyDisallowAndCapsCrawlDelay)
    {
        const std::string robots =
            "User-agent: WebScout\n"
            "Disallow:\n"
            "Crawl-delay: 99999\n";

        RobotsParseOptions options;
        options.maxCrawlDelay = std::chrono::seconds{10};

        const RobotsPolicy policy =
            RobotsPolicy::parse(robots, "WebScout/0.1.0", options);

        EXPECT_TRUE(policy.isAllowed(Url::parse("https://example.com/any")));
        ASSERT_TRUE(policy.crawlDelay().has_value());
        EXPECT_EQ(*policy.crawlDelay(), std::chrono::seconds{10});
    }

    TEST(RobotsCacheTest, CachesPoliciesWithLruEvictionAndStatusSemantics)
    {
        std::atomic<int> fetchCount{0};

        RobotsCacheOptions options;
        options.maxEntries = 2;

        RobotsCache cache(
            options,
            [&fetchCount](const Url &robotsUrl) -> HttpResponse
            {
                ++fetchCount;
                HttpResponse response;

                if (robotsUrl.host() == "a.example")
                {
                    response.statusCode = 200;
                    response.headers.push_back(
                        {"Content-Type", "text/plain; charset=utf-8"});
                    response.body = "User-agent: *\nDisallow: /blocked\n";
                }
                else if (robotsUrl.host() == "b.example")
                {
                    response.statusCode = 404;
                }
                else if (robotsUrl.host() == "c.example")
                {
                    response.statusCode = 503;
                }
                else
                {
                    response.statusCode = 200;
                    response.headers.push_back({"Content-Type", "text/html"});
                    response.body = "User-agent: *\nDisallow: /\n";
                }

                return response;
            });

        // 200 text/plain: cached after first fetch.
        EXPECT_FALSE(cache.isAllowed(Url::parse("https://a.example/blocked")));
        EXPECT_TRUE(cache.isAllowed(Url::parse("https://a.example/open")));
        EXPECT_EQ(fetchCount.load(), 1);

        // 404: allow all.
        EXPECT_TRUE(cache.isAllowed(Url::parse("https://b.example/anything")));
        EXPECT_EQ(fetchCount.load(), 2);

        // Touch a.example again so b.example becomes LRU, then insert c.example (503 -> disallow all).
        EXPECT_TRUE(cache.isAllowed(Url::parse("https://a.example/open")));
        EXPECT_FALSE(cache.isAllowed(Url::parse("https://c.example/home")));
        EXPECT_EQ(cache.size(), 2U);
        EXPECT_EQ(fetchCount.load(), 3);

        // b.example was evicted, so fetching it again increments fetchCount.
        EXPECT_TRUE(cache.isAllowed(Url::parse("https://b.example/again")));
        EXPECT_EQ(fetchCount.load(), 4);

        // Non-text/plain 200 (soft 404 HTML) -> allow all.
        EXPECT_TRUE(cache.isAllowed(Url::parse("https://html.example/page")));
    }

    TEST(RobotsCacheTest, DeduplicatesConcurrentFetchesPerOrigin)
    {
        std::atomic<int> fetchCount{0};

        RobotsCache cache(
            {},
            [&fetchCount](const Url &) -> HttpResponse
            {
                ++fetchCount;
                std::this_thread::sleep_for(std::chrono::milliseconds{40});
                HttpResponse response;
                response.statusCode = 200;
                response.body = "User-agent: *\nDisallow: /private\n";
                return response;
            });

        const Url target = Url::parse("https://concurrent.example/public");
        std::vector<std::thread> threads;
        std::atomic<int> allowedCount{0};

        for (int i = 0; i < 8; ++i)
        {
            threads.emplace_back([&]()
            {
                if (cache.isAllowed(target))
                {
                    ++allowedCount;
                }
            });
        }

        for (auto &thread : threads)
        {
            thread.join();
        }

        EXPECT_EQ(fetchCount.load(), 1);
        EXPECT_EQ(allowedCount.load(), 8);
    }

    TEST(RobotsCacheTest, RejectsInvalidOptionsAndEmptyUrl)
    {
        RobotsCacheOptions badOptions;
        badOptions.maxEntries = 0;
        EXPECT_THROW((void)RobotsCache(badOptions), errors::Error);

        RobotsCache cache;
        EXPECT_THROW((void)cache.isAllowed(Url{}), errors::Error);
    }
} // namespace webscout::crawler
