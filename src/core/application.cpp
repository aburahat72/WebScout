
#include "webscout/core/application.hpp"
#include "webscout/errors/error.hpp"
#include "webscout/utils/logger.hpp"

namespace webscout::core
{

    int Application::run() const
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;
        using webscout::utils::Logger;
        using webscout::utils::LogLevel;

        Logger::setLevel(LogLevel::DEBUG);

        Logger::info("WebScout starting...");
        Logger::info("Core engine initialized.");

        try
        {
            throw Error(
                ErrorCode::CRAWLER_CONNECTION_FAILED,
                "Unable to connect to the requested webpage.");
        }
        catch (const Error &error)
        {
            error.log();
        }

        Logger::info("Application continues running.");

        return 0;
    }

} // namespace webscout::core
