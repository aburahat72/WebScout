#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::crawler
{
    struct HttpHeader
    {
        std::string name;
        std::string value;
    };

    struct HttpResponse
    {
        long statusCode{0};
        std::vector<HttpHeader> headers;
        std::string body;
        std::string effectiveUrl;

        [[nodiscard]]
        std::optional<std::string_view>
        getHeader(std::string_view name) const noexcept;
    };
} // namespace webscout::crawler
