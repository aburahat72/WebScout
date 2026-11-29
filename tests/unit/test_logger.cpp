
#include "webscout/utils/logger.hpp"

#include <gtest/gtest.h>

#include <iostream>
#include <sstream>
#include <string>

using webscout::utils::Logger;
using webscout::utils::LogLevel;

TEST(LoggerTest, FiltersMessagesBelowMinimumLevel)
{
    std::ostringstream capturedOutput;
    std::ostringstream capturedError;

    std::streambuf *originalOutput = std::cout.rdbuf();
    std::streambuf *originalError = std::cerr.rdbuf();

    const LogLevel originalLevel = Logger::getLevel();

    std::cout.rdbuf(capturedOutput.rdbuf());
    std::cerr.rdbuf(capturedError.rdbuf());

    Logger::setLevel(LogLevel::WARNING);

    Logger::debug("Debug message");
    Logger::info("Info message");
    Logger::warning("Warning message");
    Logger::error("Error message");

    // Restore streams and logger configuration.
    std::cout.rdbuf(originalOutput);
    std::cerr.rdbuf(originalError);

    Logger::setLevel(originalLevel);

    const std::string output = capturedOutput.str();
    const std::string errorOutput = capturedError.str();

    EXPECT_EQ(output.find("Debug message"), std::string::npos);
    EXPECT_EQ(output.find("Info message"), std::string::npos);

    EXPECT_NE(output.find("Warning message"), std::string::npos);
    EXPECT_NE(errorOutput.find("Error message"), std::string::npos);
}
