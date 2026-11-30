
#include "webscout/config/config.hpp"

namespace webscout::config
{

    bool Config::validate(std::string &errorMessage) const
    {
        if (requestTimeout.count() <= 0)
        {
            errorMessage = "Request timeout must be greater than zero.";
            return false;
        }

        if (maxConcurrentRequests == 0)
        {
            errorMessage = "Maximum concurrent requests must be greater than zero.";
            return false;
        }

        if (maxPages == 0)
        {
            errorMessage = "Maximum pages must be greater than zero.";
            return false;
        }

        if (userAgent.empty())
        {
            errorMessage = "User-Agent cannot be empty.";
            return false;
        }

        if (indexDirectory.empty())
        {
            errorMessage = "Index directory cannot be empty.";
            return false;
        }

        errorMessage.clear();
        return true;
    }

} // namespace webscout::config
