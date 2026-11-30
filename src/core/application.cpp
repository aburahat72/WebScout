#include "webscout/core/application.hpp"
#include "webscout/utils/logger.hpp"

namespace webscout::core
{

    int Application::run() const
    {
        using webscout::utils::Logger;
        using webscout::utils::LogLevel;

        Logger::setLevel(LogLevel::DEBUG);

        Logger::info("WebScout starting...");
        Logger::info("Core engine initialized.");

        Logger::info("WebScout shutting down...");

        return 0;
    }

} // namespace webscout::core
