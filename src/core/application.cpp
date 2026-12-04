#include "webscout/core/application.hpp"

#include "webscout/config/config.hpp"
#include "webscout/crawler/crawler.hpp"
#include "webscout/crawler/url.hpp"
#include "webscout/errors/error.hpp"
#include "webscout/indexer/inverted_index.hpp"
#include "webscout/indexer/tokenizer.hpp"
#include "webscout/search/query_engine.hpp"
#include "webscout/utils/logger.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::core
{
    namespace
    {
        using errors::Error;
        using errors::ErrorCode;
        using utils::Logger;
        using utils::LogLevel;

        void printUsage(std::ostream &out)
        {
            out << "WebScout C++20 Search Engine\n\n"
                << "Usage:\n"
                << "  webscout                          Run default core initialization\n"
                << "  webscout crawl <url>... [options] Crawl seed URLs into a CrawlStore\n"
                << "  webscout index [options]          Build DocumentStore + InvertedIndex\n"
                << "  webscout search <query> [options] Search the built index\n"
                << "  webscout --help                   Show this help message\n\n"
                << "Common options:\n"
                << "  --index-dir <dir>                 Index directory (default: data/index)\n"
                << "  --log-level <debug|info|warning|error>\n\n"
                << "Crawl options:\n"
                << "  --output <file>                   Crawl store output (.wscr)\n"
                << "  --max-pages <N>                   Maximum pages to fetch (default: 100)\n"
                << "  --max-depth <N>                   Maximum link depth (default: 5)\n"
                << "  --threads <N>                     Worker threads (default: 5)\n"
                << "  --delay-ms <N>                    Per-host politeness delay ms (default: 200)\n"
                << "  --timeout-s <N>                   Request timeout seconds (default: 10)\n"
                << "  --user-agent <str>                Crawler User-Agent\n"
                << "  --same-origin                     Stay on seed origin(s) only\n"
                << "  --ignore-robots                   Ignore robots.txt rules\n"
                << "  --auto-index                      Build index immediately after crawl\n\n"
                << "Index options:\n"
                << "  --input <file>                    Crawl store input (default: <index-dir>/crawl.wscr)\n"
                << "  --memory-mb <N>                   Segment flush budget in MiB (default: 64)\n"
                << "  --stem                            Enable Porter stemming\n"
                << "  --no-stopwords                    Filter common English stop words\n\n"
                << "Search options:\n"
                << "  --limit <N>                       Max results to return (default: 10)\n"
                << "  --offset <N>                      Result pagination offset (default: 0)\n"
                << "  --or                              Use OR instead of AND across terms\n"
                << "  --stem                            Match stemmed index\n"
                << "  --no-stopwords                    Filter stop words in query\n"
                << "  --highlight                       Wrap matched terms with [...]\n"
                << "  --json                            Output search results as JSON\n";
        }

        bool parseSizeValue(std::string_view text, std::size_t &out) noexcept
        {
            if (text.empty())
            {
                return false;
            }

            std::size_t value = 0;
            const auto [ptr, ec] = std::from_chars(
                text.data(), text.data() + text.size(), value);

            if (ec != std::errc{} || ptr != text.data() + text.size())
            {
                return false;
            }

            out = value;
            return true;
        }

        bool parseLogLevel(std::string_view text, LogLevel &level) noexcept
        {
            if (text == "debug" || text == "DEBUG")
            {
                level = LogLevel::DEBUG;
                return true;
            }

            if (text == "info" || text == "INFO")
            {
                level = LogLevel::INFO;
                return true;
            }

            if (text == "warning" || text == "WARNING")
            {
                level = LogLevel::WARNING;
                return true;
            }

            if (text == "error" || text == "ERROR")
            {
                level = LogLevel::ERROR;
                return true;
            }

            return false;
        }

        std::string requireValue(
            int &index,
            int argc,
            const char *const *argv,
            std::string_view flag)
        {
            if (index + 1 >= argc)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Missing value for option: " + std::string(flag));
            }

            return argv[++index];
        }

        std::string escapeJson(std::string_view value)
        {
            std::string out;
            out.reserve(value.size() + 8U);

            for (unsigned char ch : value)
            {
                switch (ch)
                {
                case '"':
                    out.append("\\\"");
                    break;
                case '\\':
                    out.append("\\\\");
                    break;
                case '\b':
                    out.append("\\b");
                    break;
                case '\f':
                    out.append("\\f");
                    break;
                case '\n':
                    out.append("\\n");
                    break;
                case '\r':
                    out.append("\\r");
                    break;
                case '\t':
                    out.append("\\t");
                    break;
                default:
                    if (ch < 0x20U)
                    {
                        std::ostringstream hex;
                        hex << "\\u" << std::hex << std::setw(4)
                            << std::setfill('0')
                            << static_cast<unsigned int>(ch);
                        out.append(hex.str());
                    }
                    else
                    {
                        out.push_back(static_cast<char>(ch));
                    }
                    break;
                }
            }

            return out;
        }

        int runCrawlCommand(int argc, const char *const *argv)
        {
            config::Config cfg;
            std::filesystem::path outputPath;
            std::size_t maxDepth = 5;
            std::size_t delayMs = 200;
            bool sameOrigin = false;
            bool ignoreRobots = false;
            bool autoIndex = false;
            bool stem = false;
            bool noStopWords = false;
            std::vector<crawler::Url> seeds;

            for (int i = 2; i < argc; ++i)
            {
                const std::string_view arg = argv[i];

                if (arg == "--help" || arg == "-h")
                {
                    printUsage(std::cout);
                    return EXIT_SUCCESS;
                }
                else if (arg == "--output")
                {
                    outputPath = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--index-dir")
                {
                    cfg.indexDirectory = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--max-pages")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, cfg.maxPages))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --max-pages value: " + val);
                    }
                }
                else if (arg == "--max-depth")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, maxDepth))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --max-depth value: " + val);
                    }
                }
                else if (arg == "--threads")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, cfg.maxConcurrentRequests))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --threads value: " + val);
                    }
                }
                else if (arg == "--delay-ms")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, delayMs))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --delay-ms value: " + val);
                    }
                }
                else if (arg == "--timeout-s")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    std::size_t secs = 0;
                    if (!parseSizeValue(val, secs) ||
                        secs == 0 ||
                        secs > static_cast<std::size_t>(
                                   std::numeric_limits<
                                       std::chrono::seconds::rep>::max()))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --timeout-s value: " + val);
                    }
                    cfg.requestTimeout = std::chrono::seconds{
                        static_cast<std::chrono::seconds::rep>(secs)};
                }
                else if (arg == "--user-agent")
                {
                    cfg.userAgent = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--log-level")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseLogLevel(val, cfg.logLevel))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --log-level value: " + val);
                    }
                }
                else if (arg == "--same-origin")
                {
                    sameOrigin = true;
                }
                else if (arg == "--ignore-robots")
                {
                    ignoreRobots = true;
                }
                else if (arg == "--auto-index")
                {
                    autoIndex = true;
                }
                else if (arg == "--stem")
                {
                    stem = true;
                }
                else if (arg == "--no-stopwords")
                {
                    noStopWords = true;
                }
                else if (arg.starts_with("--"))
                {
                    throw Error(
                        ErrorCode::INVALID_ARGUMENT,
                        "Unknown crawl option: " + std::string(arg));
                }
                else
                {
                    seeds.push_back(crawler::Url::parse(arg));
                }
            }

            if (seeds.empty())
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "crawl command requires at least one seed URL.");
            }

            std::string errorMessage;
            if (!cfg.validate(errorMessage))
            {
                throw Error(ErrorCode::CONFIGURATION_INVALID, errorMessage);
            }

            Logger::setLevel(cfg.logLevel);

            if (outputPath.empty())
            {
                outputPath =
                    std::filesystem::path(cfg.indexDirectory) / "crawl.wscr";
            }

            crawler::CrawlerOptions opts =
                crawler::CrawlerOptions::fromConfig(cfg);
            opts.maxDepth = maxDepth;
            opts.defaultHostDelay = std::chrono::milliseconds{delayMs};
            opts.sameOriginOnly = sameOrigin;
            opts.respectRobotsTxt = !ignoreRobots;

            crawler::Crawler crawler(opts);
            const crawler::CrawlStats stats =
                crawler.crawlToStore(seeds, outputPath);

            std::cout << "Crawl complete:\n"
                      << "  Pages fetched:  " << stats.pagesFetched << '\n'
                      << "  Pages failed:   " << stats.pagesFailed << '\n'
                      << "  Robots skipped: " << stats.pagesSkippedRobots << '\n'
                      << "  Links enqueued: " << stats.linksEnqueued << '\n'
                      << "  Store path:     " << outputPath.string() << '\n';

            if (autoIndex)
            {
                indexer::TokenizerOptions tokOpts;
                tokOpts.enableStemming = stem;
                tokOpts.removeStopWords = noStopWords;

                const indexer::IndexBuildStats idxStats =
                    indexer::buildIndexFromCrawlStore(
                        outputPath,
                        cfg.indexDirectory,
                        indexer::Tokenizer(tokOpts));

                std::cout << "Index complete:\n"
                          << "  Documents:      " << idxStats.documentsIndexed << '\n'
                          << "  Unique terms:   " << idxStats.uniqueTerms << '\n'
                          << "  Total postings: " << idxStats.totalPostings << '\n';
            }

            return EXIT_SUCCESS;
        }

        int runIndexCommand(int argc, const char *const *argv)
        {
            config::Config cfg;
            std::filesystem::path inputPath;
            std::size_t memoryMb = 64;
            bool stem = false;
            bool noStopWords = false;

            for (int i = 2; i < argc; ++i)
            {
                const std::string_view arg = argv[i];

                if (arg == "--help" || arg == "-h")
                {
                    printUsage(std::cout);
                    return EXIT_SUCCESS;
                }
                else if (arg == "--input")
                {
                    inputPath = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--index-dir")
                {
                    cfg.indexDirectory = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--memory-mb")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, memoryMb) || memoryMb == 0)
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --memory-mb value: " + val);
                    }
                }
                else if (arg == "--stem")
                {
                    stem = true;
                }
                else if (arg == "--no-stopwords")
                {
                    noStopWords = true;
                }
                else if (arg == "--log-level")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseLogLevel(val, cfg.logLevel))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --log-level value: " + val);
                    }
                }
                else
                {
                    throw Error(
                        ErrorCode::INVALID_ARGUMENT,
                        "Unknown index option: " + std::string(arg));
                }
            }

            std::string errorMessage;
            if (!cfg.validate(errorMessage))
            {
                throw Error(ErrorCode::CONFIGURATION_INVALID, errorMessage);
            }

            Logger::setLevel(cfg.logLevel);

            if (inputPath.empty())
            {
                inputPath =
                    std::filesystem::path(cfg.indexDirectory) / "crawl.wscr";
            }

            indexer::TokenizerOptions tokOpts;
            tokOpts.enableStemming = stem;
            tokOpts.removeStopWords = noStopWords;

            indexer::InvertedIndexWriterOptions idxOpts;
            idxOpts.memoryBudgetBytes = memoryMb * 1024U * 1024U;

            const indexer::IndexBuildStats stats =
                indexer::buildIndexFromCrawlStore(
                    inputPath,
                    cfg.indexDirectory,
                    indexer::Tokenizer(tokOpts),
                    idxOpts);

            std::cout << "Index built:\n"
                      << "  Documents:      " << stats.documentsIndexed << '\n'
                      << "  Unique terms:   " << stats.uniqueTerms << '\n'
                      << "  Total postings: " << stats.totalPostings << '\n'
                      << "  Segments:       " << stats.segmentsFlushed << '\n'
                      << "  Index dir:      " << cfg.indexDirectory << '\n';

            return EXIT_SUCCESS;
        }

        int runSearchCommand(int argc, const char *const *argv)
        {
            config::Config cfg;
            cfg.logLevel = LogLevel::WARNING;

            search::SearchOptions searchOpts;
            bool stem = false;
            bool noStopWords = false;
            bool jsonOutput = false;
            std::string query;

            for (int i = 2; i < argc; ++i)
            {
                const std::string_view arg = argv[i];

                if (arg == "--help" || arg == "-h")
                {
                    printUsage(std::cout);
                    return EXIT_SUCCESS;
                }
                else if (arg == "--index-dir")
                {
                    cfg.indexDirectory = requireValue(i, argc, argv, arg);
                }
                else if (arg == "--limit")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, searchOpts.limit) ||
                        searchOpts.limit == 0)
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --limit value: " + val);
                    }
                }
                else if (arg == "--offset")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseSizeValue(val, searchOpts.offset))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --offset value: " + val);
                    }
                }
                else if (arg == "--or")
                {
                    searchOpts.defaultOperator = search::QueryOperator::Or;
                }
                else if (arg == "--stem")
                {
                    stem = true;
                }
                else if (arg == "--no-stopwords")
                {
                    noStopWords = true;
                }
                else if (arg == "--highlight")
                {
                    searchOpts.highlightPrefix = "[";
                    searchOpts.highlightSuffix = "]";
                }
                else if (arg == "--json")
                {
                    jsonOutput = true;
                }
                else if (arg == "--log-level")
                {
                    const std::string val = requireValue(i, argc, argv, arg);
                    if (!parseLogLevel(val, cfg.logLevel))
                    {
                        throw Error(
                            ErrorCode::INVALID_ARGUMENT,
                            "Invalid --log-level value: " + val);
                    }
                }
                else if (arg.starts_with("--"))
                {
                    throw Error(
                        ErrorCode::INVALID_ARGUMENT,
                        "Unknown search option: " + std::string(arg));
                }
                else
                {
                    if (!query.empty())
                    {
                        query.push_back(' ');
                    }

                    query.append(arg);
                }
            }

            if (query.empty())
            {
                throw Error(
                    ErrorCode::SEARCH_INVALID_QUERY,
                    "search command requires a query string.");
            }

            std::string errorMessage;
            if (!cfg.validate(errorMessage))
            {
                throw Error(ErrorCode::CONFIGURATION_INVALID, errorMessage);
            }

            Logger::setLevel(cfg.logLevel);

            indexer::TokenizerOptions tokOpts;
            tokOpts.enableStemming = stem;
            tokOpts.removeStopWords = noStopWords;

            const search::QueryEngine engine(
                cfg.indexDirectory, indexer::Tokenizer(tokOpts));
            const search::SearchResponse response =
                engine.search(query, searchOpts);

            if (jsonOutput)
            {
                std::cout << "{\"totalHits\":" << response.totalHits
                          << ",\"queryTimeMicros\":" << response.queryTimeMicros
                          << ",\"normalizedTerms\":[";

                for (std::size_t i = 0; i < response.normalizedTerms.size(); ++i)
                {
                    if (i > 0)
                    {
                        std::cout << ',';
                    }
                    std::cout << '"' << escapeJson(response.normalizedTerms[i])
                              << '"';
                }

                std::cout << "],\"results\":[";

                for (std::size_t i = 0; i < response.results.size(); ++i)
                {
                    const auto &res = response.results[i];
                    if (i > 0)
                    {
                        std::cout << ',';
                    }

                    std::cout << "{\"docId\":" << res.docId
                              << ",\"score\":" << res.score
                              << ",\"url\":\"" << escapeJson(res.url) << '"'
                              << ",\"title\":\"" << escapeJson(res.title) << '"'
                              << ",\"description\":\""
                              << escapeJson(res.description) << '"'
                              << ",\"snippet\":\"" << escapeJson(res.snippet)
                              << "\"}";
                }

                std::cout << "]}\n";
            }
            else
            {
                std::cout << "Found " << response.totalHits << " result(s) in "
                          << response.queryTimeMicros << " us:\n";

                for (std::size_t i = 0; i < response.results.size(); ++i)
                {
                    const auto &res = response.results[i];
                    std::cout << '\n'
                              << (searchOpts.offset + i + 1) << ". "
                              << (res.title.empty() ? res.url : res.title)
                              << " (score=" << res.score << ")\n"
                              << "   " << res.url << '\n';

                    if (!res.snippet.empty())
                    {
                        std::cout << "   " << res.snippet << '\n';
                    }
                }
            }

            return EXIT_SUCCESS;
        }
    } // namespace

    int Application::run() const
    {
        const config::Config config;
        return run(config);
    }

    int Application::run(const config::Config &config) const
    {
        std::string errorMessage;

        if (!config.validate(errorMessage))
        {
            Error(ErrorCode::CONFIGURATION_INVALID, errorMessage).log();
            return EXIT_FAILURE;
        }

        Logger::setLevel(config.logLevel);

        Logger::info("WebScout starting...");
        Logger::info("Configuration validated successfully.");
        Logger::info("Core engine initialized.");

        Logger::info("WebScout shutting down...");

        return EXIT_SUCCESS;
    }

    int Application::run(int argc, const char *const *argv) const
    {
        if (argc <= 1 || argv == nullptr)
        {
            return run();
        }

        const std::string_view command = argv[1];

        try
        {
            if (command == "--help" || command == "-h" || command == "help")
            {
                printUsage(std::cout);
                return EXIT_SUCCESS;
            }

            if (command == "crawl")
            {
                return runCrawlCommand(argc, argv);
            }

            if (command == "index")
            {
                return runIndexCommand(argc, argv);
            }

            if (command == "search")
            {
                return runSearchCommand(argc, argv);
            }

            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Unknown command: " + std::string(command));
        }
        catch (const Error &error)
        {
            error.log();
            return EXIT_FAILURE;
        }
        catch (const std::exception &ex)
        {
            Logger::error(ex.what());
            return EXIT_FAILURE;
        }
    }
} // namespace webscout::core
