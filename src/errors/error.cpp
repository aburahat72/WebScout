
#include "webscout/errors/error.hpp"

#include "webscout/utils/logger.hpp"

#include <utility>

namespace webscout::errors
{

    // ============================================================
    // Error Code Names
    // ============================================================

    namespace
    {

        const char *errorCodeToString(ErrorCode code) noexcept
        {

            switch (code)
            {

            // General errors
            case ErrorCode::UNKNOWN_ERROR:
                return "UNKNOWN_ERROR";

            case ErrorCode::INVALID_ARGUMENT:
                return "INVALID_ARGUMENT";

            case ErrorCode::OPERATION_FAILED:
                return "OPERATION_FAILED";

            // Application errors
            case ErrorCode::APPLICATION_INITIALIZATION_FAILED:
                return "APPLICATION_INITIALIZATION_FAILED";

            case ErrorCode::APPLICATION_SHUTDOWN_FAILED:
                return "APPLICATION_SHUTDOWN_FAILED";

            // Configuration errors
            case ErrorCode::CONFIGURATION_NOT_FOUND:
                return "CONFIGURATION_NOT_FOUND";

            case ErrorCode::CONFIGURATION_INVALID:
                return "CONFIGURATION_INVALID";

            case ErrorCode::CONFIGURATION_LOAD_FAILED:
                return "CONFIGURATION_LOAD_FAILED";

            // Crawler errors
            case ErrorCode::CRAWLER_INITIALIZATION_FAILED:
                return "CRAWLER_INITIALIZATION_FAILED";

            case ErrorCode::CRAWLER_CONNECTION_FAILED:
                return "CRAWLER_CONNECTION_FAILED";

            case ErrorCode::CRAWLER_REQUEST_TIMEOUT:
                return "CRAWLER_REQUEST_TIMEOUT";

            case ErrorCode::CRAWLER_INVALID_URL:
                return "CRAWLER_INVALID_URL";

            case ErrorCode::CRAWLER_DOWNLOAD_FAILED:
                return "CRAWLER_DOWNLOAD_FAILED";

            case ErrorCode::CRAWLER_ROBOTS_DENIED:
                return "CRAWLER_ROBOTS_DENIED";

            // HTML errors
            case ErrorCode::HTML_PARSING_FAILED:
                return "HTML_PARSING_FAILED";

            case ErrorCode::HTML_DOCUMENT_EMPTY:
                return "HTML_DOCUMENT_EMPTY";

            case ErrorCode::HTML_INVALID_ENCODING:
                return "HTML_INVALID_ENCODING";

            // Indexing errors
            case ErrorCode::INDEX_INITIALIZATION_FAILED:
                return "INDEX_INITIALIZATION_FAILED";

            case ErrorCode::INDEX_DOCUMENT_FAILED:
                return "INDEX_DOCUMENT_FAILED";

            case ErrorCode::INDEX_TOKENIZATION_FAILED:
                return "INDEX_TOKENIZATION_FAILED";

            case ErrorCode::INDEX_WRITE_FAILED:
                return "INDEX_WRITE_FAILED";

            case ErrorCode::INDEX_CORRUPTED:
                return "INDEX_CORRUPTED";

            // Storage errors
            case ErrorCode::STORAGE_INITIALIZATION_FAILED:
                return "STORAGE_INITIALIZATION_FAILED";

            case ErrorCode::STORAGE_FILE_NOT_FOUND:
                return "STORAGE_FILE_NOT_FOUND";

            case ErrorCode::STORAGE_READ_FAILED:
                return "STORAGE_READ_FAILED";

            case ErrorCode::STORAGE_WRITE_FAILED:
                return "STORAGE_WRITE_FAILED";

            case ErrorCode::STORAGE_CORRUPTED:
                return "STORAGE_CORRUPTED";

            // Search errors
            case ErrorCode::SEARCH_INITIALIZATION_FAILED:
                return "SEARCH_INITIALIZATION_FAILED";

            case ErrorCode::SEARCH_INVALID_QUERY:
                return "SEARCH_INVALID_QUERY";

            case ErrorCode::SEARCH_EXECUTION_FAILED:
                return "SEARCH_EXECUTION_FAILED";

            case ErrorCode::SEARCH_NO_RESULTS:
                return "SEARCH_NO_RESULTS";

            // Memory errors
            case ErrorCode::MEMORY_ALLOCATION_FAILED:
                return "MEMORY_ALLOCATION_FAILED";

            case ErrorCode::MEMORY_LIMIT_EXCEEDED:
                return "MEMORY_LIMIT_EXCEEDED";
            }

            return "UNRECOGNIZED_ERROR_CODE";
        }

    } // namespace

    // ============================================================
    // Constructor
    // ============================================================

    Error::Error(ErrorCode code, std::string message)
        : code_(code),
          message_(std::move(message))
    {
    }

    // ============================================================
    // Exception Interface
    // ============================================================

    const char *Error::what() const noexcept
    {
        return message_.c_str();
    }

    // ============================================================
    // Error Information
    // ============================================================

    ErrorCode Error::code() const noexcept
    {
        return code_;
    }

    const char *Error::codeName() const noexcept
    {
        return errorCodeToString(code_);
    }

    std::string Error::toString() const
    {

        return std::string("[") +
               codeName() +
               "] " +
               message_;
    }

    // ============================================================
    // Logger Integration
    // ============================================================

    void Error::log() const
    {
        utils::Logger::error(toString());
    }

} // namespace webscout::errors
