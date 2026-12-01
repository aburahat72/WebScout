#include "webscout/crawler/url.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <string>
#include <unordered_set>

namespace webscout::crawler
{
    TEST(UrlTest, CanonicalizesSchemeHostDefaultPortAndEmptyPath)
    {
        const Url httpUrl = Url::parse("HTTP://Example.COM:80");
        EXPECT_EQ(httpUrl.scheme(), "http");
        EXPECT_EQ(httpUrl.host(), "example.com");
        EXPECT_EQ(httpUrl.port(), 0U);
        EXPECT_EQ(httpUrl.effectivePort(), 80U);
        EXPECT_EQ(httpUrl.path(), "/");
        EXPECT_EQ(httpUrl.query(), "");
        EXPECT_EQ(httpUrl.origin(), "http://example.com");
        EXPECT_EQ(httpUrl.pathAndQuery(), "/");
        EXPECT_EQ(httpUrl.toString(), "http://example.com/");

        const Url httpsUrl = Url::parse("HTTPS://EXAMPLE.COM.:443#top");
        EXPECT_EQ(httpsUrl.scheme(), "https");
        EXPECT_EQ(httpsUrl.host(), "example.com");
        EXPECT_EQ(httpsUrl.port(), 0U);
        EXPECT_EQ(httpsUrl.effectivePort(), 443U);
        EXPECT_EQ(httpsUrl.toString(), "https://example.com/");
    }

    TEST(UrlTest, PreservesNonDefaultPortAndQuery)
    {
        const Url url = Url::parse("https://API.Example.com:8443/v1/search?q=c%2b%2b&page=2");

        EXPECT_EQ(url.scheme(), "https");
        EXPECT_EQ(url.host(), "api.example.com");
        EXPECT_EQ(url.port(), 8443U);
        EXPECT_EQ(url.effectivePort(), 8443U);
        EXPECT_EQ(url.origin(), "https://api.example.com:8443");
        EXPECT_EQ(url.path(), "/v1/search");
        EXPECT_EQ(url.query(), "q=c%2B%2B&page=2");
        EXPECT_EQ(url.pathAndQuery(), "/v1/search?q=c%2B%2B&page=2");
        EXPECT_EQ(url.toString(), "https://api.example.com:8443/v1/search?q=c%2B%2B&page=2");
    }

    TEST(UrlTest, NormalizesDotSegmentsAndPercentEncoding)
    {
        const Url url = Url::parse(
            "https://example.com/a/b/../%7Euser/%64%6f%63/./file%2f1?");

        EXPECT_EQ(url.path(), "/a/~user/doc/file%2F1");
        EXPECT_EQ(url.query(), "");
        EXPECT_EQ(url.toString(), "https://example.com/a/~user/doc/file%2F1");

        const Url encodedDots = Url::parse("https://example.com/a/%2e%2e/b");
        EXPECT_EQ(encodedDots.toString(), "https://example.com/b");

        const Url rootClamp = Url::parse("https://example.com/../../../x");
        EXPECT_EQ(rootClamp.toString(), "https://example.com/x");

        const Url trailingDot = Url::parse("https://example.com/a/b/..");
        EXPECT_EQ(trailingDot.toString(), "https://example.com/a/");
    }

    TEST(UrlTest, SupportsIpv6AndIpv4MappedIpv6Hosts)
    {
        const Url v6 = Url::parse("https://[2001:DB8::1]:443/docs");
        EXPECT_EQ(v6.host(), "[2001:db8::1]");
        EXPECT_EQ(v6.port(), 0U);
        EXPECT_EQ(v6.toString(), "https://[2001:db8::1]/docs");

        const Url v6Port = Url::parse("http://[::1]:8080/health");
        EXPECT_EQ(v6Port.origin(), "http://[::1]:8080");
        EXPECT_EQ(v6Port.effectivePort(), 8080U);

        const Url mapped = Url::parse("http://[::ffff:127.0.0.1]/");
        EXPECT_EQ(mapped.host(), "[::ffff:127.0.0.1]");
    }

    TEST(UrlTest, ProducesIdenticalHashesForCanonicalEquivalents)
    {
        const Url a = Url::parse("HTTPS://Example.COM:443/a/../%7Ehome#frag1");
        const Url b = Url::parse("https://example.com/~home#frag2");

        EXPECT_EQ(a, b);
        EXPECT_EQ(a.hash(), b.hash());

        std::unordered_set<Url> set;
        set.insert(a);
        EXPECT_FALSE(set.insert(b).second);
    }

    TEST(UrlTest, ResolvesRelativeReferences)
    {
        const Url base = Url::parse("https://example.com/blog/2026/post.html?ref=nav");

        EXPECT_EQ(Url::resolve(base, "").toString(),
                  "https://example.com/blog/2026/post.html?ref=nav");
        EXPECT_EQ(Url::resolve(base, "#comments").toString(),
                  "https://example.com/blog/2026/post.html?ref=nav");
        EXPECT_EQ(Url::resolve(base, "?page=2").toString(),
                  "https://example.com/blog/2026/post.html?page=2");
        EXPECT_EQ(Url::resolve(base, "/about").toString(),
                  "https://example.com/about");
        EXPECT_EQ(Url::resolve(base, "../intro").toString(),
                  "https://example.com/blog/intro");
        EXPECT_EQ(Url::resolve(base, "//CDN.Example.com:443/app.html").toString(),
                  "https://cdn.example.com/app.html");
        EXPECT_EQ(Url::resolve(base, "http://OTHER.example:80").toString(),
                  "http://other.example/");
    }

    TEST(UrlTest, RejectsInvalidUrlsAndCredentials)
    {
        EXPECT_FALSE(Url::tryParse("").has_value());
        EXPECT_FALSE(Url::tryParse("ftp://example.com/file").has_value());
        EXPECT_FALSE(Url::tryParse("javascript:void(0)").has_value());
        EXPECT_FALSE(Url::tryParse("mailto:test@example.com").has_value());
        EXPECT_FALSE(Url::tryParse("https://user:pass@example.com/").has_value());
        EXPECT_FALSE(Url::tryParse("https://example.com:0/").has_value());
        EXPECT_FALSE(Url::tryParse("https://example.com:65536/").has_value());
        EXPECT_FALSE(Url::tryParse("https://example.com/bad path").has_value());
        EXPECT_FALSE(Url::tryParse("https://example.com/\r\n").has_value());
        EXPECT_FALSE(Url::tryParse("https://[invalid-ipv6]/").has_value());
        EXPECT_FALSE(Url::tryParse("https://[::1::2]/").has_value());
        EXPECT_FALSE(Url::tryParse("https:///missing-host").has_value());
        EXPECT_FALSE(Url::tryParse("https://example..com/").has_value());

        EXPECT_THROW((void)Url::parse("file:///etc/passwd"), errors::Error);
        EXPECT_THROW((void)Url::parse("https://example.com/", 0), errors::Error);

        const Url base = Url::parse("https://example.com/");
        EXPECT_FALSE(Url::tryResolve(base, "javascript:alert(1)").has_value());
        EXPECT_FALSE(Url::tryResolve(base, "http:relative").has_value());
    }

    TEST(UrlTest, EnforcesMaxByteLimit)
    {
        EXPECT_FALSE(Url::tryParse("https://example.com/123456", 20).has_value());
        const Url base = Url::parse("https://example.com/docs/");
        EXPECT_FALSE(Url::tryResolve(base, "verylongsegmentname", 28).has_value());
    }
} // namespace webscout::crawler
