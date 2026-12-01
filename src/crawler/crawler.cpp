#include "webscout/crawler/crawler.hpp"

#include "webscout/crawler/http_client.hpp"
#include "webscout/crawler/url_frontier.hpp"
#include "webscout/errors/error.hpp"
#include "webscout/utils/logger.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace webscout::crawler
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;
        using webscout::storage::CrawledPage;
        using webscout::storage::CrawlStoreWriter;
        using webscout::utils::Logger;

        char toLowerAscii(unsigned char ch) noexcept
        {
            if (ch >= 'A' && ch <= 'Z')
            {
                return static_cast<char>(ch + ('a' - 'A'));
            }

            return static_cast<char>(ch);
        }

        std::string lowerAscii(std::string_view value)
        {
            std::string result;
            result.reserve(value.size());

            for (unsigned char ch : value)
            {
                result.push_back(toLowerAscii(ch));
            }

            return result;
        }

        bool equalLowerAscii(
            std::string_view left,
            std::string_view right) noexcept
        {
            if (left.size() != right.size())
            {
                return false;
            }

            for (std::size_t i = 0; i < left.size(); ++i)
            {
                if (toLowerAscii(static_cast<unsigned char>(left[i])) !=
                    toLowerAscii(static_cast<unsigned char>(right[i])))
                {
                    return false;
                }
            }

            return true;
        }

        std::string_view trimAscii(std::string_view value) noexcept
        {
            const auto first = value.find_first_not_of(" \t\r\n");

            if (first == std::string_view::npos)
            {
                return {};
            }

            value.remove_prefix(first);
            const auto last = value.find_last_not_of(" \t\r\n");
            return value.substr(0, last + 1);
        }

        bool hasRelToken(std::string_view rel, std::string_view target) noexcept
        {
            std::size_t pos = 0;

            while (pos < rel.size())
            {
                while (pos < rel.size() &&
                       std::isspace(static_cast<unsigned char>(rel[pos])) != 0)
                {
                    ++pos;
                }

                const std::size_t start = pos;

                while (pos < rel.size() &&
                       std::isspace(static_cast<unsigned char>(rel[pos])) == 0)
                {
                    ++pos;
                }

                if (equalLowerAscii(rel.substr(start, pos - start), target))
                {
                    return true;
                }
            }

            return false;
        }

        std::string extractCharset(const HttpResponse &response)
        {
            const auto contentType = response.getHeader("content-type");

            if (!contentType.has_value())
            {
                return {};
            }

            std::size_t pos = 0;

            while (pos < contentType->size())
            {
                const std::size_t semi = contentType->find(';', pos);
                const std::string_view param = trimAscii(
                    semi == std::string_view::npos
                        ? contentType->substr(pos)
                        : contentType->substr(pos, semi - pos));

                pos = semi == std::string_view::npos
                    ? contentType->size()
                    : semi + 1;

                const std::size_t eq = param.find('=');

                if (eq == std::string_view::npos)
                {
                    continue;
                }

                const std::string_view key = trimAscii(param.substr(0, eq));

                if (!equalLowerAscii(key, "charset"))
                {
                    continue;
                }

                std::string_view val = trimAscii(param.substr(eq + 1));

                if (val.size() >= 2 &&
                    ((val.front() == '"' && val.back() == '"') ||
                     (val.front() == '\'' && val.back() == '\'')))
                {
                    val = val.substr(1, val.size() - 2);
                }

                if (val.size() <= 64 &&
                    val.find('\0') == std::string_view::npos)
                {
                    return std::string(val);
                }

                return {};
            }

            return {};
        }

        bool isRetryableErrorCode(ErrorCode code) noexcept
        {
            return code == ErrorCode::CRAWLER_REQUEST_TIMEOUT ||
                   code == ErrorCode::CRAWLER_CONNECTION_FAILED;
        }

        bool isRetryableStatus(long statusCode) noexcept
        {
            return statusCode == 429 ||
                   (statusCode >= 500 && statusCode < 600);
        }

        std::chrono::milliseconds computeBackoff(
            std::chrono::milliseconds baseDelay,
            std::uint32_t attempt,
            std::chrono::milliseconds maxDelay) noexcept
        {
            const std::uint32_t shift = std::min<std::uint32_t>(attempt, 10U);
            const auto multiplier =
                static_cast<std::chrono::milliseconds::rep>(1ULL << shift);
            const std::chrono::milliseconds raw = baseDelay * multiplier;
            return std::min(raw, maxDelay);
        }
    } // namespace

    CrawlerOptions CrawlerOptions::fromConfig(const config::Config &config)
    {
        std::string errorMessage;

        if (!config.validate(errorMessage))
        {
            throw Error(ErrorCode::CONFIGURATION_INVALID, errorMessage);
        }

        CrawlerOptions options;
        options.workerThreads = config.maxConcurrentRequests;
        options.maxPages = config.maxPages;
        options.requestTimeout =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                config.requestTimeout);
        options.connectTimeout =
            std::min(options.requestTimeout, std::chrono::milliseconds{5000});
        options.userAgent = config.userAgent;
        return options;
    }

    struct Crawler::Impl
    {
        CrawlerOptions options;
        Fetcher pageFetcher;
        RobotsCache::Fetcher robotsFetcher;
        std::optional<HttpClient> defaultHttpClient;
        HtmlParser parser;

        std::unordered_set<std::string> allowedHostsLower;

        std::mutex activeMutex;
        UrlFrontier *activeFrontier{nullptr};
        bool stopRequested{false};

        Impl(
            CrawlerOptions opts,
            Fetcher customPageFetcher,
            RobotsCache::Fetcher customRobotsFetcher)
            : options(std::move(opts)),
              pageFetcher(std::move(customPageFetcher)),
              robotsFetcher(std::move(customRobotsFetcher)),
              parser(options.parserOptions)
        {
            validateOptions();

            for (const auto &host : options.allowedHosts)
            {
                const std::string_view trimmed = trimAscii(host);

                if (trimmed.empty())
                {
                    throw Error(
                        ErrorCode::INVALID_ARGUMENT,
                        "Allowed host entries cannot be empty.");
                }

                allowedHostsLower.insert(lowerAscii(trimmed));
            }

            if (!pageFetcher)
            {
                HttpClientOptions clientOptions;
                clientOptions.requestTimeout = options.requestTimeout;
                clientOptions.connectTimeout = options.connectTimeout;
                clientOptions.maxResponseBytes = options.maxResponseBytes;
                clientOptions.maxResponseHeaderBytes =
                    options.maxResponseHeaderBytes;
                clientOptions.maxRedirects = options.maxRedirects;
                clientOptions.userAgent = options.userAgent;
                clientOptions.allowedContentTypes =
                    options.allowedContentTypes;

                defaultHttpClient.emplace(std::move(clientOptions));

                pageFetcher = [this](const Url &url) -> HttpResponse
                {
                    return defaultHttpClient->get(url);
                };
            }
        }

        void validateOptions() const
        {
            if (options.workerThreads == 0 ||
                options.maxPages == 0 ||
                options.userAgent.empty() ||
                options.requestTimeout.count() <= 0 ||
                options.connectTimeout.count() <= 0 ||
                options.connectTimeout > options.requestTimeout ||
                options.retryBaseDelay.count() < 0 ||
                options.defaultHostDelay.count() < 0 ||
                options.maxHostDelay.count() < 0 ||
                options.defaultHostDelay > options.maxHostDelay ||
                options.maxUrlsPerHost == 0 ||
                options.maxConcurrentPerHost == 0)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Invalid crawler configuration.");
            }
        }

        bool isHostAllowed(const Url &url) const
        {
            if (allowedHostsLower.empty())
            {
                return true;
            }

            return allowedHostsLower.contains(std::string(url.host()));
        }

        struct AtomicStats
        {
            std::atomic<std::size_t> pagesFetched{0};
            std::atomic<std::size_t> pagesFailed{0};
            std::atomic<std::size_t> pagesSkippedRobots{0};
            std::atomic<std::size_t> pagesSkippedNoIndex{0};
            std::atomic<std::size_t> pagesSkippedDuplicateCanonical{0};
            std::atomic<std::size_t> pagesRetried{0};
            std::atomic<std::size_t> linksDiscovered{0};
            std::atomic<std::size_t> linksEnqueued{0};

            bool tryClaimPageSlot(std::size_t maxPages) noexcept
            {
                std::size_t current =
                    pagesFetched.load(std::memory_order_relaxed);

                while (current < maxPages)
                {
                    if (pagesFetched.compare_exchange_weak(
                            current,
                            current + 1,
                            std::memory_order_acq_rel,
                            std::memory_order_relaxed))
                    {
                        return true;
                    }
                }

                return false;
            }

            CrawlStats snapshot() const noexcept
            {
                return CrawlStats{
                    pagesFetched.load(std::memory_order_relaxed),
                    pagesFailed.load(std::memory_order_relaxed),
                    pagesSkippedRobots.load(std::memory_order_relaxed),
                    pagesSkippedNoIndex.load(std::memory_order_relaxed),
                    pagesSkippedDuplicateCanonical.load(
                        std::memory_order_relaxed),
                    pagesRetried.load(std::memory_order_relaxed),
                    linksDiscovered.load(std::memory_order_relaxed),
                    linksEnqueued.load(std::memory_order_relaxed)
                };
            }
        };

        CrawlStats runCrawl(
            const std::vector<Url> &seedUrls,
            const PageSink &sink)
        {
            if (seedUrls.empty())
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Crawler requires at least one seed URL.");
            }

            if (!sink)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Crawler requires a valid page sink.");
            }

            UrlFrontierOptions frontierOptions;
            frontierOptions.maxDepth = options.maxDepth;
            frontierOptions.maxUrlsPerHost = options.maxUrlsPerHost;
            frontierOptions.maxConcurrentPerHost =
                options.maxConcurrentPerHost;
            frontierOptions.defaultHostDelay = options.defaultHostDelay;
            frontierOptions.maxHostDelay = options.maxHostDelay;

            UrlFrontier frontier(frontierOptions);
            std::unordered_set<std::string> seedOrigins;

            for (const auto &seed : seedUrls)
            {
                if (seed.empty() || !isHostAllowed(seed))
                {
                    continue;
                }

                seedOrigins.insert(std::string(seed.origin()));
                (void)frontier.enqueue(seed, 0);
            }

            if (frontier.queuedCount() == 0)
            {
                throw Error(
                    ErrorCode::CRAWLER_INVALID_URL,
                    "No valid seed URLs were accepted for crawling.");
            }

            RobotsCacheOptions robotsOptions;
            robotsOptions.userAgent = options.userAgent;
            robotsOptions.maxCrawlDelay = options.maxHostDelay;
            robotsOptions.requestTimeout = options.requestTimeout;
            robotsOptions.connectTimeout = options.connectTimeout;
            robotsOptions.maxRedirects = options.maxRedirects;

            RobotsCache robotsCache(robotsOptions, robotsFetcher);

            {
                std::lock_guard<std::mutex> lock(activeMutex);
                stopRequested = false;
                activeFrontier = &frontier;
            }

            struct ActiveGuard
            {
                Impl &self;

                ~ActiveGuard()
                {
                    std::lock_guard<std::mutex> lock(self.activeMutex);
                    self.activeFrontier = nullptr;
                }
            } activeGuard{*this};

            AtomicStats stats;
            std::mutex sinkMutex;
            std::exception_ptr sinkException;

            const std::size_t threadCount = std::min(
                options.workerThreads,
                std::max<std::size_t>(1, options.maxPages));

            auto workerFn = [&]()
            {
                while (auto task = frontier.waitPop())
                {
                    const std::string requestOrigin(task->url.origin());

                    if (stats.pagesFetched.load(std::memory_order_acquire) >=
                        options.maxPages)
                    {
                        frontier.complete(
                            requestOrigin, std::chrono::milliseconds{0});
                        frontier.stop();
                        break;
                    }

                    std::chrono::milliseconds hostDelay =
                        options.defaultHostDelay;

                    if (options.respectRobotsTxt)
                    {
                        const RobotsPolicy policy =
                            robotsCache.getPolicy(task->url);

                        if (const auto crawlDelay = policy.crawlDelay())
                        {
                            hostDelay = std::max(hostDelay, *crawlDelay);
                        }

                        if (!policy.isAllowed(task->url))
                        {
                            stats.pagesSkippedRobots.fetch_add(
                                1, std::memory_order_relaxed);
                            frontier.complete(requestOrigin, hostDelay);
                            continue;
                        }
                    }

                    HttpResponse response;
                    bool fetchSucceeded = false;
                    bool retryableFailure = false;

                    try
                    {
                        response = pageFetcher(task->url);
                        fetchSucceeded = true;
                    }
                    catch (const Error &error)
                    {
                        retryableFailure = isRetryableErrorCode(error.code());
                        Logger::warning(
                            "Crawl fetch failed for " +
                            task->url.toString() + ": " + error.toString());
                    }
                    catch (const std::exception &ex)
                    {
                        Logger::warning(
                            "Crawl fetch exception for " +
                            task->url.toString() + ": " + ex.what());
                    }

                    if (!fetchSucceeded)
                    {
                        if (retryableFailure &&
                            task->attempt < options.maxRetries)
                        {
                            CrawlTask retryTask = *task;
                            ++retryTask.attempt;
                            const auto backoff = computeBackoff(
                                options.retryBaseDelay,
                                task->attempt,
                                options.maxHostDelay);

                            if (frontier.requeue(std::move(retryTask)))
                            {
                                stats.pagesRetried.fetch_add(
                                    1, std::memory_order_relaxed);
                                frontier.complete(
                                    requestOrigin,
                                    std::max(hostDelay, backoff));
                                continue;
                            }
                        }

                        stats.pagesFailed.fetch_add(
                            1, std::memory_order_relaxed);
                        frontier.complete(requestOrigin, hostDelay);
                        continue;
                    }

                    if (isRetryableStatus(response.statusCode) &&
                        task->attempt < options.maxRetries)
                    {
                        CrawlTask retryTask = *task;
                        ++retryTask.attempt;
                        const auto backoff = computeBackoff(
                            options.retryBaseDelay,
                            task->attempt,
                            options.maxHostDelay);

                        if (frontier.requeue(std::move(retryTask)))
                        {
                            stats.pagesRetried.fetch_add(
                                1, std::memory_order_relaxed);
                            frontier.complete(
                                requestOrigin,
                                std::max(hostDelay, backoff));
                            continue;
                        }
                    }

                    if (response.statusCode < 200 || response.statusCode >= 300)
                    {
                        stats.pagesFailed.fetch_add(
                            1, std::memory_order_relaxed);
                        frontier.complete(requestOrigin, hostDelay);
                        continue;
                    }

                    Url finalUrl = task->url;

                    if (!response.effectiveUrl.empty())
                    {
                        if (const auto parsedEffective =
                                Url::tryParse(response.effectiveUrl))
                        {
                            if (*parsedEffective != task->url)
                            {
                                if ((options.sameOriginOnly &&
                                     !seedOrigins.contains(std::string(
                                         parsedEffective->origin()))) ||
                                    !isHostAllowed(*parsedEffective))
                                {
                                    frontier.complete(requestOrigin, hostDelay);
                                    continue;
                                }

                                if (!frontier.markSeen(*parsedEffective))
                                {
                                    stats.pagesSkippedDuplicateCanonical
                                        .fetch_add(1, std::memory_order_relaxed);
                                    frontier.complete(requestOrigin, hostDelay);
                                    continue;
                                }

                                if (options.respectRobotsTxt &&
                                    parsedEffective->origin() !=
                                        task->url.origin() &&
                                    !robotsCache.isAllowed(*parsedEffective))
                                {
                                    stats.pagesSkippedRobots.fetch_add(
                                        1, std::memory_order_relaxed);
                                    frontier.complete(requestOrigin, hostDelay);
                                    continue;
                                }

                                finalUrl = *parsedEffective;
                            }
                        }
                    }

                    ParsedDocument parsed;

                    try
                    {
                        const std::string charset = extractCharset(response);
                        parsed = parser.parse(
                            response.body,
                            finalUrl.toString(),
                            charset);
                    }
                    catch (const Error &error)
                    {
                        Logger::warning(
                            "HTML parse failed for " +
                            finalUrl.toString() + ": " + error.toString());
                        stats.pagesFailed.fetch_add(
                            1, std::memory_order_relaxed);
                        frontier.complete(requestOrigin, hostDelay);
                        continue;
                    }

                    bool duplicateCanonical = false;

                    if (!parsed.canonicalUrl.empty())
                    {
                        if (const auto canonUrl =
                                Url::tryParse(parsed.canonicalUrl))
                        {
                            if (canonUrl->origin() == finalUrl.origin() &&
                                *canonUrl != finalUrl &&
                                !frontier.markSeen(*canonUrl))
                            {
                                duplicateCanonical = true;
                            }
                        }
                    }

                    if (duplicateCanonical)
                    {
                        stats.pagesSkippedDuplicateCanonical.fetch_add(
                            1, std::memory_order_relaxed);
                        frontier.complete(requestOrigin, hostDelay);
                        continue;
                    }

                    std::vector<std::string> outLinkStrings;
                    outLinkStrings.reserve(parsed.links.size());

                    if (!parsed.noFollow)
                    {
                        std::vector<Url> nextUrls;
                        nextUrls.reserve(parsed.links.size());

                        for (const auto &link : parsed.links)
                        {
                            if (hasRelToken(link.rel, "nofollow"))
                            {
                                continue;
                            }

                            outLinkStrings.push_back(link.url);

                            if (task->depth >= options.maxDepth)
                            {
                                continue;
                            }

                            if (const auto nextUrl = Url::tryParse(link.url))
                            {
                                if (options.sameOriginOnly &&
                                    !seedOrigins.contains(
                                        std::string(nextUrl->origin())))
                                {
                                    continue;
                                }

                                if (!isHostAllowed(*nextUrl))
                                {
                                    continue;
                                }

                                nextUrls.push_back(*nextUrl);
                            }
                        }

                        stats.linksDiscovered.fetch_add(
                            outLinkStrings.size(), std::memory_order_relaxed);

                        if (!nextUrls.empty())
                        {
                            const std::size_t added = frontier.enqueueBatch(
                                std::move(nextUrls), task->depth + 1);
                            stats.linksEnqueued.fetch_add(
                                added, std::memory_order_relaxed);
                        }
                    }

                    if (parsed.noIndex)
                    {
                        stats.pagesSkippedNoIndex.fetch_add(
                            1, std::memory_order_relaxed);
                        frontier.complete(requestOrigin, hostDelay);
                        continue;
                    }

                    if (!stats.tryClaimPageSlot(options.maxPages))
                    {
                        frontier.complete(
                            requestOrigin, std::chrono::milliseconds{0});
                        frontier.stop();
                        break;
                    }

                    CrawledPage page;
                    page.urlHash = finalUrl.hash();
                    page.statusCode =
                        static_cast<std::uint16_t>(response.statusCode);
                    page.fetchedAtEpochSeconds =
                        std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
                    page.url = finalUrl.toString();
                    page.canonicalUrl = std::move(parsed.canonicalUrl);
                    page.title = std::move(parsed.title);
                    page.description = std::move(parsed.description);
                    page.language = std::move(parsed.language);
                    page.text = std::move(parsed.text);
                    page.outLinks = std::move(outLinkStrings);

                    {
                        std::lock_guard<std::mutex> lock(sinkMutex);

                        if (!sinkException)
                        {
                            try
                            {
                                sink(page);
                            }
                            catch (...)
                            {
                                sinkException = std::current_exception();
                                frontier.stop();
                            }
                        }
                    }

                    if (stats.pagesFetched.load(std::memory_order_acquire) >=
                        options.maxPages)
                    {
                        frontier.stop();
                    }

                    frontier.complete(requestOrigin, hostDelay);
                }
            };

            std::vector<std::thread> workers;
            workers.reserve(threadCount);

            for (std::size_t i = 0; i < threadCount; ++i)
            {
                workers.emplace_back(workerFn);
            }

            for (auto &worker : workers)
            {
                worker.join();
            }

            if (sinkException)
            {
                std::rethrow_exception(sinkException);
            }

            return stats.snapshot();
        }
    };

    Crawler::Crawler(CrawlerOptions options)
        : impl_(std::make_unique<Impl>(
              std::move(options), Fetcher{}, RobotsCache::Fetcher{}))
    {
    }

    Crawler::Crawler(
        CrawlerOptions options,
        Fetcher pageFetcher,
        RobotsCache::Fetcher robotsFetcher)
        : impl_(std::make_unique<Impl>(
              std::move(options),
              std::move(pageFetcher),
              std::move(robotsFetcher)))
    {
    }

    Crawler::~Crawler() = default;
    Crawler::Crawler(Crawler &&) noexcept = default;
    Crawler &Crawler::operator=(Crawler &&) noexcept = default;

    CrawlStats Crawler::crawl(
        const std::vector<Url> &seedUrls,
        const PageSink &sink)
    {
        return impl_->runCrawl(seedUrls, sink);
    }

    CrawlStats Crawler::crawlToStore(
        const std::vector<Url> &seedUrls,
        const std::filesystem::path &storePath)
    {
        CrawlStoreWriter writer(storePath);

        const CrawlStats stats = crawl(
            seedUrls,
            [&writer](const CrawledPage &page)
            {
                writer.write(page);
            });

        writer.close();
        return stats;
    }

    void Crawler::stop() noexcept
    {
        if (!impl_)
        {
            return;
        }

        std::lock_guard<std::mutex> lock(impl_->activeMutex);
        impl_->stopRequested = true;

        if (impl_->activeFrontier != nullptr)
        {
            impl_->activeFrontier->stop();
        }
    }
} // namespace webscout::crawler
