#include "webscout/crawler/html_parser.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

using webscout::crawler::HtmlParser;
using webscout::crawler::HtmlParserOptions;
using webscout::errors::Error;
using webscout::errors::ErrorCode;

namespace
{
    bool isValidUtf8(std::string_view value)
    {
        std::size_t i = 0;

        while (i < value.size())
        {
            const auto b0 = static_cast<unsigned char>(value[i]);

            if (b0 <= 0x7FU)
            {
                ++i;
                continue;
            }

            if (b0 >= 0xC2U && b0 <= 0xDFU)
            {
                if (i + 1 >= value.size())
                    return false;

                const auto b1 = static_cast<unsigned char>(value[i + 1]);

                if ((b1 & 0xC0U) != 0x80U)
                    return false;

                i += 2;
                continue;
            }

            if (b0 >= 0xE0U && b0 <= 0xEFU)
            {
                if (i + 2 >= value.size())
                    return false;

                const auto b1 = static_cast<unsigned char>(value[i + 1]);
                const auto b2 = static_cast<unsigned char>(value[i + 2]);

                const bool validSecond =
                    b0 == 0xE0U ? (b1 >= 0xA0U && b1 <= 0xBFU) :
                    b0 == 0xEDU ? (b1 >= 0x80U && b1 <= 0x9FU) :
                                  ((b1 & 0xC0U) == 0x80U);

                if (!validSecond || (b2 & 0xC0U) != 0x80U)
                    return false;

                i += 3;
                continue;
            }

            if (b0 >= 0xF0U && b0 <= 0xF4U)
            {
                if (i + 3 >= value.size())
                    return false;

                const auto b1 = static_cast<unsigned char>(value[i + 1]);
                const auto b2 = static_cast<unsigned char>(value[i + 2]);
                const auto b3 = static_cast<unsigned char>(value[i + 3]);

                const bool validSecond =
                    b0 == 0xF0U ? (b1 >= 0x90U && b1 <= 0xBFU) :
                    b0 == 0xF4U ? (b1 >= 0x80U && b1 <= 0x8FU) :
                                  ((b1 & 0xC0U) == 0x80U);

                if (!validSecond ||
                    (b2 & 0xC0U) != 0x80U ||
                    (b3 & 0xC0U) != 0x80U)
                {
                    return false;
                }

                i += 4;
                continue;
            }

            return false;
        }

        return true;
    }
} // namespace


TEST(HtmlParserTest, ExtractsTitleTextAndMetadata)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"(
            <!doctype html>
            <html lang="en">
              <head>
                <title>WebScout Search</title>
                <meta name="description" content="A search engine &amp; crawler">
              </head>
              <body>
                <h1>Welcome</h1>
                <p>Build a search engine.</p>
                <script>secretScript()</script>
                <style>.hidden { display: none; }</style>
              </body>
            </html>
        )",
        "https://example.com/page");

    EXPECT_EQ(result.title, "WebScout Search");
    EXPECT_EQ(result.description, "A search engine & crawler");
    EXPECT_EQ(result.language, "en");
    EXPECT_NE(result.text.find("Welcome"), std::string::npos);
    EXPECT_NE(result.text.find("Build a search engine."), std::string::npos);
    EXPECT_EQ(result.text.find("secretScript"), std::string::npos);
    EXPECT_EQ(result.text.find("display: none"), std::string::npos);
}

TEST(HtmlParserTest, ResolvesRelativeLinks)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"(<html><body>
            <a href="/about">About</a>
            <a href="docs/start">Documentation</a>
            <a href="https://other.example/page">External</a>
        </body></html>)",
        "https://example.com/blog/index.html");

    ASSERT_EQ(result.links.size(), 3U);
    EXPECT_EQ(result.links[0].url, "https://example.com/about");
    EXPECT_EQ(result.links[0].text, "About");
    EXPECT_EQ(result.links[1].url, "https://example.com/blog/docs/start");
    EXPECT_EQ(result.links[2].url, "https://other.example/page");
}

TEST(HtmlParserTest, UsesBaseHrefForRelativeLinks)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"(<html><head><base href="https://cdn.example/docs/"></head>
            <body><a href="intro">Introduction</a></body></html>)",
        "https://example.com/index.html");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://cdn.example/docs/intro");
}

TEST(HtmlParserTest, ExtractsCanonicalUrl)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"(<html><head>
            <link rel="alternate stylesheet" href="/style.css">
            <link rel="canonical" href="/preferred-page">
        </head><body>Page</body></html>)",
        "https://example.com/page");

    EXPECT_EQ(result.canonicalUrl, "https://example.com/preferred-page");
}

TEST(HtmlParserTest, RemovesFragmentsAndDeduplicatesLinks)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"(<a href="/page#one">One</a>
            <a href="/page#two">Two</a>)",
        "https://example.com/");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://example.com/page");
}

TEST(HtmlParserTest, IgnoresNonHttpLinks)
{
    HtmlParser parser;

    const auto result = parser.parse(
        R"HTML(<a href="mailto:test@example.com">Email</a>
            <a href="javascript:void(0)">Script</a>
            <a href="https://example.com/valid">Valid</a>)HTML",
        "https://example.com/");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://example.com/valid");
}

TEST(HtmlParserTest, HandlesMalformedHtml)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<html><body><h1>Unclosed heading<p>Some text"
        "<a href='/next'>Next",
        "https://example.com/");

    EXPECT_NE(result.text.find("Unclosed heading"), std::string::npos);
    EXPECT_NE(result.text.find("Some text"), std::string::npos);
    ASSERT_EQ(result.links.size(), 1U);
}

TEST(HtmlParserTest, RejectsEmptyDocument)
{
    HtmlParser parser;

    try
    {
        (void)parser.parse("", "https://example.com/");
        FAIL();
    }
    catch (const Error &error)
    {
        EXPECT_EQ(error.code(), ErrorCode::HTML_DOCUMENT_EMPTY);
    }
}

TEST(HtmlParserTest, RejectsInvalidSourceUrl)
{
    HtmlParser parser;

    EXPECT_THROW(
        (void)parser.parse("<html></html>", "file:///tmp/page.html"),
        Error);
}

TEST(HtmlParserTest, EnforcesInputSizeLimit)
{
    HtmlParserOptions options;
    options.maxInputBytes = 8;

    HtmlParser parser(options);

    EXPECT_THROW(
        (void)parser.parse("<html>Too large</html>", "https://example.com/"),
        Error);
}

TEST(HtmlParserTest, EnforcesLinkCountLimit)
{
    HtmlParserOptions options;
    options.maxLinks = 1;

    HtmlParser parser(options);

    const auto result = parser.parse(
        R"(<a href="/one">One</a><a href="/two">Two</a>)",
        "https://example.com/");

    EXPECT_EQ(result.links.size(), 1U);
}

TEST(HtmlParserTest, RejectsZeroResourceLimits)
{
    HtmlParserOptions options;
    options.maxTextBytes = 0;

    EXPECT_THROW((void)HtmlParser(options), Error);
}

TEST(HtmlParserTest, StrictlyEnforcesTextByteLimit)
{
    HtmlParserOptions options;
    options.maxTextBytes = 5;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<html><body><p>ABCDEFGHIJKLMN</p></body></html>",
        "https://example.com/");

    EXPECT_LE(result.text.size(), options.maxTextBytes);
    EXPECT_EQ(result.text, "ABCDE");
}

TEST(HtmlParserTest, PreservesCompleteUtf8CharactersAtTextLimit)
{
    HtmlParserOptions options;
    options.maxTextBytes = 4;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<html><head><meta charset=\"UTF-8\"></head><body>ééé</body></html>",
        "https://example.com/");

    EXPECT_EQ(result.text, "éé");
    EXPECT_LE(result.text.size(), options.maxTextBytes);
}

TEST(HtmlParserTest, EnforcesAnchorTextLimit)
{
    HtmlParserOptions options;
    options.maxLinkTextBytes = 5;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<a href='/page'>ABCDEFGHIJKLMN</a>",
        "https://example.com/");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_LE(result.links[0].text.size(), options.maxLinkTextBytes);
    EXPECT_EQ(result.links[0].text, "ABCDE");
}

TEST(HtmlParserTest, DoesNotExtractScriptInsideAnchor)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<a href='/page'>Visible<script>secret()</script></a>",
        "https://example.com/");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].text, "Visible");
}

TEST(HtmlParserTest, RejectsZeroAnchorTextLimit)
{
    HtmlParserOptions options;
    options.maxLinkTextBytes = 0;

    EXPECT_THROW((void)HtmlParser(options), Error);
}

TEST(HtmlParserTest, RejectsSourceUrlExceedingLimit)
{
    HtmlParserOptions options;
    options.maxLinkUrlBytes = 16;

    HtmlParser parser(options);

    EXPECT_THROW(
        (void)parser.parse("<html></html>", "https://example.com/"),
        Error);
}

// Regression tests for the consolidated HTML parser implementation.

TEST(HtmlParserTest, SeparatesAdjacentTableCells)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<table><tr><td>First</td><td>Second</td>"
        "<th>Third</th></tr></table>",
        "https://example.com/");

    EXPECT_EQ(result.text, "First Second Third");
}

TEST(HtmlParserTest, UsesFirstBaseElementThatHasHref)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<html><head><base target='_blank'>"
        "<base href='/docs/'></head>"
        "<body><a href='intro'>Intro</a></body></html>",
        "https://example.com/index.html");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://example.com/docs/intro");
}

TEST(HtmlParserTest, DoesNotUseLaterBaseAfterInvalidFirstHref)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<base href='javascript:void(0)'>"
        "<base href='https://cdn.example/docs/'>"
        "<a href='intro'>Intro</a>",
        "https://example.com/index.html");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://example.com/intro");
}

TEST(HtmlParserTest, ResolvesEmptyHrefToCurrentDocument)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<a href=''>Current page</a>",
        "https://example.com/articles/page?view=full#section");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(
        result.links[0].url,
        "https://example.com/articles/page?view=full");
}

TEST(HtmlParserTest, RejectsSourceUrlWithOutOfRangePort)
{
    HtmlParser parser;

    EXPECT_THROW(
        (void)parser.parse(
            "<html></html>",
            "https://example.com:65536/"),
        Error);
}

TEST(HtmlParserTest, IgnoresInvalidPortAndAcceptsIpv6Links)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<a href='https://example.com:65536/bad'>Bad</a>"
        "<a href='https://[::1]:443/valid'>Valid</a>"
        "<a href='https://[::1]:8443/custom'>Custom</a>",
        "https://example.com/");

    ASSERT_EQ(result.links.size(), 2U);
    EXPECT_EQ(
        result.links[0].url,
        "https://[::1]/valid");
    EXPECT_EQ(
        result.links[1].url,
        "https://[::1]:8443/custom");
}

TEST(HtmlParserTest, ParsesExplicitIso88591Encoding)
{
    HtmlParser parser;

    std::string html = "<html><body>caf";
    html.push_back(static_cast<char>(0xE9));
    html += "</body></html>";

    const auto result = parser.parse(
        html,
        "https://example.com/",
        "ISO-8859-1");

    EXPECT_EQ(result.text, "caf\xC3\xA9");
}

TEST(HtmlParserTest, RejectsEmbeddedNullBytes)
{
    HtmlParser parser;

    std::string html = "<html><body>before";
    html.push_back('\0');
    html += "after</body></html>";

    EXPECT_THROW(
        (void)parser.parse(html, "https://example.com/"),
        Error);
}

TEST(HtmlParserTest, ExtractsNamespacedXmlLanguage)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<html xml:lang='fr'><body>Bonjour</body></html>",
        "https://example.com/");

    EXPECT_EQ(result.language, "fr");
}

TEST(HtmlParserTest, EnforcesMetadataTextLimit)
{
    HtmlParserOptions options;
    options.maxMetadataTextBytes = 7;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<html><head><title>0123456789</title>"
        "<meta name='description' content='abcdefghij'>"
        "</head></html>",
        "https://example.com/");

    EXPECT_EQ(result.title, "0123456");
    EXPECT_EQ(result.description, "abcdefg");
}

TEST(HtmlParserTest, RejectsZeroMetadataTextLimit)
{
    HtmlParserOptions options;
    options.maxMetadataTextBytes = 0;

    EXPECT_THROW((void)HtmlParser(options), Error);
}

TEST(HtmlParserTest, PreservesFourByteUtf8CharactersAtTextLimit)
{
    HtmlParserOptions options;
    options.maxTextBytes = 4;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<html><head><meta charset='UTF-8'></head>"
        "<body>😀x</body></html>",
        "https://example.com/");

    EXPECT_EQ(result.text, "😀");
    EXPECT_EQ(result.text.size(), 4U);
}

TEST(HtmlParserTest, ReplacesMalformedUtf8WithoutReturningInvalidBytes)
{
    HtmlParser parser;

    std::string html = "<html><head>"
                       "<meta charset='UTF-8'>"
                       "</head><body>";

    html.append("\xC0\xAF", 2);
    html.append("\xED\xA0\x80", 3);
    html.append("\xF4\x90\x80\x80", 4);
    html.append("\xF0\x9F", 2);
    html += "safe</body></html>";

    const auto result = parser.parse(
        html,
        "https://example.com/",
        "UTF-8");

    EXPECT_TRUE(isValidUtf8(result.text));
    EXPECT_NE(
        result.text.find("\xEF\xBF\xBD"),
        std::string::npos);
    EXPECT_NE(result.text.find("safe"), std::string::npos);
}

TEST(HtmlParserTest, SeparatesAdjacentBlockElements)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<body><div>Alpha</div><p>Beta</p>"
        "<section>Gamma</section></body>",
        "https://example.com/");

    EXPECT_EQ(result.text, "Alpha Beta Gamma");
}

TEST(HtmlParserTest, PreservesSpacingBetweenInlineElements)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<body>hello <b>beautiful</b> world</body>",
        "https://example.com/");

    EXPECT_EQ(result.text, "hello beautiful world");
}


TEST(HtmlParserTest, IgnoresBaseHrefInsideTemplate)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<html><head>"
        "<template><base href='https://evil.example/'></template>"
        "</head><body>"
        "<a href='page'>Page</a>"
        "</body></html>",
        "https://example.com/index.html");

    ASSERT_EQ(result.links.size(), 1U);
    EXPECT_EQ(result.links[0].url, "https://example.com/page");
}

TEST(HtmlParserTest, StopsTextExtractionAtUtf8TruncationBoundary)
{
    HtmlParserOptions options;
    options.maxTextBytes = 4;

    HtmlParser parser(options);

    const auto result = parser.parse(
        "<html><head><meta charset='UTF-8'></head>"
        "<body><span>abc</span><span>😀</span><span>z</span></body></html>",
        "https://example.com/");

    EXPECT_EQ(result.text, "abc");
}

TEST(HtmlParserTest, IgnoresMetadataInsideSkippedElements)
{
    HtmlParser parser;

    const auto result = parser.parse(
        "<html><head>"
        "<template><title>Template Title</title>"
        "<meta name='description' content='Template Desc'>"
        "<link rel='canonical' href='https://evil.example/tpl'></template>"
        "</head><body>"
        "<svg><title>Icon Title</title></svg>"
        "</body></html>",
        "https://example.com/");

    EXPECT_TRUE(result.title.empty());
    EXPECT_TRUE(result.description.empty());
    EXPECT_TRUE(result.canonicalUrl.empty());
}

TEST(HtmlParserTest, ExtractsRobotsMetaDirectives)
{
    HtmlParser parser;

    const auto directives = parser.parse(
        "<html><head>"
        "<meta name='robots' content='noindex, NOFOLLOW'>"
        "</head><body>Text</body></html>",
        "https://example.com/");

    EXPECT_TRUE(directives.noIndex);
    EXPECT_TRUE(directives.noFollow);

    const auto noneDirective = parser.parse(
        "<html><head>"
        "<meta name='robots' content='none'>"
        "</head><body>Text</body></html>",
        "https://example.com/");

    EXPECT_TRUE(noneDirective.noIndex);
    EXPECT_TRUE(noneDirective.noFollow);
}
