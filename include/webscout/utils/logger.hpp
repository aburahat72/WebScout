
#pragma once

#include <atomic>
#include <string>
#include <string_view>

namespace webscout::utils
{

    enum class LogLevel
    {
        DEBUG = 0,
        INFO = 1,
        WARNING = 2,
        ERROR = 3
    };

    class Logger
    {
    public:
        // Logging methods
        static void debug(std::string_view message);
        static void info(std::string_view message);
        static void warning(std::string_view message);
        static void error(std::string_view message);

        // Configuration
        static void setLevel(LogLevel level);
        static LogLevel getLevel() noexcept;

    private:
        // Internal logging implementation
        static void log(LogLevel level, std::string_view message);

        // Timestamp generation
        static std::string getCurrentTimestamp();

        // Minimum logging level
        static std::atomic<LogLevel> minimumLevel;
    };

} // namespace webscout::utils
