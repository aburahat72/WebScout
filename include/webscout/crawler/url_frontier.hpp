#pragma once

#include "webscout/crawler/url.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace webscout::crawler
{
    struct CrawlTask
    {
        Url url;
        std::size_t depth{0};
        std::uint32_t attempt{0};
    };

    struct UrlFrontierOptions
    {
        std::size_t maxQueuedUrls{100000};
        std::size_t maxSeenUrls{1000000};
        std::size_t maxDepth{10};
        std::size_t maxUrlsPerHost{10000};
        std::size_t maxConcurrentPerHost{1};

        std::chrono::milliseconds defaultHostDelay{200};
        std::chrono::milliseconds maxHostDelay{30000};
    };

    class UrlFrontier
    {
    public:
        explicit UrlFrontier(UrlFrontierOptions options = {});
        ~UrlFrontier();

        UrlFrontier(const UrlFrontier &) = delete;
        UrlFrontier &operator=(const UrlFrontier &) = delete;
        UrlFrontier(UrlFrontier &&) noexcept;
        UrlFrontier &operator=(UrlFrontier &&) noexcept;

        // Enqueues a canonical URL if unseen and within depth/capacity bounds.
        bool enqueue(
            Url url,
            std::size_t depth = 0,
            std::uint32_t attempt = 0);

        // Enqueues a batch of URLs under a single lock acquisition.
        std::size_t enqueueBatch(
            std::vector<Url> urls,
            std::size_t depth = 0);

        // Re-queues an existing task (e.g., for retry) without resetting seen state.
        bool requeue(CrawlTask task);

        // Marks a URL as already seen (e.g., redirect target or canonical URL).
        bool markSeen(const Url &url);

        [[nodiscard]]
        bool hasSeen(const Url &url) const;

        // Non-blocking pop respecting per-host concurrency and politeness delays.
        // If no host is currently ready, optionally populates waitHint with the
        // duration until the earliest host cooldown expires.
        [[nodiscard]]
        std::optional<CrawlTask> tryPop(
            std::chrono::milliseconds *waitHint = nullptr);

        // Blocks until a task is ready, the frontier is finished (queued == 0 and
        // inFlight == 0), or stop() is called.
        [[nodiscard]]
        std::optional<CrawlTask> waitPop();

        // Marks an in-flight task for origin as completed and schedules the
        // host's next politeness window.
        void complete(
            std::string_view origin,
            std::optional<std::chrono::milliseconds> delayOverride =
                std::nullopt);

        void stop() noexcept;

        [[nodiscard]] bool isStopped() const noexcept;
        [[nodiscard]] bool isFinished() const noexcept;
        [[nodiscard]] std::size_t queuedCount() const noexcept;
        [[nodiscard]] std::size_t inFlightCount() const noexcept;
        [[nodiscard]] std::size_t seenCount() const noexcept;

    private:
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };
} // namespace webscout::crawler
