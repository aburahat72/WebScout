#pragma once

#include "webscout/crawler/http_response.hpp"
#include "webscout/crawler/url.hpp"

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::crawler
{
    struct HttpClientOptions
    {
        std::chrono::milliseconds requestTimeout{10000};
        std::chrono::milliseconds connectTimeout{5000};

        std::size_t maxResponseBytes{5U * 1024U * 1024U};
        std::size_t maxResponseHeaderBytes{64U * 1024U};

        long maxRedirects{5};

        std::string userAgent{"WebScout/0.1.0"};

        // Optional MIME types (e.g. "text/html", "text/*"); empty allows all.
        std::vector<std::string> allowedContentTypes{};
    };

    class HttpClient
    {
    public:
        explicit HttpClient(HttpClientOptions options = {});

        [[nodiscard]]
        HttpResponse get(std::string_view url) const;

        [[nodiscard]]
        HttpResponse get(const Url &url) const;

    private:
        struct HandlePool;

        HttpClientOptions options_;
        std::shared_ptr<HandlePool> handlePool_;
    };
} // namespace webscout::crawler
