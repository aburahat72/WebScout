#include "webscout/crawler/html_parser.hpp"

#include "webscout/errors/error.hpp"

#include <libxml/HTMLparser.h>
#include <libxml/tree.h>
#include <libxml/uri.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace webscout::crawler
{
namespace
{
    using webscout::errors::Error;
    using webscout::errors::ErrorCode;

    constexpr std::string_view ReplacementCharacter = "\xEF\xBF\xBD";

    void ensureXmlParserInitialized()
    {
        static std::once_flag initialized;
        std::call_once(initialized, []()
        {
            xmlInitParser();
        });
    }

    struct XmlDocDeleter
    {
        void operator()(xmlDoc *value) const noexcept
        {
            if (value != nullptr)
            {
                xmlFreeDoc(value);
            }
        }
    };

    struct XmlCharDeleter
    {
        void operator()(xmlChar *value) const noexcept
        {
            if (value != nullptr)
            {
                xmlFree(value);
            }
        }
    };

    struct XmlUriDeleter
    {
        void operator()(xmlURI *value) const noexcept
        {
            if (value != nullptr)
            {
                xmlFreeURI(value);
            }
        }
    };

    using XmlDocument = std::unique_ptr<xmlDoc, XmlDocDeleter>;
    using XmlString = std::unique_ptr<xmlChar, XmlCharDeleter>;
    using XmlUri = std::unique_ptr<xmlURI, XmlUriDeleter>;

    std::string lower(std::string_view value)
    {
        std::string result(value);

        std::transform(
            result.begin(),
            result.end(),
            result.begin(),
            [](unsigned char ch)
            {
                return static_cast<char>(std::tolower(ch));
            });

        return result;
    }

    bool isSpace(unsigned char ch) noexcept
    {
        return ch == ' ' || ch == '\t' || ch == '\n' ||
               ch == '\r' || ch == '\f';
    }

    std::string property(xmlNode *node, const char *name)
    {
        XmlString value(xmlGetProp(node, BAD_CAST name));

        if (!value)
        {
            return {};
        }

        return reinterpret_cast<const char *>(value.get());
    }

    bool isElement(const xmlNode *node, std::string_view name) noexcept
    {
        return node != nullptr &&
               node->type == XML_ELEMENT_NODE &&
               node->name != nullptr &&
               name == reinterpret_cast<const char *>(node->name);
    }

    bool isSkippedElement(const xmlNode *node) noexcept
    {
        if (node == nullptr || node->type != XML_ELEMENT_NODE)
        {
            return false;
        }

        const std::string_view name(
            reinterpret_cast<const char *>(node->name));

        return name == "script" || name == "style" ||
               name == "noscript" || name == "template" ||
               name == "svg" || name == "canvas";
    }

    bool isBlockElement(const xmlNode *node) noexcept
    {
        if (node == nullptr || node->type != XML_ELEMENT_NODE)
        {
            return false;
        }

        const std::string_view name(
            reinterpret_cast<const char *>(node->name));

        return name == "address" || name == "article" ||
               name == "aside" || name == "blockquote" ||
               name == "br" || name == "dd" || name == "div" ||
               name == "dl" || name == "dt" || name == "fieldset" ||
               name == "figcaption" || name == "figure" ||
               name == "footer" || name == "form" ||
               name == "h1" || name == "h2" || name == "h3" ||
               name == "h4" || name == "h5" || name == "h6" ||
               name == "header" || name == "hr" ||
               name == "li" || name == "main" || name == "nav" ||
               name == "ol" || name == "p" || name == "pre" ||
               name == "section" || name == "table" ||
               name == "tr" || name == "td" || name == "th" ||
               name == "ul";
    }

    xmlNode *nextNode(xmlNode *node, xmlNode *root) noexcept
    {
        if (node->children != nullptr)
        {
            return node->children;
        }

        while (node != root && node->next == nullptr)
        {
            node = node->parent;
        }

        if (node == root)
        {
            return nullptr;
        }

        return node->next;
    }

    xmlNode *afterSubtree(xmlNode *node, xmlNode *root) noexcept
    {
        while (node != root && node->next == nullptr)
        {
            node = node->parent;
        }

        if (node == root)
        {
            return nullptr;
        }

        return node->next;
    }

    struct Utf8Result
    {
        std::size_t length{};
        bool valid{};
    };

    Utf8Result validateUtf8(
        std::string_view value,
        std::size_t position) noexcept
    {
        const auto byte = [&](std::size_t offset)
        {
            return static_cast<unsigned char>(value[position + offset]);
        };

        const unsigned char lead = byte(0);

        if (lead <= 0x7FU)
        {
            return {1, true};
        }

        if (lead >= 0xC2U && lead <= 0xDFU)
        {
            if (value.size() - position < 2)
            {
                return {1, false};
            }

            return {
                2,
                (byte(1) & 0xC0U) == 0x80U
            };
        }

        if (lead >= 0xE0U && lead <= 0xEFU)
        {
            if (value.size() - position < 3)
            {
                return {1, false};
            }

            const unsigned char second = byte(1);
            const unsigned char third = byte(2);

            const bool continuation =
                (third & 0xC0U) == 0x80U;

            bool validSecond = false;

            if (lead == 0xE0U)
            {
                validSecond = second >= 0xA0U && second <= 0xBFU;
            }
            else if (lead == 0xEDU)
            {
                validSecond = second >= 0x80U && second <= 0x9FU;
            }
            else
            {
                validSecond = (second & 0xC0U) == 0x80U;
            }

            return {3, validSecond && continuation};
        }

        if (lead >= 0xF0U && lead <= 0xF4U)
        {
            if (value.size() - position < 4)
            {
                return {1, false};
            }

            const unsigned char second = byte(1);

            const bool continuation =
                (byte(2) & 0xC0U) == 0x80U &&
                (byte(3) & 0xC0U) == 0x80U;

            bool validSecond = false;

            if (lead == 0xF0U)
            {
                validSecond = second >= 0x90U && second <= 0xBFU;
            }
            else if (lead == 0xF4U)
            {
                validSecond = second >= 0x80U && second <= 0x8FU;
            }
            else
            {
                validSecond = (second & 0xC0U) == 0x80U;
            }

            return {4, validSecond && continuation};
        }

        return {1, false};
    }

    bool appendNormalized(
        std::string &output,
        std::string_view value,
        std::size_t maximumBytes,
        bool &pendingSpace)
    {
        std::size_t position = 0;

        while (position < value.size())
        {
            const unsigned char ch =
                static_cast<unsigned char>(value[position]);

            if (ch == '\0')
            {
                ++position;
                continue;
            }

            if (ch < 0x80U && isSpace(ch))
            {
                pendingSpace = !output.empty();
                ++position;
                continue;
            }

            const Utf8Result decoded = validateUtf8(value, position);

            const std::string_view character =
                decoded.valid
                    ? value.substr(position, decoded.length)
                    : ReplacementCharacter;

            const std::size_t required =
                character.size() + (pendingSpace && !output.empty() ? 1U : 0U);

            if (required > maximumBytes - output.size())
            {
                return false;
            }

            if (pendingSpace && !output.empty())
            {
                output.push_back(' ');
            }

            pendingSpace = false;
            output.append(character);

            position += decoded.valid ? decoded.length : 1U;
        }

        return true;
    }

    void appendSeparator(bool &pendingSpace, const std::string &output)
    {
        if (!output.empty())
        {
            pendingSpace = true;
        }
    }

    std::string extractText(
        xmlNode *root,
        std::size_t maximumBytes)
    {
        std::string output;
        output.reserve(std::min(maximumBytes, std::size_t{65536}));

        if (root == nullptr || maximumBytes == 0)
        {
            return output;
        }

        struct TraversalEntry
        {
            xmlNode *node;
            bool exiting;
        };

        std::vector<TraversalEntry> stack;
        stack.push_back({root, false});

        bool pendingSpace = false;
        bool truncated = false;

        while (!stack.empty() && !truncated && output.size() < maximumBytes)
        {
            const TraversalEntry entry = stack.back();
            stack.pop_back();

            xmlNode *node = entry.node;

            if (entry.exiting)
            {
                if (isBlockElement(node))
                {
                    appendSeparator(pendingSpace, output);
                }

                continue;
            }

            if (isSkippedElement(node))
            {
                continue;
            }

            if (isBlockElement(node))
            {
                appendSeparator(pendingSpace, output);
                stack.push_back({node, true});
            }

            if (node->type == XML_TEXT_NODE ||
                node->type == XML_CDATA_SECTION_NODE)
            {
                if (node->content != nullptr)
                {
                    if (!appendNormalized(
                            output,
                            reinterpret_cast<const char *>(node->content),
                            maximumBytes,
                            pendingSpace))
                    {
                        truncated = true;
                        break;
                    }
                }
            }

            for (xmlNode *child = node->last;
                 child != nullptr;
                 child = child->prev)
            {
                stack.push_back({child, false});
            }
        }

        return output;
    }

    xmlNode *findElement(xmlNode *root, std::string_view name) noexcept
    {
        if (root == nullptr)
        {
            return nullptr;
        }

        for (xmlNode *node = root; node != nullptr; )
        {
            if (isSkippedElement(node))
            {
                node = afterSubtree(node, root);
                continue;
            }

            if (isElement(node, name))
            {
                return node;
            }

            node = nextNode(node, root);
        }

        return nullptr;
    }

    bool hasToken(
        std::string_view values,
        std::string_view token,
        bool splitCommas = false)
    {
        const auto isDelimiter = [splitCommas](unsigned char ch)
        {
            return isSpace(ch) || (splitCommas && ch == ',');
        };

        std::size_t position = 0;

        while (position < values.size())
        {
            while (position < values.size() &&
                   isDelimiter(static_cast<unsigned char>(values[position])))
            {
                ++position;
            }

            const std::size_t start = position;

            while (position < values.size() &&
                   !isDelimiter(static_cast<unsigned char>(values[position])))
            {
                ++position;
            }

            if (lower(values.substr(start, position - start)) == token)
            {
                return true;
            }
        }

        return false;
    }

    bool isHttpUrl(std::string_view url)
    {
        if (url.empty() ||
            url.find_first_of(" \t\r\n") != std::string_view::npos ||
            url.find('\0') != std::string_view::npos)
        {
            return false;
        }

        const std::string input(url);
        XmlUri parsed(xmlParseURI(input.c_str()));

        if (!parsed || parsed->scheme == nullptr ||
            parsed->server == nullptr || parsed->server[0] == '\0')
        {
            return false;
        }

        const std::string scheme = lower(parsed->scheme);

        if (scheme != "http" && scheme != "https")
        {
            return false;
        }

        if (parsed->port != 0 &&
            (parsed->port < 1 || parsed->port > 65535))
        {
            return false;
        }

        return true;
    }

    std::string removeFragment(std::string_view url)
    {
        const std::string input(url);
        XmlUri parsed(xmlParseURI(input.c_str()));

        if (!parsed)
        {
            return {};
        }

        if (parsed->fragment != nullptr)
        {
            xmlFree(parsed->fragment);
            parsed->fragment = nullptr;
        }

        XmlString saved(xmlSaveUri(parsed.get()));

        if (!saved)
        {
            return {};
        }

        return reinterpret_cast<const char *>(saved.get());
    }

    std::string resolveUrl(
        std::string_view base,
        std::string_view reference,
        std::size_t maximumBytes)
    {
        if (reference.size() > maximumBytes ||
            reference.find('\0') != std::string_view::npos ||
            base.find('\0') != std::string_view::npos)
        {
            return {};
        }

        const std::string baseString(base);
        const std::string referenceString(reference);

        XmlString resolved(xmlBuildURI(
            BAD_CAST referenceString.c_str(),
            BAD_CAST baseString.c_str()));

        if (!resolved)
        {
            return {};
        }

        std::string result = removeFragment(
            reinterpret_cast<const char *>(resolved.get()));

        if (result.empty() ||
            result.size() > maximumBytes ||
            !isHttpUrl(result))
        {
            return {};
        }

        return result;
    }

    std::string resolveBase(
        xmlNode *root,
        std::string_view sourceUrl,
        std::size_t maximumUrlBytes)
    {
        for (xmlNode *node = root; node != nullptr; )
        {
            if (isSkippedElement(node))
            {
                node = afterSubtree(node, root);
                continue;
            }

            if (isElement(node, "base"))
            {
                XmlString href(xmlGetProp(node, BAD_CAST "href"));

                if (href)
                {
                    const std::string_view reference(
                        reinterpret_cast<const char *>(href.get()));

                    const std::string resolved = resolveUrl(
                        sourceUrl, reference, maximumUrlBytes);

                    return resolved.empty()
                        ? std::string(sourceUrl)
                        : resolved;
                }
            }

            node = nextNode(node, root);
        }

        return std::string(sourceUrl);
    }

    std::string extractXmlLanguage(xmlNode *node)
    {
        XmlString value(xmlGetNsProp(
            node,
            BAD_CAST "lang",
            BAD_CAST "http://www.w3.org/XML/1998/namespace"));

        if (value)
        {
            return reinterpret_cast<const char *>(value.get());
        }

        return property(node, "xml:lang");
    }

    void extractMetadata(
        xmlNode *root,
        ParsedDocument &result,
        std::string_view sourceUrl,
        const HtmlParserOptions &options)
    {
        xmlNode *htmlNode = findElement(root, "html");

        if (htmlNode != nullptr)
        {
            result.language = property(htmlNode, "lang");

            if (result.language.empty())
            {
                result.language = extractXmlLanguage(htmlNode);
            }
        }

        xmlNode *titleNode = findElement(root, "title");

        if (titleNode != nullptr)
        {
            result.title = extractText(
                titleNode,
                options.maxMetadataTextBytes);
        }

        for (xmlNode *node = root; node != nullptr; )
        {
            if (isSkippedElement(node))
            {
                node = afterSubtree(node, root);
                continue;
            }

            if (isElement(node, "meta"))
            {
                const std::string metaName = lower(property(node, "name"));

                if (metaName == "description" && result.description.empty())
                {
                    const std::string content = property(node, "content");
                    bool pendingSpace = false;

                    (void)appendNormalized(
                        result.description,
                        content,
                        options.maxMetadataTextBytes,
                        pendingSpace);
                }
                else if (metaName == "robots")
                {
                    const std::string content = property(node, "content");

                    if (hasToken(content, "none", true))
                    {
                        result.noIndex = true;
                        result.noFollow = true;
                    }
                    else
                    {
                        if (hasToken(content, "noindex", true))
                        {
                            result.noIndex = true;
                        }

                        if (hasToken(content, "nofollow", true))
                        {
                            result.noFollow = true;
                        }
                    }
                }
            }

            node = nextNode(node, root);
        }

        const std::string effectiveBase = resolveBase(
            root, sourceUrl, options.maxLinkUrlBytes);

        for (xmlNode *node = root; node != nullptr; )
        {
            if (isSkippedElement(node))
            {
                node = afterSubtree(node, root);
                continue;
            }

            if (isElement(node, "link") &&
                hasToken(property(node, "rel"), "canonical"))
            {
                result.canonicalUrl = resolveUrl(
                    effectiveBase,
                    property(node, "href"),
                    options.maxLinkUrlBytes);

                if (!result.canonicalUrl.empty())
                {
                    break;
                }
            }

            node = nextNode(node, root);
        }
    }

    void extractLinks(
        xmlNode *root,
        ParsedDocument &result,
        std::string_view sourceUrl,
        const HtmlParserOptions &options)
    {
        const std::string effectiveBase = resolveBase(
            root, sourceUrl, options.maxLinkUrlBytes);

        std::unordered_set<std::string> seen;
        seen.reserve(std::min(options.maxLinks, std::size_t{1024}));

        for (xmlNode *node = root;
             node != nullptr && result.links.size() < options.maxLinks; )
        {
            if (isSkippedElement(node))
            {
                node = afterSubtree(node, root);
                continue;
            }

            if (isElement(node, "a"))
            {
                XmlString href(xmlGetProp(node, BAD_CAST "href"));

                if (href)
                {
                    const std::string url = resolveUrl(
                        effectiveBase,
                        reinterpret_cast<const char *>(href.get()),
                        options.maxLinkUrlBytes);

                    if (!url.empty() && seen.insert(url).second)
                    {
                        result.links.push_back({
                            url,
                            extractText(node, options.maxLinkTextBytes),
                            property(node, "rel")
                        });
                    }
                }
            }

            node = nextNode(node, root);
        }
    }

} // namespace

HtmlParser::HtmlParser(HtmlParserOptions options)
    : options_(std::move(options))
{
    if (options_.maxInputBytes == 0 ||
        options_.maxTextBytes == 0 ||
        options_.maxLinks == 0 ||
        options_.maxLinkUrlBytes == 0 ||
        options_.maxLinkTextBytes == 0 ||
        options_.maxMetadataTextBytes == 0)
    {
        throw Error(
            ErrorCode::INVALID_ARGUMENT,
            "HTML parser limits must be greater than zero");
    }

    ensureXmlParserInitialized();
}

ParsedDocument HtmlParser::parse(
    std::string_view html,
    std::string_view sourceUrl,
    std::string_view encoding) const
{
    if (html.empty())
    {
        throw Error(
            ErrorCode::HTML_DOCUMENT_EMPTY,
            "HTML document is empty");
    }

    if (html.size() > options_.maxInputBytes ||
        html.size() > static_cast<std::size_t>(INT_MAX))
    {
        throw Error(
            ErrorCode::MEMORY_LIMIT_EXCEEDED,
            "HTML input exceeds the configured size limit");
    }

    if (html.find('\0') != std::string_view::npos)
    {
        throw Error(
            ErrorCode::INVALID_ARGUMENT,
            "HTML input contains an embedded NUL byte");
    }

    if (sourceUrl.size() > options_.maxLinkUrlBytes ||
        !isHttpUrl(sourceUrl))
    {
        throw Error(
            ErrorCode::CRAWLER_INVALID_URL,
            "HTML source URL must be a valid HTTP or HTTPS URL within the URL size limit");
    }

    if (encoding.size() > 128 ||
        encoding.find('\0') != std::string_view::npos)
    {
        throw Error(
            ErrorCode::INVALID_ARGUMENT,
            "HTML encoding name is invalid");
    }

    ensureXmlParserInitialized();

    const std::string source(sourceUrl);
    const std::string encodingName(encoding);

    const char *encodingPointer =
        encodingName.empty() ? nullptr : encodingName.c_str();

    XmlDocument document(htmlReadMemory(
        html.data(),
        static_cast<int>(html.size()),
        source.c_str(),
        encodingPointer,
        HTML_PARSE_RECOVER |
            HTML_PARSE_NOERROR |
            HTML_PARSE_NOWARNING |
            HTML_PARSE_NONET |
            HTML_PARSE_COMPACT));

    if (!document)
    {
        throw Error(
            ErrorCode::HTML_PARSING_FAILED,
            "libxml2 could not parse the HTML document");
    }

    xmlNode *root = xmlDocGetRootElement(document.get());

    if (root == nullptr)
    {
        throw Error(
            ErrorCode::HTML_PARSING_FAILED,
            "HTML document has no root element");
    }

    ParsedDocument result;

    extractMetadata(root, result, sourceUrl, options_);

    xmlNode *body = findElement(root, "body");

    result.text = extractText(
        body != nullptr ? body : root,
        options_.maxTextBytes);

    extractLinks(root, result, sourceUrl, options_);

    return result;
}

} // namespace webscout::crawler
