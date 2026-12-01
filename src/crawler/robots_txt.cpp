#include "webscout/crawler/robots_txt.hpp"

#include "webscout/crawler/http_client.hpp"
#include "webscout/errors/error.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <future>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace webscout::crawler
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        constexpr std::string_view Utf8Bom = "\xEF\xBB\xBF";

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

        // RFC 9309 extracts the product token from User-Agent (e.g. "WebScout/0.1.0" -> "webscout").
        std::string extractProductToken(std::string_view userAgent)
        {
            const std::string_view trimmed = trimAscii(userAgent);
            const std::size_t end = trimmed.find_first_of("/ \t");
            const std::string_view token =
                end == std::string_view::npos
                    ? trimmed
                    : trimmed.substr(0, end);

            return lowerAscii(token);
        }

        // Iterative RFC 9309 pattern matcher supporting '*' and trailing '$'.
        // Runs in O(pattern * pathAndQuery) worst-case without recursion.
        bool matchesRobotsRule(
            std::string_view pattern,
            std::string_view pathAndQuery) noexcept
        {
            if (pattern.empty())
            {
                return false;
            }

            bool anchorEnd = false;

            if (pattern.back() == '$')
            {
                anchorEnd = true;
                pattern.remove_suffix(1);
            }

            std::size_t p = 0;
            std::size_t t = 0;
            std::size_t starP = std::string_view::npos;
            std::size_t starT = 0;

            while (t < pathAndQuery.size())
            {
                if (!anchorEnd && p == pattern.size())
                {
                    return true;
                }

                if (p < pattern.size() && pattern[p] == '*')
                {
                    starP = p++;
                    starT = t;
                }
                else if (p < pattern.size() && pattern[p] == pathAndQuery[t])
                {
                    ++p;
                    ++t;
                }
                else if (starP != std::string_view::npos)
                {
                    p = starP + 1;
                    t = ++starT;
                }
                else
                {
                    return false;
                }
            }

            while (p < pattern.size() && pattern[p] == '*')
            {
                ++p;
            }

            return p == pattern.size();
        }

        std::optional<std::chrono::milliseconds> parseCrawlDelay(
            std::string_view value,
            std::chrono::milliseconds maxDelay) noexcept
        {
            const std::string_view trimmed = trimAscii(value);

            if (trimmed.empty())
            {
                return std::nullopt;
            }

            double seconds = 0.0;
            const auto [ptr, ec] = std::from_chars(
                trimmed.data(),
                trimmed.data() + trimmed.size(),
                seconds);

            if (ec != std::errc{} ||
                ptr != trimmed.data() + trimmed.size() ||
                !std::isfinite(seconds) ||
                seconds < 0.0)
            {
                return std::nullopt;
            }

            const double maxSeconds =
                static_cast<double>(maxDelay.count()) / 1000.0;

            if (seconds > maxSeconds)
            {
                return maxDelay;
            }

            const auto millis = static_cast<long long>(
                std::llround(seconds * 1000.0));

            return std::chrono::milliseconds{std::max(0LL, millis)};
        }

        struct Group
        {
            std::vector<std::string> userAgents;
            std::vector<RobotsRule> rules;
            std::optional<std::chrono::milliseconds> crawlDelay;
            bool hasRules{false};
        };

        std::size_t userAgentMatchLength(
            std::string_view pattern,
            std::string_view productToken) noexcept
        {
            const std::string_view trimmed = trimAscii(pattern);

            if (trimmed.empty())
            {
                return 0;
            }

            if (trimmed == "*")
            {
                return 1;
            }

            // RFC 9309: user-agent tokens match case-insensitively by prefix/exact token.
            const std::string lowerPattern = lowerAscii(trimmed);

            if (productToken == lowerPattern ||
                productToken.starts_with(lowerPattern))
            {
                return lowerPattern.size() + 1;
            }

            return 0;
        }

        bool isPlainTextOrMissingContentType(const HttpResponse &response) noexcept
        {
            const auto ct = response.getHeader("content-type");

            if (!ct.has_value())
            {
                return true;
            }

            const std::size_t semi = ct->find(';');
            const std::string_view mediaType = trimAscii(
                semi == std::string_view::npos ? *ct : ct->substr(0, semi));

            return mediaType.empty() ||
                   equalLowerAscii(mediaType, "text/plain");
        }
    } // namespace

    RobotsPolicy RobotsPolicy::allowAll() noexcept
    {
        RobotsPolicy policy;
        policy.defaultAllow_ = true;
        return policy;
    }

    RobotsPolicy RobotsPolicy::disallowAll() noexcept
    {
        RobotsPolicy policy;
        policy.defaultAllow_ = false;
        return policy;
    }

    RobotsPolicy RobotsPolicy::parse(
        std::string_view content,
        std::string_view userAgent,
        RobotsParseOptions options)
    {
        if (options.maxBytes == 0)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "robots.txt byte limit must be greater than zero");
        }

        if (content.size() > options.maxBytes)
        {
            content = content.substr(0, options.maxBytes);
        }

        if (content.starts_with(Utf8Bom))
        {
            content.remove_prefix(Utf8Bom.size());
        }

        const std::string productToken = extractProductToken(userAgent);

        std::vector<Group> groups;
        std::vector<std::string> sitemaps;

        std::size_t pos = 0;

        while (pos < content.size())
        {
            const std::size_t lineEnd = content.find('\n', pos);
            std::string_view line =
                lineEnd == std::string_view::npos
                    ? content.substr(pos)
                    : content.substr(pos, lineEnd - pos);

            pos = lineEnd == std::string_view::npos
                ? content.size()
                : lineEnd + 1;

            const std::size_t commentPos = line.find('#');
            if (commentPos != std::string_view::npos)
            {
                line = line.substr(0, commentPos);
            }

            line = trimAscii(line);

            if (line.empty())
            {
                continue;
            }

            const std::size_t colon = line.find(':');
            if (colon == std::string_view::npos)
            {
                continue;
            }

            const std::string_view field = trimAscii(line.substr(0, colon));
            const std::string_view value = trimAscii(line.substr(colon + 1));

            if (equalLowerAscii(field, "user-agent"))
            {
                if (value.empty())
                {
                    continue;
                }

                if (groups.empty() || groups.back().hasRules)
                {
                    groups.emplace_back();
                }

                groups.back().userAgents.emplace_back(value);
            }
            else if (equalLowerAscii(field, "sitemap"))
            {
                if (sitemaps.size() < options.maxSitemaps && !value.empty())
                {
                    if (const auto parsed = Url::tryParse(value))
                    {
                        sitemaps.push_back(parsed->toString());
                    }
                }
            }
            else if (equalLowerAscii(field, "allow"))
            {
                if (groups.empty())
                {
                    continue;
                }

                groups.back().hasRules = true;

                if (!value.empty() && value.front() == '/')
                {
                    groups.back().rules.push_back({std::string(value), true});
                }
            }
            else if (equalLowerAscii(field, "disallow"))
            {
                if (groups.empty())
                {
                    continue;
                }

                groups.back().hasRules = true;

                // Empty Disallow means allow all per RFC 9309.
                if (!value.empty() && value.front() == '/')
                {
                    groups.back().rules.push_back({std::string(value), false});
                }
            }
            else if (equalLowerAscii(field, "crawl-delay"))
            {
                if (groups.empty())
                {
                    continue;
                }

                groups.back().hasRules = true;

                if (const auto delay = parseCrawlDelay(
                        value, options.maxCrawlDelay))
                {
                    groups.back().crawlDelay = delay;
                }
            }
        }

        RobotsPolicy policy;
        policy.defaultAllow_ = true;
        policy.sitemaps_ = std::move(sitemaps);

        std::size_t bestScore = 0;

        for (const auto &group : groups)
        {
            for (const auto &agent : group.userAgents)
            {
                bestScore = std::max(
                    bestScore,
                    userAgentMatchLength(agent, productToken));
            }
        }

        if (bestScore == 0)
        {
            return policy;
        }

        for (const auto &group : groups)
        {
            bool groupMatchesBest = false;

            for (const auto &agent : group.userAgents)
            {
                if (userAgentMatchLength(agent, productToken) == bestScore)
                {
                    groupMatchesBest = true;
                    break;
                }
            }

            if (!groupMatchesBest)
            {
                continue;
            }

            policy.rules_.insert(
                policy.rules_.end(),
                group.rules.begin(),
                group.rules.end());

            if (group.crawlDelay.has_value())
            {
                if (!policy.crawlDelay_.has_value() ||
                    *group.crawlDelay > *policy.crawlDelay_)
                {
                    policy.crawlDelay_ = group.crawlDelay;
                }
            }
        }

        return policy;
    }

    bool RobotsPolicy::isAllowed(const Url &url) const noexcept
    {
        if (url.empty())
        {
            return false;
        }

        return isAllowedPath(url.pathAndQuery());
    }

    bool RobotsPolicy::isAllowedPath(
        std::string_view pathAndQuery) const noexcept
    {
        if (!defaultAllow_)
        {
            return false;
        }

        if (rules_.empty())
        {
            return true;
        }

        std::size_t bestPatternLength = 0;
        bool bestAllow = true;
        bool matched = false;

        for (const auto &rule : rules_)
        {
            if (!matchesRobotsRule(rule.pattern, pathAndQuery))
            {
                continue;
            }

            const std::size_t len = rule.pattern.size();

            if (!matched ||
                len > bestPatternLength ||
                (len == bestPatternLength && rule.allow && !bestAllow))
            {
                matched = true;
                bestPatternLength = len;
                bestAllow = rule.allow;
            }
        }

        return matched ? bestAllow : true;
    }

    struct RobotsCache::Impl
    {
        struct CacheEntry
        {
            RobotsPolicy policy;
            std::chrono::steady_clock::time_point expiresAt;
            std::list<std::string>::iterator lruIt;
        };

        RobotsCacheOptions options;
        Fetcher fetcher;
        std::optional<HttpClient> defaultClient;

        mutable std::mutex mutex;
        std::list<std::string> lruOrder;
        std::unordered_map<std::string, CacheEntry> entries;
        std::unordered_map<std::string, std::shared_future<RobotsPolicy>> inFlight;

        Impl(RobotsCacheOptions opts, Fetcher customFetcher)
            : options(std::move(opts)),
              fetcher(std::move(customFetcher))
        {
            validateOptions();

            if (!fetcher)
            {
                HttpClientOptions clientOptions;
                clientOptions.userAgent = options.userAgent;
                clientOptions.maxResponseBytes = options.maxRobotsBytes;
                clientOptions.maxRedirects = options.maxRedirects;
                clientOptions.requestTimeout = options.requestTimeout;
                clientOptions.connectTimeout = options.connectTimeout;

                defaultClient.emplace(std::move(clientOptions));

                fetcher = [this](const Url &robotsUrl) -> HttpResponse
                {
                    return defaultClient->get(robotsUrl);
                };
            }
        }

        void validateOptions() const
        {
            if (options.userAgent.empty() ||
                options.maxEntries == 0 ||
                options.cacheTtl.count() <= 0 ||
                options.errorTtl.count() <= 0 ||
                options.maxRobotsBytes == 0 ||
                options.maxCrawlDelay.count() < 0)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Invalid robots cache configuration.");
            }
        }

        std::pair<RobotsPolicy, std::chrono::seconds> fetchPolicy(
            const std::string &origin) const
        {
            const Url robotsUrl = Url::parse(origin + "/robots.txt");

            try
            {
                const HttpResponse response = fetcher(robotsUrl);
                const long status = response.statusCode;

                if (status >= 200 && status < 300)
                {
                    if (!isPlainTextOrMissingContentType(response))
                    {
                        return {RobotsPolicy::allowAll(), options.cacheTtl};
                    }

                    RobotsParseOptions parseOpts;
                    parseOpts.maxBytes = options.maxRobotsBytes;
                    parseOpts.maxCrawlDelay = options.maxCrawlDelay;

                    return {
                        RobotsPolicy::parse(
                            response.body,
                            options.userAgent,
                            parseOpts),
                        options.cacheTtl
                    };
                }

                // RFC 9309: 429 and 5xx indicate temporary unavailability -> disallow temporarily.
                if (status == 429 || status >= 500 || status < 200)
                {
                    return {RobotsPolicy::disallowAll(), options.errorTtl};
                }

                // 3xx (beyond redirect limit) or 4xx -> allow all.
                return {RobotsPolicy::allowAll(), options.cacheTtl};
            }
            catch (...)
            {
                return {RobotsPolicy::disallowAll(), options.errorTtl};
            }
        }

        void storeEntry(
            const std::string &origin,
            const RobotsPolicy &policy,
            std::chrono::seconds ttl)
        {
            const auto expiresAt = std::chrono::steady_clock::now() + ttl;

            const auto it = entries.find(origin);

            if (it != entries.end())
            {
                it->second.policy = policy;
                it->second.expiresAt = expiresAt;
                lruOrder.splice(lruOrder.begin(), lruOrder, it->second.lruIt);
                return;
            }

            if (entries.size() >= options.maxEntries)
            {
                const std::string &evictKey = lruOrder.back();
                entries.erase(evictKey);
                lruOrder.pop_back();
            }

            lruOrder.push_front(origin);
            entries.emplace(
                origin,
                CacheEntry{policy, expiresAt, lruOrder.begin()});
        }

        RobotsPolicy getPolicy(const Url &url)
        {
            if (url.empty())
            {
                throw Error(
                    ErrorCode::CRAWLER_INVALID_URL,
                    "Cannot resolve robots policy for empty URL.");
            }

            const std::string originKey(url.origin());
            const auto now = std::chrono::steady_clock::now();

            std::shared_future<RobotsPolicy> future;
            std::promise<RobotsPolicy> promise;
            bool isLeader = false;

            {
                std::lock_guard<std::mutex> lock(mutex);

                const auto it = entries.find(originKey);

                if (it != entries.end())
                {
                    if (now < it->second.expiresAt)
                    {
                        lruOrder.splice(
                            lruOrder.begin(),
                            lruOrder,
                            it->second.lruIt);
                        return it->second.policy;
                    }

                    lruOrder.erase(it->second.lruIt);
                    entries.erase(it);
                }

                const auto flightIt = inFlight.find(originKey);

                if (flightIt != inFlight.end())
                {
                    future = flightIt->second;
                }
                else
                {
                    future = promise.get_future().share();
                    inFlight.emplace(originKey, future);
                    isLeader = true;
                }
            }

            if (!isLeader)
            {
                return future.get();
            }

            try
            {
                auto [policy, ttl] = fetchPolicy(originKey);

                {
                    std::lock_guard<std::mutex> lock(mutex);
                    storeEntry(originKey, policy, ttl);
                    inFlight.erase(originKey);
                }

                promise.set_value(policy);
                return policy;
            }
            catch (...)
            {
                std::lock_guard<std::mutex> lock(mutex);
                inFlight.erase(originKey);
                const RobotsPolicy fallback = RobotsPolicy::disallowAll();
                promise.set_value(fallback);
                return fallback;
            }
        }
    };

    RobotsCache::RobotsCache(RobotsCacheOptions options)
        : impl_(std::make_unique<Impl>(std::move(options), Fetcher{}))
    {
    }

    RobotsCache::RobotsCache(RobotsCacheOptions options, Fetcher fetcher)
        : impl_(std::make_unique<Impl>(std::move(options), std::move(fetcher)))
    {
    }

    RobotsCache::~RobotsCache() = default;
    RobotsCache::RobotsCache(RobotsCache &&) noexcept = default;
    RobotsCache &RobotsCache::operator=(RobotsCache &&) noexcept = default;

    RobotsPolicy RobotsCache::getPolicy(const Url &url)
    {
        return impl_->getPolicy(url);
    }

    bool RobotsCache::isAllowed(const Url &url)
    {
        return getPolicy(url).isAllowed(url);
    }

    std::size_t RobotsCache::size() const noexcept
    {
        if (!impl_)
        {
            return 0;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        return impl_->entries.size();
    }

    void RobotsCache::clear() noexcept
    {
        if (!impl_)
        {
            return;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->entries.clear();
        impl_->lruOrder.clear();
    }
} // namespace webscout::crawler
