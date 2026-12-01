#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::crawler
{
    struct ParsedLink
    {
        std::string url;
        std::string text;
        std::string rel;
    };

    struct ParsedDocument
    {
        std::string title;
        std::string text;
        std::string description;
        std::string canonicalUrl;
        std::string language;
        bool noIndex{false};
        bool noFollow{false};
        std::vector<ParsedLink> links;
    };

    struct HtmlParserOptions
    {
        std::size_t maxInputBytes{10U * 1024U * 1024U};
        std::size_t maxTextBytes{5U * 1024U * 1024U};
        std::size_t maxLinks{10000};
        std::size_t maxLinkUrlBytes{8192};
        std::size_t maxLinkTextBytes{4096};
        std::size_t maxMetadataTextBytes{16U * 1024U};
    };

    class HtmlParser
    {
    public:
        explicit HtmlParser(HtmlParserOptions options = {});

        [[nodiscard]]
        ParsedDocument parse(
            std::string_view html,
            std::string_view sourceUrl,
            std::string_view encoding = {}) const;

    private:
        HtmlParserOptions options_;
    };
} // namespace webscout::crawler
