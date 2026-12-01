#pragma once

namespace webscout::config
{
    struct Config;
}

namespace webscout::core
{
    class Application
    {
    public:
        int run() const;
        int run(const config::Config &config) const;
    };
} // namespace webscout::core
