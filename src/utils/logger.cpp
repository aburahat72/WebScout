
#include "webscout/utils/logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>

namespace webscout::utils
{

    namespace
    {

        // Protects console output from concurrent threads.
        std::mutex logMutex;

        // Converts log levels into readable strings.
        const char *levelToString(LogLevel level) noexcept
        {

            switch (level)
            {
            case LogLevel::DEBUG:
                return "DEBUG";

            case LogLevel::INFO:
                return "INFO";

            case LogLevel::WARNING:
                return "WARNING";

            case LogLevel::ERROR:
                return "ERROR";
            }

            return "UNKNOWN";
        }

    } // namespace

    // Default minimum logging level.
    std::atomic<LogLevel> Logger::minimumLevel{LogLevel::DEBUG};

    // ============================================================
    // Public Logging Methods
    // ============================================================

    void Logger::debug(std::string_view message)
    {
        log(LogLevel::DEBUG, message);
    }

    void Logger::info(std::string_view message)
    {
        log(LogLevel::INFO, message);
    }

    void Logger::warning(std::string_view message)
    {
        log(LogLevel::WARNING, message);
    }

    void Logger::error(std::string_view message)
    {
        log(LogLevel::ERROR, message);
    }

    // ============================================================
    // Logging Configuration
    // ============================================================

    void Logger::setLevel(LogLevel level)
    {
        minimumLevel.store(level, std::memory_order_relaxed);
    }

    LogLevel Logger::getLevel() noexcept
    {
        return minimumLevel.load(std::memory_order_relaxed);
    }

    // ============================================================
    // Core Logging Implementation
    // ============================================================

    void Logger::log(LogLevel level, std::string_view message)
    {

        // Ignore messages below the configured minimum level.
        if (static_cast<int>(level) <
            static_cast<int>(getLevel()))
        {
            return;
        }

        // Prevent multiple threads from mixing log output.
        std::lock_guard<std::mutex> lock(logMutex);

        std::ostream &output =
            (level == LogLevel::ERROR) ? std::cerr : std::cout;

        output << "["
               << getCurrentTimestamp()
               << "] ["
               << levelToString(level)
               << "] "
               << message
               << '\n';
    }

    // ============================================================
    // Timestamp Generation
    // ============================================================

    std::string Logger::getCurrentTimestamp()
    {

        const auto now = std::chrono::system_clock::now();

        const std::time_t currentTime =
            std::chrono::system_clock::to_time_t(now);

        std::tm localTime{};

#ifdef _WIN32
        localtime_s(&localTime, &currentTime);
#else
        localtime_r(&currentTime, &localTime);
#endif

        std::ostringstream stream;

        stream << std::put_time(
            &localTime,
            "%Y-%m-%d %H:%M:%S");

        return stream.str();
    }

} // namespace webscout::utils
