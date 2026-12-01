#include "webscout/crawler/http_client.hpp"

#include "webscout/errors/error.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <limits>
#include <memory>
#include <mutex>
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
            const std::vector<std::string> *allowedContentTypes{nullptr};
            long currentStatusCode{0};

            bool responseLimitExceeded{false};
            bool headerLimitExceeded{false};
            bool disallowedContentType{false};
            bool callbackFailed{false};
        };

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

        bool equalCaseInsensitive(
            std::string_view left,
            std::string_view right) noexcept;

        long parseStatusLineCode(std::string_view line) noexcept
        {
            const std::size_t space = line.find(' ');

            if (space == std::string_view::npos)
            {
                return 0;
            }

            const std::string_view rest = trimAscii(line.substr(space + 1));
            long code = 0;
            const auto [ptr, ec] =
                std::from_chars(rest.data(), rest.data() + rest.size(), code);

            if (ec != std::errc{} || ptr == rest.data())
            {
                return 0;
            }

            return code;
        }

        bool isAllowedContentType(
            std::string_view headerValue,
            const std::vector<std::string> &allowedTypes) noexcept
        {
            const std::size_t semicolon = headerValue.find(';');
            const std::string_view mediaType = trimAscii(
                semicolon == std::string_view::npos
                    ? headerValue
                    : headerValue.substr(0, semicolon));

            if (mediaType.empty())
            {
                return false;
            }

            for (const auto &allowed : allowedTypes)
            {
                const std::string_view pattern = trimAscii(allowed);

                if (pattern.size() >= 2 &&
                    pattern.substr(pattern.size() - 2) == "/*")
                {
                    const std::string_view prefix =
                        pattern.substr(0, pattern.size() - 1);

                    if (mediaType.size() >= prefix.size() &&
                        equalCaseInsensitive(
                            mediaType.substr(0, prefix.size()),
                            prefix))
                    {
                        return true;
                    }
                }
                else if (equalCaseInsensitive(mediaType, pattern))
                {
                    return true;
                }
            }

            return false;
        }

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
                    context->currentStatusCode = parseStatusLineCode(line);
                    context->response.headers.clear();
                    context->response.body.clear();
                    return bytes;
                }

                // End of current header block: enforce Content-Type policy
                // before downloading the body of a non-redirect response.
                if (trimAscii(line).empty())
                {
                    const bool isIntermediate =
                        (context->currentStatusCode >= 100 &&
                         context->currentStatusCode < 200) ||
                        (context->currentStatusCode >= 300 &&
                         context->currentStatusCode < 400);

                    if (!isIntermediate &&
                        context->allowedContentTypes != nullptr &&
                        !context->allowedContentTypes->empty())
                    {
                        const auto contentType =
                            context->response.getHeader("content-type");

                        if (!contentType.has_value() ||
                            !isAllowedContentType(
                                *contentType,
                                *context->allowedContentTypes))
                        {
                            context->disallowedContentType = true;
                            return 0;
                        }
                    }

                    return bytes;
                }

                const std::size_t separator = line.find(':');

                // Ignore empty lines, status metadata and malformed fields.
                if (separator == std::string_view::npos || separator == 0)
                {
                    return bytes;
                }

                const auto name = line.substr(0, separator);
                const auto value = trimAscii(line.substr(separator + 1));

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

    struct HttpClient::HandlePool
    {
        static constexpr std::size_t MaxPooledHandles = 16;

        HandlePool()
        {
            ensureCurlInitialized();
        }

        ~HandlePool()
        {
            for (CURL *handle : handles)
            {
                curl_easy_cleanup(handle);
            }
        }

        CURL *acquire()
        {
            {
                std::lock_guard<std::mutex> lock(mutex);

                if (!handles.empty())
                {
                    CURL *handle = handles.back();
                    handles.pop_back();
                    curl_easy_reset(handle);
                    return handle;
                }
            }

            return curl_easy_init();
        }

        void release(CURL *handle) noexcept
        {
            if (handle == nullptr)
            {
                return;
            }

            curl_easy_reset(handle);

            try
            {
                std::lock_guard<std::mutex> lock(mutex);

                if (handles.size() < MaxPooledHandles)
                {
                    handles.push_back(handle);
                    return;
                }
            }
            catch (...)
            {
                // Fall through and destroy handle on failure.
            }

            curl_easy_cleanup(handle);
        }

        std::mutex mutex;
        std::vector<CURL *> handles;
    };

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

        for (const auto &contentType : options_.allowedContentTypes)
        {
            if (trimAscii(contentType).empty())
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Allowed Content-Type entries cannot be empty."
                );
            }
        }

        ensureCurlInitialized();
        handlePool_ = std::make_shared<HandlePool>();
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

        struct PooledHandle
        {
            HandlePool &pool;
            CURL *handle{nullptr};

            ~PooledHandle()
            {
                pool.release(handle);
            }
        };

        PooledHandle handle{*handlePool_, handlePool_->acquire()};

        if (handle.handle == nullptr)
        {
            throw Error(
                ErrorCode::CRAWLER_INITIALIZATION_FAILED,
                "Failed to create CURL handle."
            );
        }

        TransferContext context;
        context.maxResponseBytes = options_.maxResponseBytes;
        context.maxHeaderBytes = options_.maxResponseHeaderBytes;
        context.allowedContentTypes = &options_.allowedContentTypes;

        const std::string urlString(url);
        std::array<char, CURL_ERROR_SIZE> errorBuffer{};

        setOption(handle.handle, CURLOPT_ERRORBUFFER, errorBuffer.data());
        setOption(handle.handle, CURLOPT_URL, urlString.c_str());
        setOption(handle.handle, CURLOPT_USERAGENT, options_.userAgent.c_str());

        setOption(handle.handle, CURLOPT_HTTPGET, 1L);
        setOption(handle.handle, CURLOPT_NOSIGNAL, 1L);

        setOption(
            handle.handle,
            CURLOPT_TIMEOUT_MS,
            static_cast<long>(options_.requestTimeout.count())
        );

        setOption(
            handle.handle,
            CURLOPT_CONNECTTIMEOUT_MS,
            static_cast<long>(options_.connectTimeout.count())
        );

        setOption(handle.handle, CURLOPT_FOLLOWLOCATION, 1L);
        setOption(handle.handle, CURLOPT_MAXREDIRS, options_.maxRedirects);

        setOption(handle.handle, CURLOPT_PROTOCOLS_STR, "http,https");
        setOption(handle.handle, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");

        setOption(handle.handle, CURLOPT_SSL_VERIFYPEER, 1L);
        setOption(handle.handle, CURLOPT_SSL_VERIFYHOST, 2L);

        setOption(handle.handle, CURLOPT_ACCEPT_ENCODING, "");

        setOption(handle.handle, CURLOPT_WRITEFUNCTION, &writeCallback);
        setOption(handle.handle, CURLOPT_WRITEDATA, &context);

        setOption(handle.handle, CURLOPT_HEADERFUNCTION, &headerCallback);
        setOption(handle.handle, CURLOPT_HEADERDATA, &context);

        const CURLcode result = curl_easy_perform(handle.handle);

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

        if (context.disallowedContentType)
        {
            throw Error(
                ErrorCode::CRAWLER_DOWNLOAD_FAILED,
                "HTTP response Content-Type is not allowed."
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
            handle.handle,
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
                handle.handle,
                CURLINFO_EFFECTIVE_URL,
                &effectiveUrl) == CURLE_OK &&
            effectiveUrl != nullptr)
        {
            context.response.effectiveUrl = effectiveUrl;
        }

        return std::move(context.response);
    }

    HttpResponse HttpClient::get(const Url &url) const
    {
        if (url.empty())
        {
            throw Error(
                ErrorCode::CRAWLER_INVALID_URL,
                "URL cannot be empty."
            );
        }

        return get(url.toString());
    }

} // namespace webscout::crawler
