#include "webscout/crawler/http_client.hpp"
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

namespace webscout::crawler
{
    TEST(HttpResponseTest, FindsHeaderWithoutCaseSensitivity)
    {
        HttpResponse response;
        response.headers.push_back({"Content-Type", "text/html"});

        const auto value = response.getHeader("content-type");

        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(*value, "text/html");
    }

    TEST(HttpResponseTest, ReturnsEmptyWhenHeaderDoesNotExist)
    {
        HttpResponse response;

        EXPECT_FALSE(response.getHeader("Content-Type").has_value());
    }

    TEST(HttpClientTest, RejectsInvalidConfiguration)
    {
        HttpClientOptions options;
        options.maxResponseBytes = 0;

        EXPECT_THROW(
            ([&options] {
                HttpClient client{options};
                (void)client;
            }()),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsEmptyUrl)
    {
        HttpClient client;

        EXPECT_THROW(
            (void)client.get(""),
            errors::Error
        );
        EXPECT_THROW(
            (void)client.get(Url{}),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsUrlContainingNewlines)
    {
        HttpClient client;

        EXPECT_THROW(
            (void)client.get("http://example.com/\r\n"),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsZeroHeaderSizeLimit)
    {
        HttpClientOptions options;
        options.maxResponseHeaderBytes = 0;

        EXPECT_THROW(
            ([&options] {
                HttpClient client{options};
                (void)client;
            }()),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsEmbeddedNullInUrl)
    {
        HttpClient client;
        constexpr char urlData[] = "http://example.com/\0hidden";
        const std::string url(urlData, sizeof(urlData) - 1);

        EXPECT_THROW(
            (void)client.get(url),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsInvalidTimeoutConfiguration)
    {
        HttpClientOptions options;
        options.connectTimeout = std::chrono::milliseconds{11000};

        EXPECT_THROW(
            ([&options] {
                HttpClient client{options};
                (void)client;
            }()),
            errors::Error
        );
    }

    TEST(HttpClientTest, RejectsEmptyAllowedContentTypeEntry)
    {
        HttpClientOptions options;
        options.allowedContentTypes = {"text/html", "   "};

        EXPECT_THROW(
            ([&options] {
                HttpClient client{options};
                (void)client;
            }()),
            errors::Error
        );
    }
} // namespace webscout::crawler
