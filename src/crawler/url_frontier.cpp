#include "webscout/crawler/url_frontier.hpp"

#include "webscout/errors/error.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace webscout::crawler
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using TimePoint = Clock::time_point;
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;
    } // namespace

    struct UrlFrontier::Impl
    {
        struct HostState
        {
            std::deque<CrawlTask> queue;
            TimePoint nextReadyAt{TimePoint::min()};
            std::size_t inFlight{0};
            std::size_t totalEnqueued{0};
            std::uint64_t generation{0};
        };

        struct HeapEntry
        {
            TimePoint readyAt;
            std::uint64_t generation;
            std::string origin;

            bool operator>(const HeapEntry &other) const noexcept
            {
                if (readyAt != other.readyAt)
                {
                    return readyAt > other.readyAt;
                }

                return generation > other.generation;
            }
        };

        UrlFrontierOptions options;

        mutable std::mutex mutex;
        std::condition_variable cv;

        std::unordered_set<Url> seen;
        std::unordered_map<std::string, HostState> hosts;
        std::priority_queue<
            HeapEntry,
            std::vector<HeapEntry>,
            std::greater<HeapEntry>> scheduleHeap;

        std::size_t queuedCount{0};
        std::size_t inFlightCount{0};
        bool stopped{false};

        explicit Impl(UrlFrontierOptions opts)
            : options(std::move(opts))
        {
            if (options.maxQueuedUrls == 0 ||
                options.maxSeenUrls == 0 ||
                options.maxUrlsPerHost == 0 ||
                options.maxConcurrentPerHost == 0 ||
                options.defaultHostDelay.count() < 0 ||
                options.maxHostDelay.count() < 0 ||
                options.defaultHostDelay > options.maxHostDelay)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Invalid URL frontier configuration.");
            }
        }

        void scheduleHostLocked(
            const std::string &origin,
            HostState &host)
        {
            if (host.queue.empty() ||
                host.inFlight >= options.maxConcurrentPerHost)
            {
                return;
            }

            ++host.generation;
            scheduleHeap.push(HeapEntry{
                host.nextReadyAt,
                host.generation,
                origin
            });
        }

        bool enqueueLocked(
            Url &&url,
            std::size_t depth,
            std::uint32_t attempt,
            bool checkSeen)
        {
            if (stopped || url.empty() || depth > options.maxDepth)
            {
                return false;
            }

            if (queuedCount >= options.maxQueuedUrls)
            {
                return false;
            }

            if (checkSeen)
            {
                if (seen.size() >= options.maxSeenUrls ||
                    seen.contains(url))
                {
                    return false;
                }
            }

            const std::string originKey(url.origin());
            HostState &host = hosts[originKey];

            if (checkSeen && host.totalEnqueued >= options.maxUrlsPerHost)
            {
                return false;
            }

            if (!checkSeen && host.queue.size() >= options.maxUrlsPerHost)
            {
                return false;
            }

            if (checkSeen)
            {
                seen.insert(url);
                ++host.totalEnqueued;
            }

            const bool wasEmpty = host.queue.empty();
            host.queue.push_back(CrawlTask{std::move(url), depth, attempt});
            ++queuedCount;

            if (wasEmpty)
            {
                scheduleHostLocked(originKey, host);
            }

            return true;
        }

        std::optional<CrawlTask> tryPopLocked(
            TimePoint now,
            TimePoint *earliestReadyAt)
        {
            while (!scheduleHeap.empty())
            {
                const HeapEntry &top = scheduleHeap.top();
                auto hostIt = hosts.find(top.origin);

                if (hostIt == hosts.end() ||
                    hostIt->second.generation != top.generation ||
                    hostIt->second.queue.empty() ||
                    hostIt->second.inFlight >= options.maxConcurrentPerHost)
                {
                    scheduleHeap.pop();
                    continue;
                }

                if (top.readyAt > now)
                {
                    if (earliestReadyAt != nullptr)
                    {
                        *earliestReadyAt = top.readyAt;
                    }

                    return std::nullopt;
                }

                const std::string origin = top.origin;
                scheduleHeap.pop();

                Impl::HostState &host = hostIt->second;
                CrawlTask task = std::move(host.queue.front());
                host.queue.pop_front();
                --queuedCount;

                ++host.inFlight;
                ++inFlightCount;

                // If host allows multiple concurrent requests, re-schedule remaining items.
                scheduleHostLocked(origin, host);

                return task;
            }

            return std::nullopt;
        }
    };

    UrlFrontier::UrlFrontier(UrlFrontierOptions options)
        : impl_(std::make_unique<Impl>(std::move(options)))
    {
    }

    UrlFrontier::~UrlFrontier() = default;
    UrlFrontier::UrlFrontier(UrlFrontier &&) noexcept = default;
    UrlFrontier &UrlFrontier::operator=(UrlFrontier &&) noexcept = default;

    bool UrlFrontier::enqueue(
        Url url,
        std::size_t depth,
        std::uint32_t attempt)
    {
        bool added = false;

        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            added = impl_->enqueueLocked(
                std::move(url), depth, attempt, true);
        }

        if (added)
        {
            impl_->cv.notify_one();
        }

        return added;
    }

    std::size_t UrlFrontier::enqueueBatch(
        std::vector<Url> urls,
        std::size_t depth)
    {
        std::size_t addedCount = 0;

        {
            std::lock_guard<std::mutex> lock(impl_->mutex);

            for (auto &url : urls)
            {
                if (impl_->enqueueLocked(std::move(url), depth, 0, true))
                {
                    ++addedCount;
                }
            }
        }

        if (addedCount > 0)
        {
            impl_->cv.notify_all();
        }

        return addedCount;
    }

    bool UrlFrontier::requeue(CrawlTask task)
    {
        bool added = false;

        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            added = impl_->enqueueLocked(
                std::move(task.url), task.depth, task.attempt, false);
        }

        if (added)
        {
            impl_->cv.notify_one();
        }

        return added;
    }

    bool UrlFrontier::markSeen(const Url &url)
    {
        if (url.empty())
        {
            return false;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);

        if (impl_->seen.size() >= impl_->options.maxSeenUrls)
        {
            return false;
        }

        return impl_->seen.insert(url).second;
    }

    bool UrlFrontier::hasSeen(const Url &url) const
    {
        if (url.empty())
        {
            return false;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->seen.contains(url);
    }

    std::optional<CrawlTask> UrlFrontier::tryPop(
        std::chrono::milliseconds *waitHint)
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);

        if (impl_->stopped)
        {
            return std::nullopt;
        }

        const TimePoint now = Clock::now();
        TimePoint earliestReadyAt = TimePoint::min();
        auto task = impl_->tryPopLocked(now, &earliestReadyAt);

        if (!task.has_value() &&
            waitHint != nullptr &&
            earliestReadyAt > now)
        {
            *waitHint = std::chrono::ceil<std::chrono::milliseconds>(
                earliestReadyAt - now);
        }

        return task;
    }

    std::optional<CrawlTask> UrlFrontier::waitPop()
    {
        std::unique_lock<std::mutex> lock(impl_->mutex);

        while (!impl_->stopped)
        {
            const TimePoint now = Clock::now();
            TimePoint earliestReadyAt = TimePoint::min();

            if (auto task = impl_->tryPopLocked(now, &earliestReadyAt))
            {
                return task;
            }

            if (impl_->queuedCount == 0 && impl_->inFlightCount == 0)
            {
                return std::nullopt;
            }

            if (earliestReadyAt > now)
            {
                impl_->cv.wait_until(lock, earliestReadyAt);
            }
            else
            {
                impl_->cv.wait(lock);
            }
        }

        return std::nullopt;
    }

    void UrlFrontier::complete(
        std::string_view origin,
        std::optional<std::chrono::milliseconds> delayOverride)
    {
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);

            const auto hostIt = impl_->hosts.find(std::string(origin));

            if (hostIt == impl_->hosts.end())
            {
                return;
            }

            Impl::HostState &host = hostIt->second;

            if (host.inFlight > 0)
            {
                --host.inFlight;
            }

            if (impl_->inFlightCount > 0)
            {
                --impl_->inFlightCount;
            }

            const std::chrono::milliseconds requestedDelay =
                delayOverride.value_or(impl_->options.defaultHostDelay);

            const std::chrono::milliseconds boundedDelay = std::clamp(
                requestedDelay,
                std::chrono::milliseconds{0},
                impl_->options.maxHostDelay);

            host.nextReadyAt = Clock::now() + boundedDelay;
            impl_->scheduleHostLocked(hostIt->first, host);
        }

        impl_->cv.notify_all();
    }

    void UrlFrontier::stop() noexcept
    {
        if (!impl_)
        {
            return;
        }

        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->stopped = true;
        }

        impl_->cv.notify_all();
    }

    bool UrlFrontier::isStopped() const noexcept
    {
        if (!impl_)
        {
            return true;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->stopped;
    }

    bool UrlFrontier::isFinished() const noexcept
    {
        if (!impl_)
        {
            return true;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->queuedCount == 0 && impl_->inFlightCount == 0;
    }

    std::size_t UrlFrontier::queuedCount() const noexcept
    {
        if (!impl_)
        {
            return 0;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->queuedCount;
    }

    std::size_t UrlFrontier::inFlightCount() const noexcept
    {
        if (!impl_)
        {
            return 0;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->inFlightCount;
    }

    std::size_t UrlFrontier::seenCount() const noexcept
    {
        if (!impl_)
        {
            return 0;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->seen.size();
    }
} // namespace webscout::crawler
