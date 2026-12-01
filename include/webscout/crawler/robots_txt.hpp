#pragma once

#include "webscout/crawler/http_response.hpp"
#include "webscout/crawler/url.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::crawler
{
    struct RobotsRule
    {
        std::string pattern;
        bool allow{false};
    };

    struct RobotsParseOptions
    {
        std::size_t maxBytes{512U * 1024U};
        std::chrono::milliseconds maxCrawlDelay{std::chrono::seconds{30}};
        std::size_t maxSitemaps{64};
    };

    class RobotsPolicy
    {
    public:
        RobotsPolicy() = default;

        [[nodiscard]]
        static RobotsPolicy parse(
            std::string_view content,
            std::string_view userAgent,
            RobotsParseOptions options = {});

        [[nodiscard]]
        static RobotsPolicy allowAll() noexcept;

        [[nodiscard]]
        static RobotsPolicy disallowAll() noexcept;

        [[nodiscard]]
        bool isAllowed(const Url &url) const noexcept;

        [[nodiscard]]
        bool isAllowedPath(std::string_view pathAndQuery) const noexcept;

        [[nodiscard]]
        std::optional<std::chrono::milliseconds> crawlDelay() const noexcept
        {
            return crawlDelay_;
        }

        [[nodiscard]]
        const std::vector<std::string> &sitemaps() const noexcept
        {
            return sitemaps_;
        }

        [[nodiscard]]
        const std::vector<RobotsRule> &rules() const noexcept
        {
            return rules_;
        }

    private:
        bool defaultAllow_{true};
        std::vector<RobotsRule> rules_;
        std::optional<std::chrono::milliseconds> crawlDelay_;
        std::vector<std::string> sitemaps_;
    };

    struct RobotsCacheOptions
    {
        std::string userAgent{"WebScout/0.1.0"};
        std::size_t maxEntries{4096};
        std::chrono::seconds cacheTtl{std::chrono::hours{1}};
        std::chrono::seconds errorTtl{std::chrono::minutes{5}};
        std::size_t maxRobotsBytes{512U * 1024U};
        std::chrono::milliseconds maxCrawlDelay{std::chrono::seconds{30}};
        std::chrono::milliseconds requestTimeout{5000};
        std::chrono::milliseconds connectTimeout{3000};
        long maxRedirects{5};
    };

    class RobotsCache
    {
    public:
        using Fetcher = std::function<HttpResponse(const Url &robotsUrl)>;

        explicit RobotsCache(RobotsCacheOptions options = {});
        RobotsCache(RobotsCacheOptions options, Fetcher fetcher);
        ~RobotsCache();

        RobotsCache(const RobotsCache &) = delete;
        RobotsCache &operator=(const RobotsCache &) = delete;
        RobotsCache(RobotsCache &&) noexcept;
        RobotsCache &operator=(RobotsCache &&) noexcept;

        [[nodiscard]]
        RobotsPolicy getPolicy(const Url &url);

        [[nodiscard]]
        bool isAllowed(const Url &url);

        [[nodiscard]]
        std::size_t size() const noexcept;

        void clear() noexcept;

    private:
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };
} // namespace webscout::crawler
