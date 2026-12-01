#include "webscout/core/application.hpp"

#include "webscout/config/config.hpp"
#include "webscout/errors/error.hpp"
#include "webscout/utils/logger.hpp"

#include <cstdlib>

namespace webscout::core
{
    int Application::run() const
    {
        const config::Config config;
        return run(config);
    }

    int Application::run(const config::Config &config) const
    {
        using errors::Error;
        using errors::ErrorCode;
        using utils::Logger;

        std::string errorMessage;

        if (!config.validate(errorMessage))
        {
            Error(ErrorCode::CONFIGURATION_INVALID, errorMessage).log();
            return EXIT_FAILURE;
        }

        Logger::setLevel(config.logLevel);

        Logger::info("WebScout starting...");
        Logger::info("Configuration validated successfully.");
        Logger::info("Core engine initialized.");

        Logger::info("WebScout shutting down...");

        return EXIT_SUCCESS;
    }

} // namespace webscout::core
