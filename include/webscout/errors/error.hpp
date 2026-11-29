
#pragma once

#include "webscout/errors/error_code.hpp"

#include <exception>
#include <string>

namespace webscout::errors
{

    class Error : public std::exception
    {
    public:
        Error(ErrorCode code, std::string message);

        // Returns the error message.
        const char *what() const noexcept override;

        // Returns the standardized error code.
        ErrorCode code() const noexcept;

        // Returns the readable error code name.
        const char *codeName() const noexcept;

        // Returns the formatted error information.
        std::string toString() const;

        // Explicitly sends the error to WebScout Logger.
        void log() const;

    private:
        ErrorCode code_;
        std::string message_;
    };

} // namespace webscout::errors
