#include "webscout/config/config.hpp"
#include "webscout/core/application.hpp"
#include "webscout/utils/logger.hpp"

#include <gtest/gtest.h>

#include <cstdlib>

namespace webscout::core
{
    TEST(ApplicationTest, StartsSuccessfullyWithDefaultConfiguration)
    {
        Application application;

        EXPECT_EQ(application.run(), EXIT_SUCCESS);
    }

    TEST(ApplicationTest, RejectsInvalidConfiguration)
    {
        Application application;
        config::Config config;

        config.maxPages = 0;

        EXPECT_EQ(application.run(config), EXIT_FAILURE);
    }

    TEST(ApplicationTest, RespectsConfiguredLogLevel)
    {
        Application application;
        config::Config config;

        config.logLevel = utils::LogLevel::ERROR;

        EXPECT_EQ(application.run(config), EXIT_SUCCESS);
    }
} // namespace webscout::core
