#include "webscout/crawler/url.hpp"

#include "webscout/errors/error.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace webscout::crawler
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        constexpr std::uint64_t FnvOffsetBasis = 14695981039346656037ULL;
        constexpr std::uint64_t FnvPrime = 1099511628211ULL;
        constexpr std::size_t MaxHostnameBytes = 253;

        std::uint64_t fnv1a64(std::string_view value) noexcept
        {
            std::uint64_t result = FnvOffsetBasis;

            for (unsigned char ch : value)
            {
                result ^= static_cast<std::uint64_t>(ch);
                result *= FnvPrime;
            }

            return result;
        }

        char toLowerAscii(unsigned char ch) noexcept
        {
            if (ch >= 'A' && ch <= 'Z')
            {
                return static_cast<char>(ch + ('a' - 'A'));
            }

            return static_cast<char>(ch);
        }

        bool isAlphaAscii(unsigned char ch) noexcept
        {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        }

        bool isDigitAscii(unsigned char ch) noexcept
        {
            return ch >= '0' && ch <= '9';
        }

        bool isHexDigit(unsigned char ch) noexcept
        {
            return isDigitAscii(ch) ||
                   (ch >= 'a' && ch <= 'f') ||
                   (ch >= 'A' && ch <= 'F');
        }

        unsigned char hexValue(unsigned char ch) noexcept
        {
            if (ch >= '0' && ch <= '9')
            {
                return static_cast<unsigned char>(ch - '0');
            }

            if (ch >= 'a' && ch <= 'f')
            {
                return static_cast<unsigned char>(10 + (ch - 'a'));
            }

            return static_cast<unsigned char>(10 + (ch - 'A'));
        }

        bool isUnreservedByte(unsigned char ch) noexcept
        {
            return isAlphaAscii(ch) ||
                   isDigitAscii(ch) ||
                   ch == '-' ||
                   ch == '.' ||
                   ch == '_' ||
                   ch == '~';
        }

        void appendPercentEncoded(std::string &out, unsigned char byte)
        {
            static constexpr char HexDigits[] = "0123456789ABCDEF";
            out.push_back('%');
            out.push_back(HexDigits[(byte >> 4U) & 0x0FU]);
            out.push_back(HexDigits[byte & 0x0FU]);
        }

        bool hasControlOrSpace(std::string_view value) noexcept
        {
            for (unsigned char ch : value)
            {
                if (ch <= 0x20U || ch == 0x7FU)
                {
                    return true;
                }
            }

            return false;
        }

        bool isValidSchemeChar(unsigned char ch) noexcept
        {
            return isAlphaAscii(ch) ||
                   isDigitAscii(ch) ||
                   ch == '+' ||
                   ch == '-' ||
                   ch == '.';
        }

        // Detects an explicit URI scheme prefix at the start of a reference.
        std::optional<std::string_view> extractSchemePrefix(
            std::string_view input) noexcept
        {
            if (input.empty() ||
                !isAlphaAscii(static_cast<unsigned char>(input[0])))
            {
                return std::nullopt;
            }

            for (std::size_t i = 1; i < input.size(); ++i)
            {
                const unsigned char ch = static_cast<unsigned char>(input[i]);

                if (ch == ':')
                {
                    return input.substr(0, i);
                }

                if (!isValidSchemeChar(ch))
                {
                    return std::nullopt;
                }
            }

            return std::nullopt;
        }

        bool equalLowerAscii(
            std::string_view value,
            std::string_view expectedLower) noexcept
        {
            if (value.size() != expectedLower.size())
            {
                return false;
            }

            for (std::size_t i = 0; i < value.size(); ++i)
            {
                if (toLowerAscii(static_cast<unsigned char>(value[i])) !=
                    expectedLower[i])
                {
                    return false;
                }
            }

            return true;
        }

        bool isValidIpv4(std::string_view text) noexcept
        {
            if (text.empty())
            {
                return false;
            }

            int octets = 0;
            std::size_t i = 0;

            while (i < text.size())
            {
                if (octets >= 4)
                {
                    return false;
                }

                std::size_t digits = 0;
                unsigned int value = 0;

                while (i < text.size() &&
                       isDigitAscii(static_cast<unsigned char>(text[i])))
                {
                    if (digits == 1 && value == 0)
                    {
                        return false;
                    }

                    value = value * 10U +
                            static_cast<unsigned int>(text[i] - '0');

                    if (value > 255U)
                    {
                        return false;
                    }

                    ++digits;
                    ++i;
                }

                if (digits == 0)
                {
                    return false;
                }

                ++octets;

                if (i < text.size())
                {
                    if (text[i] != '.')
                    {
                        return false;
                    }

                    ++i;

                    if (i == text.size())
                    {
                        return false;
                    }
                }
            }

            return octets == 4;
        }

        bool isValidIpv6Body(std::string_view body) noexcept
        {
            if (body.empty())
            {
                return false;
            }

            bool seenDoubleColon = false;
            int groups = 0;
            std::size_t i = 0;

            if (body.starts_with("::"))
            {
                seenDoubleColon = true;
                i = 2;

                if (i == body.size())
                {
                    return true;
                }
            }
            else if (body[0] == ':')
            {
                return false;
            }

            while (i < body.size())
            {
                const std::size_t groupStart = i;
                std::size_t hexCount = 0;

                while (i < body.size() &&
                       isHexDigit(static_cast<unsigned char>(body[i])))
                {
                    ++hexCount;
                    ++i;
                }

                // Embedded IPv4 tail (e.g. ::ffff:127.0.0.1).
                if (i < body.size() && body[i] == '.')
                {
                    const std::string_view tail = body.substr(groupStart);

                    if (!isValidIpv4(tail))
                    {
                        return false;
                    }

                    groups += 2;
                    i = body.size();
                    break;
                }

                if (hexCount == 0 || hexCount > 4)
                {
                    return false;
                }

                ++groups;

                if (i == body.size())
                {
                    break;
                }

                if (body[i] != ':')
                {
                    return false;
                }

                if (i + 1 < body.size() && body[i + 1] == ':')
                {
                    if (seenDoubleColon)
                    {
                        return false;
                    }

                    seenDoubleColon = true;
                    i += 2;

                    if (i == body.size())
                    {
                        break;
                    }
                }
                else
                {
                    ++i;

                    if (i == body.size())
                    {
                        return false;
                    }
                }
            }

            if (seenDoubleColon)
            {
                return groups < 8;
            }

            return groups == 8;
        }

        bool isValidDomainChar(unsigned char ch) noexcept
        {
            return isAlphaAscii(ch) ||
                   isDigitAscii(ch) ||
                   ch == '-' ||
                   ch == '_' ||
                   ch == '.';
        }

        bool normalizeHost(
            std::string_view rawHost,
            std::string &normalizedHost) noexcept
        {
            if (rawHost.empty())
            {
                return false;
            }

            if (rawHost.front() == '[')
            {
                if (rawHost.back() != ']' || rawHost.size() < 3)
                {
                    return false;
                }

                const std::string_view inner =
                    rawHost.substr(1, rawHost.size() - 2);

                if (!isValidIpv6Body(inner))
                {
                    return false;
                }

                normalizedHost.reserve(rawHost.size());
                normalizedHost.push_back('[');

                for (unsigned char ch : inner)
                {
                    normalizedHost.push_back(toLowerAscii(ch));
                }

                normalizedHost.push_back(']');
                return true;
            }

            if (rawHost.back() == '.')
            {
                rawHost.remove_suffix(1);
            }

            if (rawHost.empty() || rawHost.size() > MaxHostnameBytes)
            {
                return false;
            }

            if (rawHost.front() == '.' || rawHost.front() == '-' ||
                rawHost.back() == '-')
            {
                return false;
            }

            bool prevDot = false;
            normalizedHost.reserve(rawHost.size());

            for (unsigned char ch : rawHost)
            {
                if (!isValidDomainChar(ch))
                {
                    return false;
                }

                if (ch == '.')
                {
                    if (prevDot)
                    {
                        return false;
                    }

                    prevDot = true;
                    normalizedHost.push_back('.');
                }
                else
                {
                    prevDot = false;
                    normalizedHost.push_back(toLowerAscii(ch));
                }
            }

            return true;
        }

        bool parsePort(
            std::string_view rawPort,
            std::uint16_t &portOut) noexcept
        {
            if (rawPort.empty())
            {
                portOut = 0;
                return true;
            }

            for (unsigned char ch : rawPort)
            {
                if (!isDigitAscii(ch))
                {
                    return false;
                }
            }

            unsigned int parsed = 0;
            const auto [ptr, ec] = std::from_chars(
                rawPort.data(),
                rawPort.data() + rawPort.size(),
                parsed);

            if (ec != std::errc{} ||
                ptr != rawPort.data() + rawPort.size() ||
                parsed == 0U ||
                parsed > 65535U)
            {
                return false;
            }

            portOut = static_cast<std::uint16_t>(parsed);
            return true;
        }

        bool normalizePercentComponent(
            std::string_view input,
            std::string &output)
        {
            output.clear();
            output.reserve(input.size());

            for (std::size_t i = 0; i < input.size(); )
            {
                const unsigned char ch = static_cast<unsigned char>(input[i]);

                if (ch == '%')
                {
                    if (i + 2 < input.size() &&
                        isHexDigit(static_cast<unsigned char>(input[i + 1])) &&
                        isHexDigit(static_cast<unsigned char>(input[i + 2])))
                    {
                        const unsigned char decoded = static_cast<unsigned char>(
                            (hexValue(static_cast<unsigned char>(input[i + 1])) << 4U) |
                            hexValue(static_cast<unsigned char>(input[i + 2])));

                        if (isUnreservedByte(decoded))
                        {
                            output.push_back(static_cast<char>(decoded));
                        }
                        else
                        {
                            appendPercentEncoded(output, decoded);
                        }

                        i += 3;
                        continue;
                    }

                    appendPercentEncoded(output, '%');
                    ++i;
                    continue;
                }

                if (ch >= 0x80U)
                {
                    appendPercentEncoded(output, ch);
                    ++i;
                    continue;
                }

                output.push_back(static_cast<char>(ch));
                ++i;
            }

            return true;
        }

        // RFC 3986 Section 5.2.4 remove_dot_segments.
        std::string removeDotSegments(std::string_view input)
        {
            std::string working(input);
            std::vector<std::pair<std::size_t, std::size_t>> segments;
            std::string output;
            output.reserve(input.size() + 1);

            std::size_t pos = 0;

            while (pos < working.size())
            {
                const std::string_view rem(
                    working.data() + pos,
                    working.size() - pos);

                if (rem.starts_with("../"))
                {
                    pos += 3;
                    continue;
                }

                if (rem.starts_with("./"))
                {
                    pos += 2;
                    continue;
                }

                if (rem.starts_with("/./"))
                {
                    pos += 2;
                    continue;
                }

                if (rem == "/.")
                {
                    working[pos + 1] = '/';
                    working.resize(pos + 2);
                    pos += 1;
                    continue;
                }

                if (rem.starts_with("/../"))
                {
                    pos += 3;

                    if (!segments.empty())
                    {
                        output.resize(segments.back().first);
                        segments.pop_back();
                    }

                    continue;
                }

                if (rem == "/..")
                {
                    working[pos + 1] = '/';
                    working.resize(pos + 2);
                    pos += 1;

                    if (!segments.empty())
                    {
                        output.resize(segments.back().first);
                        segments.pop_back();
                    }

                    continue;
                }

                if (rem == "." || rem == "..")
                {
                    pos = working.size();
                    continue;
                }

                std::size_t nextSlash = rem.find('/', rem.front() == '/' ? 1 : 0);

                if (nextSlash == std::string_view::npos)
                {
                    nextSlash = rem.size();
                }

                const std::size_t segStart = output.size();
                output.append(rem.substr(0, nextSlash));
                segments.emplace_back(segStart, nextSlash);
                pos += nextSlash;
            }

            if (output.empty())
            {
                output = "/";
            }

            return output;
        }

        std::string mergePaths(
            std::string_view basePath,
            std::string_view referencePath)
        {
            if (basePath.empty())
            {
                std::string merged = "/";
                merged.append(referencePath);
                return merged;
            }

            const std::size_t lastSlash = basePath.rfind('/');

            if (lastSlash == std::string_view::npos)
            {
                std::string merged = "/";
                merged.append(referencePath);
                return merged;
            }

            std::string merged;
            merged.reserve(lastSlash + 1 + referencePath.size());
            merged.append(basePath.substr(0, lastSlash + 1));
            merged.append(referencePath);
            return merged;
        }

        enum class ParseStatus
        {
            Ok,
            InvalidLimit,
            InvalidUrl
        };

        struct ParsedParts
        {
            std::string canonical;
            std::size_t schemeLength{0};
            std::size_t hostStart{0};
            std::size_t hostLength{0};
            std::size_t originEnd{0};
            std::size_t pathEnd{0};
            std::size_t queryStart{0};
            std::uint16_t port{0};
            std::uint64_t hash{0};
        };

        ParseStatus parseCanonical(
            std::string_view input,
            std::size_t maxBytes,
            ParsedParts &out) noexcept
        {
            if (maxBytes == 0)
            {
                return ParseStatus::InvalidLimit;
            }

            if (input.empty() ||
                input.size() > maxBytes ||
                hasControlOrSpace(input))
            {
                return ParseStatus::InvalidUrl;
            }

            // Strip fragment early.
            const std::size_t hashPos = input.find('#');
            if (hashPos != std::string_view::npos)
            {
                input = input.substr(0, hashPos);
            }

            const std::size_t schemeSep = input.find("://");
            if (schemeSep == std::string_view::npos)
            {
                return ParseStatus::InvalidUrl;
            }

            const std::string_view rawScheme = input.substr(0, schemeSep);
            std::string scheme;

            if (equalLowerAscii(rawScheme, "http"))
            {
                scheme = "http";
            }
            else if (equalLowerAscii(rawScheme, "https"))
            {
                scheme = "https";
            }
            else
            {
                return ParseStatus::InvalidUrl;
            }

            const std::size_t authorityStart = schemeSep + 3;
            const std::size_t pathOrQueryStart =
                input.find_first_of("/?", authorityStart);

            const std::string_view authority =
                pathOrQueryStart == std::string_view::npos
                    ? input.substr(authorityStart)
                    : input.substr(authorityStart, pathOrQueryStart - authorityStart);

            if (authority.empty() ||
                authority.find('@') != std::string_view::npos)
            {
                return ParseStatus::InvalidUrl;
            }

            std::string_view rawHost = authority;
            std::string_view rawPort;

            if (authority.front() == '[')
            {
                const std::size_t closeBracket = authority.find(']');

                if (closeBracket == std::string_view::npos)
                {
                    return ParseStatus::InvalidUrl;
                }

                rawHost = authority.substr(0, closeBracket + 1);

                if (closeBracket + 1 < authority.size())
                {
                    if (authority[closeBracket + 1] != ':')
                    {
                        return ParseStatus::InvalidUrl;
                    }

                    rawPort = authority.substr(closeBracket + 2);
                }
            }
            else
            {
                const std::size_t colon = authority.find(':');

                if (colon != std::string_view::npos)
                {
                    if (authority.find(':', colon + 1) != std::string_view::npos)
                    {
                        return ParseStatus::InvalidUrl;
                    }

                    rawHost = authority.substr(0, colon);
                    rawPort = authority.substr(colon + 1);
                }
            }

            try
            {
                std::string host;

                if (!normalizeHost(rawHost, host))
                {
                    return ParseStatus::InvalidUrl;
                }

                std::uint16_t port = 0;

                if (!parsePort(rawPort, port))
                {
                    return ParseStatus::InvalidUrl;
                }

                const std::uint16_t defaultPort =
                    scheme == "http" ? 80 : 443;

                if (port == defaultPort)
                {
                    port = 0;
                }

                std::string_view rawPath;
                std::string_view rawQuery;

                if (pathOrQueryStart != std::string_view::npos)
                {
                    const std::size_t queryPos =
                        input.find('?', pathOrQueryStart);

                    if (queryPos == std::string_view::npos)
                    {
                        rawPath = input.substr(pathOrQueryStart);
                    }
                    else
                    {
                        rawPath = input.substr(
                            pathOrQueryStart,
                            queryPos - pathOrQueryStart);
                        rawQuery = input.substr(queryPos + 1);
                    }
                }

                std::string normalizedRawPath;

                if (rawPath.empty())
                {
                    normalizedRawPath = "/";
                }
                else
                {
                    normalizePercentComponent(rawPath, normalizedRawPath);

                    if (normalizedRawPath.front() != '/')
                    {
                        normalizedRawPath.insert(
                            normalizedRawPath.begin(), '/');
                    }
                }

                const std::string path = removeDotSegments(normalizedRawPath);

                std::string query;

                if (!rawQuery.empty())
                {
                    normalizePercentComponent(rawQuery, query);
                }

                std::string canonical;
                canonical.reserve(
                    scheme.size() + 3 + host.size() + 6 +
                    path.size() + 1 + query.size());

                canonical.append(scheme);
                canonical.append("://");

                const std::size_t hostStart = canonical.size();
                canonical.append(host);
                const std::size_t hostLength = host.size();

                if (port != 0)
                {
                    canonical.push_back(':');
                    canonical.append(std::to_string(port));
                }

                const std::size_t originEnd = canonical.size();
                canonical.append(path);
                const std::size_t pathEnd = canonical.size();

                std::size_t queryStart = canonical.size();

                if (!query.empty())
                {
                    canonical.push_back('?');
                    queryStart = canonical.size();
                    canonical.append(query);
                }

                if (canonical.size() > maxBytes)
                {
                    return ParseStatus::InvalidUrl;
                }

                out.schemeLength = scheme.size();
                out.hostStart = hostStart;
                out.hostLength = hostLength;
                out.originEnd = originEnd;
                out.pathEnd = pathEnd;
                out.queryStart = queryStart;
                out.port = port;
                out.hash = fnv1a64(canonical);
                out.canonical = std::move(canonical);

                return ParseStatus::Ok;
            }
            catch (...)
            {
                return ParseStatus::InvalidUrl;
            }
        }

        ParseStatus resolveCanonical(
            const Url &base,
            std::string_view reference,
            std::size_t maxBytes,
            ParsedParts &out) noexcept
        {
            if (maxBytes == 0)
            {
                return ParseStatus::InvalidLimit;
            }

            if (base.empty() ||
                reference.size() > maxBytes ||
                hasControlOrSpace(reference))
            {
                return ParseStatus::InvalidUrl;
            }

            // Strip fragment from reference.
            const std::size_t hashPos = reference.find('#');

            if (hashPos != std::string_view::npos)
            {
                reference = reference.substr(0, hashPos);
            }

            try
            {
                if (reference.empty())
                {
                    return parseCanonical(base.toString(), maxBytes, out);
                }

                if (reference.starts_with("//"))
                {
                    std::string combined;
                    combined.reserve(base.scheme().size() + 1 + reference.size());
                    combined.append(base.scheme());
                    combined.push_back(':');
                    combined.append(reference);
                    return parseCanonical(combined, maxBytes, out);
                }

                if (const auto refScheme = extractSchemePrefix(reference))
                {
                    if (!equalLowerAscii(*refScheme, "http") &&
                        !equalLowerAscii(*refScheme, "https"))
                    {
                        return ParseStatus::InvalidUrl;
                    }

                    // Reject scheme-relative forms without "//" like "http:foo".
                    const std::string_view afterColon =
                        reference.substr(refScheme->size() + 1);

                    if (!afterColon.starts_with("//"))
                    {
                        return ParseStatus::InvalidUrl;
                    }

                    return parseCanonical(reference, maxBytes, out);
                }

                if (reference.front() == '?')
                {
                    std::string combined;
                    combined.reserve(
                        base.origin().size() +
                        base.path().size() +
                        reference.size());
                    combined.append(base.origin());
                    combined.append(base.path());
                    combined.append(reference);
                    return parseCanonical(combined, maxBytes, out);
                }

                if (reference.front() == '/')
                {
                    std::string combined;
                    combined.reserve(base.origin().size() + reference.size());
                    combined.append(base.origin());
                    combined.append(reference);
                    return parseCanonical(combined, maxBytes, out);
                }

                const std::size_t queryPos = reference.find('?');
                const std::string_view refPath =
                    queryPos == std::string_view::npos
                        ? reference
                        : reference.substr(0, queryPos);
                const std::string_view refQuery =
                    queryPos == std::string_view::npos
                        ? std::string_view{}
                        : reference.substr(queryPos);

                const std::string mergedPath =
                    mergePaths(base.path(), refPath);

                std::string combined;
                combined.reserve(
                    base.origin().size() +
                    mergedPath.size() +
                    refQuery.size());
                combined.append(base.origin());
                combined.append(mergedPath);
                combined.append(refQuery);

                return parseCanonical(combined, maxBytes, out);
            }
            catch (...)
            {
                return ParseStatus::InvalidUrl;
            }
        }
    } // namespace

    Url::Url(
        std::string canonical,
        std::size_t schemeLength,
        std::size_t hostStart,
        std::size_t hostLength,
        std::size_t originEnd,
        std::size_t pathEnd,
        std::size_t queryStart,
        std::uint16_t port,
        std::uint64_t hash) noexcept
        : canonical_(std::move(canonical)),
          schemeLength_(schemeLength),
          hostStart_(hostStart),
          hostLength_(hostLength),
          originEnd_(originEnd),
          pathEnd_(pathEnd),
          queryStart_(queryStart),
          port_(port),
          hash_(hash)
    {
    }

    Url Url::parse(std::string_view input, std::size_t maxBytes)
    {
        ParsedParts parts;
        const ParseStatus status = parseCanonical(input, maxBytes, parts);

        if (status == ParseStatus::InvalidLimit)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "URL byte limit must be greater than zero");
        }

        if (status != ParseStatus::Ok)
        {
            throw Error(
                ErrorCode::CRAWLER_INVALID_URL,
                "Invalid HTTP or HTTPS URL");
        }

        return Url(
            std::move(parts.canonical),
            parts.schemeLength,
            parts.hostStart,
            parts.hostLength,
            parts.originEnd,
            parts.pathEnd,
            parts.queryStart,
            parts.port,
            parts.hash);
    }

    std::optional<Url> Url::tryParse(
        std::string_view input,
        std::size_t maxBytes) noexcept
    {
        ParsedParts parts;

        if (parseCanonical(input, maxBytes, parts) != ParseStatus::Ok)
        {
            return std::nullopt;
        }

        return Url(
            std::move(parts.canonical),
            parts.schemeLength,
            parts.hostStart,
            parts.hostLength,
            parts.originEnd,
            parts.pathEnd,
            parts.queryStart,
            parts.port,
            parts.hash);
    }

    Url Url::resolve(
        const Url &base,
        std::string_view reference,
        std::size_t maxBytes)
    {
        ParsedParts parts;
        const ParseStatus status =
            resolveCanonical(base, reference, maxBytes, parts);

        if (status == ParseStatus::InvalidLimit)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "URL byte limit must be greater than zero");
        }

        if (status != ParseStatus::Ok)
        {
            throw Error(
                ErrorCode::CRAWLER_INVALID_URL,
                "Failed to resolve URL reference");
        }

        return Url(
            std::move(parts.canonical),
            parts.schemeLength,
            parts.hostStart,
            parts.hostLength,
            parts.originEnd,
            parts.pathEnd,
            parts.queryStart,
            parts.port,
            parts.hash);
    }

    std::optional<Url> Url::tryResolve(
        const Url &base,
        std::string_view reference,
        std::size_t maxBytes) noexcept
    {
        ParsedParts parts;

        if (resolveCanonical(base, reference, maxBytes, parts) !=
            ParseStatus::Ok)
        {
            return std::nullopt;
        }

        return Url(
            std::move(parts.canonical),
            parts.schemeLength,
            parts.hostStart,
            parts.hostLength,
            parts.originEnd,
            parts.pathEnd,
            parts.queryStart,
            parts.port,
            parts.hash);
    }

    std::string_view Url::scheme() const noexcept
    {
        if (canonical_.empty())
        {
            return {};
        }

        return std::string_view(canonical_).substr(0, schemeLength_);
    }

    std::string_view Url::host() const noexcept
    {
        if (canonical_.empty())
        {
            return {};
        }

        return std::string_view(canonical_).substr(hostStart_, hostLength_);
    }

    std::uint16_t Url::effectivePort() const noexcept
    {
        if (canonical_.empty())
        {
            return 0;
        }

        if (port_ != 0)
        {
            return port_;
        }

        return scheme() == "https" ? 443 : 80;
    }

    std::string_view Url::path() const noexcept
    {
        if (canonical_.empty())
        {
            return {};
        }

        return std::string_view(canonical_).substr(
            originEnd_,
            pathEnd_ - originEnd_);
    }

    std::string_view Url::query() const noexcept
    {
        if (canonical_.empty() || queryStart_ >= canonical_.size())
        {
            return {};
        }

        return std::string_view(canonical_).substr(queryStart_);
    }

    std::string_view Url::origin() const noexcept
    {
        if (canonical_.empty())
        {
            return {};
        }

        return std::string_view(canonical_).substr(0, originEnd_);
    }

    std::string_view Url::pathAndQuery() const noexcept
    {
        if (canonical_.empty())
        {
            return {};
        }

        return std::string_view(canonical_).substr(originEnd_);
    }
} // namespace webscout::crawler
