
#include "webscout/errors/error.hpp"

#include <gtest/gtest.h>

#include <string>

using webscout::errors::Error;
using webscout::errors::ErrorCode;

TEST(ErrorTest, PreservesErrorCode)
{
    Error error(
        ErrorCode::CRAWLER_CONNECTION_FAILED,
        "Connection failed");

    EXPECT_EQ(error.code(), ErrorCode::CRAWLER_CONNECTION_FAILED);
}

TEST(ErrorTest, ReturnsCorrectErrorMessage)
{
    Error error(
        ErrorCode::INVALID_ARGUMENT,
        "Invalid input");

    EXPECT_STREQ(error.what(), "Invalid input");
}

TEST(ErrorTest, ReturnsCorrectErrorCodeName)
{
    Error error(
        ErrorCode::CRAWLER_CONNECTION_FAILED,
        "Connection failed");

    EXPECT_STREQ(error.codeName(), "CRAWLER_CONNECTION_FAILED");
}

TEST(ErrorTest, FormatsErrorString)
{
    Error error(
        ErrorCode::INVALID_ARGUMENT,
        "Invalid input");

    const std::string result = error.toString();

    EXPECT_NE(result.find("INVALID_ARGUMENT"), std::string::npos);
    EXPECT_NE(result.find("Invalid input"), std::string::npos);
}
