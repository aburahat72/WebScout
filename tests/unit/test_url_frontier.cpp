#include "webscout/crawler/url_frontier.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace webscout::crawler
{
    TEST(UrlFrontierTest, DeduplicatesCanonicalUrlsAndTracksSeenState)
    {
        UrlFrontier frontier;

        EXPECT_TRUE(frontier.enqueue(Url::parse("https://example.com/page#one"), 0));
        EXPECT_FALSE(frontier.enqueue(Url::parse("HTTPS://Example.COM:443/page#two"), 0));

        std::vector<Url> batch{
            Url::parse("https://example.com/page"),
            Url::parse("https://example.com/about"),
            Url::parse("https://example.com/about#team"),
            Url::parse("https://other.example/")
        };

        EXPECT_EQ(frontier.enqueueBatch(std::move(batch), 1), 2U);
        EXPECT_EQ(frontier.queuedCount(), 3U);
        EXPECT_EQ(frontier.seenCount(), 3U);
        EXPECT_TRUE(frontier.hasSeen(Url::parse("https://example.com/about")));
        EXPECT_FALSE(frontier.hasSeen(Url::parse("https://example.com/missing")));
        EXPECT_TRUE(frontier.markSeen(Url::parse("https://example.com/redirect")));
        EXPECT_FALSE(frontier.markSeen(Url::parse("https://example.com/redirect")));
    }

    TEST(UrlFrontierTest, EnforcesDepthAndCapacityLimits)
    {
        UrlFrontierOptions options;
        options.maxDepth = 1;
        options.maxQueuedUrls = 3;
        options.maxUrlsPerHost = 2;

        UrlFrontier frontier(options);

        EXPECT_FALSE(frontier.enqueue(Url::parse("https://a.example/too-deep"), 2));
        EXPECT_TRUE(frontier.enqueue(Url::parse("https://a.example/1"), 0));
        EXPECT_TRUE(frontier.enqueue(Url::parse("https://a.example/2"), 1));
        // Exceeds per-host cap (2).
        EXPECT_FALSE(frontier.enqueue(Url::parse("https://a.example/3"), 1));

        EXPECT_TRUE(frontier.enqueue(Url::parse("https://b.example/1"), 0));
        // Exceeds maxQueuedUrls (3).
        EXPECT_FALSE(frontier.enqueue(Url::parse("https://c.example/1"), 0));
    }

    TEST(UrlFrontierTest, EnforcesPerHostConcurrencyAndPolitenessDelay)
    {
        UrlFrontierOptions options;
        options.maxConcurrentPerHost = 1;
        options.defaultHostDelay = std::chrono::milliseconds{40};

        UrlFrontier frontier(options);

        ASSERT_TRUE(frontier.enqueue(Url::parse("https://a.example/1"), 0));
        ASSERT_TRUE(frontier.enqueue(Url::parse("https://a.example/2"), 0));
        ASSERT_TRUE(frontier.enqueue(Url::parse("https://b.example/1"), 0));

        // First pop: a.example/1. Second pop must skip a.example/2 (in-flight) and return b.example/1.
        const auto first = frontier.tryPop();
        ASSERT_TRUE(first.has_value());
        EXPECT_EQ(first->url.toString(), "https://a.example/1");

        const auto second = frontier.tryPop();
        ASSERT_TRUE(second.has_value());
        EXPECT_EQ(second->url.toString(), "https://b.example/1");

        EXPECT_EQ(frontier.inFlightCount(), 2U);
        EXPECT_FALSE(frontier.tryPop().has_value());

        // Complete a.example with cooldown -> tryPop returns waitHint > 0, waitPop waits and pops a.example/2.
        frontier.complete(first->url.origin());
        std::chrono::milliseconds waitHint{0};
        EXPECT_FALSE(frontier.tryPop(&waitHint).has_value());
        EXPECT_GT(waitHint.count(), 0);

        const auto third = frontier.waitPop();
        ASSERT_TRUE(third.has_value());
        EXPECT_EQ(third->url.toString(), "https://a.example/2");

        frontier.complete(second->url.origin(), std::chrono::milliseconds{0});
        frontier.complete(third->url.origin(), std::chrono::milliseconds{0});
        EXPECT_TRUE(frontier.isFinished());
    }

    TEST(UrlFrontierTest, SupportsRequeueAndMultiThreadedCompletion)
    {
        UrlFrontierOptions options;
        options.defaultHostDelay = std::chrono::milliseconds{1};

        UrlFrontier frontier(options);
        ASSERT_TRUE(frontier.enqueue(Url::parse("https://seed.example/start"), 0));

        std::atomic<int> processed{0};
        std::atomic<bool> retriedOnce{false};
        std::vector<std::thread> workers;

        for (int i = 0; i < 4; ++i)
        {
            workers.emplace_back([&]()
            {
                while (auto task = frontier.waitPop())
                {
                    if (task->url.path() == "/start" && !retriedOnce.exchange(true))
                    {
                        CrawlTask retry = *task;
                        ++retry.attempt;
                        frontier.requeue(std::move(retry));
                        frontier.complete(task->url.origin());
                        continue;
                    }

                    if (task->depth == 0)
                    {
                        frontier.enqueueBatch(
                            {
                                Url::parse("https://h1.example/a"),
                                Url::parse("https://h2.example/b"),
                                Url::parse("https://h3.example/c")
                            },
                            1);
                    }

                    ++processed;
                    frontier.complete(task->url.origin());
                }
            });
        }

        for (auto &worker : workers)
        {
            worker.join();
        }

        EXPECT_TRUE(frontier.isFinished());
        EXPECT_EQ(processed.load(), 4);
        EXPECT_EQ(frontier.seenCount(), 4U);
    }

    TEST(UrlFrontierTest, StopWakesWaitingWorkersAndRejectsInvalidConfig)
    {
        UrlFrontierOptions bad;
        bad.maxConcurrentPerHost = 0;
        EXPECT_THROW((void)UrlFrontier(bad), errors::Error);

        UrlFrontier frontier;
        ASSERT_TRUE(frontier.enqueue(Url::parse("https://slow.example/1"), 0));
        auto inFlight = frontier.tryPop();
        ASSERT_TRUE(inFlight.has_value());

        std::atomic<bool> workerExited{false};
        std::thread waiter([&]()
        {
            EXPECT_FALSE(frontier.waitPop().has_value());
            workerExited = true;
        });

        std::this_thread::sleep_for(std::chrono::milliseconds{20});
        frontier.stop();
        waiter.join();

        EXPECT_TRUE(workerExited.load());
        EXPECT_TRUE(frontier.isStopped());
    }
} // namespace webscout::crawler
