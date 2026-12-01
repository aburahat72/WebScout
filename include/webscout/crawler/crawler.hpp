#pragma once

#include "webscout/config/config.hpp"
#include "webscout/crawler/html_parser.hpp"
#include "webscout/crawler/http_response.hpp"
#include "webscout/crawler/robots_txt.hpp"
#include "webscout/crawler/url.hpp"
#include "webscout/storage/crawl_store.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace webscout::crawler
{
    struct CrawlerOptions
    {
        std::size_t workerThreads{4};
        std::size_t maxPages{100};
        std::size_t maxDepth{5};
        std::size_t maxRetries{2};
        std::chrono::milliseconds retryBaseDelay{250};

        std::chrono::milliseconds requestTimeout{10000};
        std::chrono::milliseconds connectTimeout{5000};
        std::size_t maxResponseBytes{5U * 1024U * 1024U};
        std::size_t maxResponseHeaderBytes{64U * 1024U};
        long maxRedirects{5};
        std::string userAgent{"WebScout/0.1.0"};
        std::vector<std::string> allowedContentTypes{
            "text/html",
            "application/xhtml+xml"
        };

        bool respectRobotsTxt{true};
        bool sameOriginOnly{false};
        std::vector<std::string> allowedHosts{};

        std::chrono::milliseconds defaultHostDelay{200};
        std::chrono::milliseconds maxHostDelay{30000};
        std::size_t maxUrlsPerHost{10000};
        std::size_t maxConcurrentPerHost{1};

        HtmlParserOptions parserOptions{};

        [[nodiscard]]
        static CrawlerOptions fromConfig(const config::Config &config);
    };

    struct CrawlStats
    {
        std::size_t pagesFetched{0};
        std::size_t pagesFailed{0};
        std::size_t pagesSkippedRobots{0};
        std::size_t pagesSkippedNoIndex{0};
        std::size_t pagesSkippedDuplicateCanonical{0};
        std::size_t pagesRetried{0};
        std::size_t linksDiscovered{0};
        std::size_t linksEnqueued{0};
    };

    class Crawler
    {
    public:
        using Fetcher = std::function<HttpResponse(const Url &url)>;
        using PageSink = std::function<void(const storage::CrawledPage &page)>;

        explicit Crawler(CrawlerOptions options = {});
        Crawler(
            CrawlerOptions options,
            Fetcher pageFetcher,
            RobotsCache::Fetcher robotsFetcher = {});
        ~Crawler();

        Crawler(const Crawler &) = delete;
        Crawler &operator=(const Crawler &) = delete;
        Crawler(Crawler &&) noexcept;
        Crawler &operator=(Crawler &&) noexcept;

        [[nodiscard]]
        CrawlStats crawl(
            const std::vector<Url> &seedUrls,
            const PageSink &sink);

        [[nodiscard]]
        CrawlStats crawlToStore(
            const std::vector<Url> &seedUrls,
            const std::filesystem::path &storePath);

        void stop() noexcept;

    private:
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };
} // namespace webscout::crawler
