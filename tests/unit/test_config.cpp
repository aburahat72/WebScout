
#include "webscout/config/config.hpp"

#include <gtest/gtest.h>

#include <string>

namespace webscout::config
{

    TEST(ConfigTest, AcceptsDefaultConfiguration)
    {
        Config config;
        std::string errorMessage;

        EXPECT_TRUE(config.validate(errorMessage));
        EXPECT_TRUE(errorMessage.empty());
    }

    TEST(ConfigTest, RejectsZeroRequestTimeout)
    {
        Config config;
        config.requestTimeout = std::chrono::seconds{0};

        std::string errorMessage;

        EXPECT_FALSE(config.validate(errorMessage));
        EXPECT_EQ(errorMessage,
                  "Request timeout must be greater than zero.");
    }

    TEST(ConfigTest, RejectsZeroConcurrentRequests)
    {
        Config config;
        config.maxConcurrentRequests = 0;

        std::string errorMessage;

        EXPECT_FALSE(config.validate(errorMessage));
        EXPECT_EQ(errorMessage,
                  "Maximum concurrent requests must be greater than zero.");
    }

    TEST(ConfigTest, RejectsZeroMaximumPages)
    {
        Config config;
        config.maxPages = 0;

        std::string errorMessage;

        EXPECT_FALSE(config.validate(errorMessage));
        EXPECT_EQ(errorMessage,
                  "Maximum pages must be greater than zero.");
    }

    TEST(ConfigTest, RejectsEmptyUserAgent)
    {
        Config config;
        config.userAgent.clear();

        std::string errorMessage;

        EXPECT_FALSE(config.validate(errorMessage));
        EXPECT_EQ(errorMessage, "User-Agent cannot be empty.");
    }

    TEST(ConfigTest, RejectsEmptyIndexDirectory)
    {
        Config config;
        config.indexDirectory.clear();

        std::string errorMessage;

        EXPECT_FALSE(config.validate(errorMessage));
        EXPECT_EQ(errorMessage, "Index directory cannot be empty.");
    }

    TEST(ConfigTest, ClearsPreviousErrorOnSuccessfulValidation)
    {
        Config config;
        std::string errorMessage = "Previous error";

        EXPECT_TRUE(config.validate(errorMessage));
        EXPECT_TRUE(errorMessage.empty());
    }

} // namespace webscout::config
