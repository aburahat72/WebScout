#include "webscout/crawler/http_client.hpp"

#include "webscout/errors/error.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace webscout::crawler
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        struct CurlGlobal
        {
            CURLcode result{curl_global_init(CURL_GLOBAL_DEFAULT)};

            ~CurlGlobal()
            {
                if (result == CURLE_OK)
                {
                    curl_global_cleanup();
                }
            }
        };

        void ensureCurlInitialized()
        {
            static const CurlGlobal global;

            if (global.result != CURLE_OK)
            {
                throw Error(
                    ErrorCode::CRAWLER_INITIALIZATION_FAILED,
                    curl_easy_strerror(global.result)
                );
            }
        }

        struct TransferContext
        {
            HttpResponse response;

            std::size_t maxResponseBytes{0};
            std::size_t maxHeaderBytes{0};
            std::size_t receivedHeaderBytes{0};

            bool responseLimitExceeded{false};
            bool headerLimitExceeded{false};
            bool callbackFailed{false};
        };

        bool exceedsLimit(
            std::size_t current,
            std::size_t incoming,
            std::size_t maximum) noexcept
        {
            return current > maximum || incoming > maximum - current;
        }

        std::size_t writeCallback(
            char *data,
            std::size_t size,
            std::size_t count,
            void *userData) noexcept
        {
            auto *context = static_cast<TransferContext *>(userData);

            if (size != 0 &&
                count > std::numeric_limits<std::size_t>::max() / size)
            {
                context->callbackFailed = true;
                return 0;
            }

            const std::size_t bytes = size * count;

            if (exceedsLimit(
                    context->response.body.size(),
                    bytes,
                    context->maxResponseBytes))
            {
                context->responseLimitExceeded = true;
                return 0;
            }

            try
            {
                if (bytes != 0)
                {
                    context->response.body.append(data, bytes);
                }

                return bytes;
            }
            catch (...)
            {
                context->callbackFailed = true;
                return 0;
            }
        }

        std::size_t headerCallback(
            char *data,
            std::size_t size,
            std::size_t count,
            void *userData) noexcept
        {
            auto *context = static_cast<TransferContext *>(userData);

            if (size != 0 &&
                count > std::numeric_limits<std::size_t>::max() / size)
            {
                context->callbackFailed = true;
                return 0;
            }

            const std::size_t bytes = size * count;

            if (exceedsLimit(
                    context->receivedHeaderBytes,
                    bytes,
                    context->maxHeaderBytes))
            {
                context->headerLimitExceeded = true;
                return 0;
            }

            context->receivedHeaderBytes += bytes;

            try
            {
                const std::string_view line(data, bytes);

                // A new response block begins, for example, after a redirect.
                // Retain only the headers and body from the latest response.
                if (line.starts_with("HTTP/"))
                {
                    context->response.headers.clear();
                    context->response.body.clear();
                    return bytes;
                }

                const std::size_t separator = line.find(':');

                // Ignore empty lines, status metadata and malformed fields.
                if (separator == std::string_view::npos || separator == 0)
                {
                    return bytes;
                }

                const auto name = line.substr(0, separator);
                auto value = line.substr(separator + 1);

                const auto first = value.find_first_not_of(" \t\r\n");

                if (first == std::string_view::npos)
                {
                    value = {};
                }
                else
                {
                    value.remove_prefix(first);

                    const auto last = value.find_last_not_of(" \t\r\n");
                    value = value.substr(0, last + 1);
                }

                context->response.headers.push_back({
                    std::string(name),
                    std::string(value)
                });

                return bytes;
            }
            catch (...)
            {
                context->callbackFailed = true;
                return 0;
            }
        }

        template <typename Value>
        void setOption(CURL *handle, CURLoption option, Value value)
        {
            const CURLcode result = curl_easy_setopt(handle, option, value);

            if (result != CURLE_OK)
            {
                throw Error(
                    ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                    curl_easy_strerror(result)
                );
            }
        }

        ErrorCode mapCurlError(CURLcode code) noexcept
        {
            switch (code)
            {
                case CURLE_OPERATION_TIMEDOUT:
                    return ErrorCode::CRAWLER_REQUEST_TIMEOUT;

                case CURLE_URL_MALFORMAT:
                case CURLE_UNSUPPORTED_PROTOCOL:
                    return ErrorCode::CRAWLER_INVALID_URL;

                case CURLE_COULDNT_RESOLVE_HOST:
                case CURLE_COULDNT_CONNECT:
                case CURLE_SSL_CONNECT_ERROR:
                    return ErrorCode::CRAWLER_CONNECTION_FAILED;

                default:
                    return ErrorCode::CRAWLER_DOWNLOAD_FAILED;
            }
        }

        bool equalCaseInsensitive(
            std::string_view left,
            std::string_view right) noexcept
        {
            if (left.size() != right.size())
            {
                return false;
            }

            for (std::size_t i = 0; i < left.size(); ++i)
            {
                const auto a = static_cast<unsigned char>(left[i]);
                const auto b = static_cast<unsigned char>(right[i]);

                if (std::tolower(a) != std::tolower(b))
                {
                    return false;
                }
            }

            return true;
        }
    } // namespace

    std::optional<std::string_view>
    HttpResponse::getHeader(std::string_view name) const noexcept
    {
        for (const auto &header : headers)
        {
            if (equalCaseInsensitive(header.name, name))
            {
                return header.value;
            }
        }

        return std::nullopt;
    }

    HttpClient::HttpClient(HttpClientOptions options)
        : options_(std::move(options))
    {
        if (options_.requestTimeout.count() <= 0 ||
            options_.connectTimeout.count() <= 0 ||
            options_.connectTimeout > options_.requestTimeout ||
            options_.maxResponseBytes == 0 ||
            options_.maxResponseHeaderBytes == 0 ||
            options_.maxRedirects < 0 ||
            options_.userAgent.empty() ||
            options_.requestTimeout.count() >
                std::numeric_limits<long>::max() ||
            options_.connectTimeout.count() >
                std::numeric_limits<long>::max())
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Invalid HTTP client configuration."
            );
        }

        ensureCurlInitialized();
    }

    HttpResponse HttpClient::get(std::string_view url) const
    {
        if (url.empty() ||
            url.find_first_of("\r\n") != std::string_view::npos ||
            url.find('\0') != std::string_view::npos)
        {
            throw Error(
                ErrorCode::CRAWLER_INVALID_URL,
                "URL is empty or contains invalid characters."
            );
        }

        ensureCurlInitialized();

        using CurlHandle =
            std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

        CurlHandle handle(curl_easy_init(), &curl_easy_cleanup);

        if (!handle)
        {
            throw Error(
                ErrorCode::CRAWLER_INITIALIZATION_FAILED,
                "Failed to create CURL handle."
            );
        }

        TransferContext context;
        context.maxResponseBytes = options_.maxResponseBytes;
        context.maxHeaderBytes = options_.maxResponseHeaderBytes;

        const std::string urlString(url);
        std::array<char, CURL_ERROR_SIZE> errorBuffer{};

        setOption(handle.get(), CURLOPT_ERRORBUFFER, errorBuffer.data());
        setOption(handle.get(), CURLOPT_URL, urlString.c_str());
        setOption(handle.get(), CURLOPT_USERAGENT, options_.userAgent.c_str());

        setOption(handle.get(), CURLOPT_HTTPGET, 1L);
        setOption(handle.get(), CURLOPT_NOSIGNAL, 1L);

        setOption(
            handle.get(),
            CURLOPT_TIMEOUT_MS,
            static_cast<long>(options_.requestTimeout.count())
        );

        setOption(
            handle.get(),
            CURLOPT_CONNECTTIMEOUT_MS,
            static_cast<long>(options_.connectTimeout.count())
        );

        setOption(handle.get(), CURLOPT_FOLLOWLOCATION, 1L);
        setOption(handle.get(), CURLOPT_MAXREDIRS, options_.maxRedirects);

        setOption(handle.get(), CURLOPT_PROTOCOLS_STR, "http,https");
        setOption(handle.get(), CURLOPT_REDIR_PROTOCOLS_STR, "http,https");

        setOption(handle.get(), CURLOPT_SSL_VERIFYPEER, 1L);
        setOption(handle.get(), CURLOPT_SSL_VERIFYHOST, 2L);

        setOption(handle.get(), CURLOPT_ACCEPT_ENCODING, "");

        setOption(handle.get(), CURLOPT_WRITEFUNCTION, &writeCallback);
        setOption(handle.get(), CURLOPT_WRITEDATA, &context);

        setOption(handle.get(), CURLOPT_HEADERFUNCTION, &headerCallback);
        setOption(handle.get(), CURLOPT_HEADERDATA, &context);

        const CURLcode result = curl_easy_perform(handle.get());

        if (context.responseLimitExceeded)
        {
            throw Error(
                ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                "HTTP response exceeded the configured body-size limit."
            );
        }

        if (context.headerLimitExceeded)
        {
            throw Error(
                ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                "HTTP response exceeded the configured header-size limit."
            );
        }

        if (context.callbackFailed)
        {
            throw Error(
                ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                "Failed to process HTTP response data."
            );
        }

        if (result != CURLE_OK)
        {
            const std::string message =
                errorBuffer[0] != '\0'
                    ? errorBuffer.data()
                    : curl_easy_strerror(result);

            throw Error(mapCurlError(result), message);
        }

        const CURLcode statusResult = curl_easy_getinfo(
            handle.get(),
            CURLINFO_RESPONSE_CODE,
            &context.response.statusCode
        );

        if (statusResult != CURLE_OK)
        {
            throw Error(
                ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                "Failed to retrieve HTTP response status."
            );
        }

        char *effectiveUrl = nullptr;

        if (curl_easy_getinfo(
                handle.get(),
                CURLINFO_EFFECTIVE_URL,
                &effectiveUrl) == CURLE_OK &&
            effectiveUrl != nullptr)
        {
            context.response.effectiveUrl = effectiveUrl;
        }

        return std::move(context.response);
    }

} // namespace webscout::crawler
