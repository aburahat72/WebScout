
#pragma once

#include "webscout/utils/logger.hpp"

#include <chrono>
#include <cstddef>
#include <string>

namespace webscout::config
{

    struct Config
    {
        // HTTP crawler settings
        std::chrono::seconds requestTimeout{10};
        std::size_t maxConcurrentRequests{5};
        std::size_t maxPages{100};
        std::string userAgent{"WebScout/0.1.0"};

        // Application settings
        utils::LogLevel logLevel{utils::LogLevel::DEBUG};
        std::string indexDirectory{"data/index"};

        [[nodiscard]] bool validate(std::string &errorMessage) const;
    };

} // namespace webscout::config
