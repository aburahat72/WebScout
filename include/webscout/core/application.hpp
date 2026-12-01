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
        int run(int argc, const char *const *argv) const;
    };
} // namespace webscout::core
