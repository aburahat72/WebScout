#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace webscout::storage
{
    struct CrawledPage
    {
        std::uint64_t urlHash{0};
        std::uint16_t statusCode{0};
        std::int64_t fetchedAtEpochSeconds{0};

        std::string url;
        std::string canonicalUrl;
        std::string title;
        std::string description;
        std::string language;
        std::string text;
        std::vector<std::string> outLinks;
    };

    class CrawlStoreWriter
    {
    public:
        explicit CrawlStoreWriter(const std::filesystem::path &filePath);
        ~CrawlStoreWriter();

        CrawlStoreWriter(const CrawlStoreWriter &) = delete;
        CrawlStoreWriter &operator=(const CrawlStoreWriter &) = delete;

        void write(const CrawledPage &page);
        void flush();
        void close();

        [[nodiscard]] std::uint64_t recordCount() const noexcept;

    private:
        std::ofstream stream_;
        std::vector<char> ioBuffer_;
        std::mutex mutex_;
        std::atomic<std::uint64_t> recordCount_{0};
        bool closed_{false};
    };

    class CrawlStoreReader
    {
    public:
        explicit CrawlStoreReader(const std::filesystem::path &filePath);

        // Reads the next record into outPage. Returns false cleanly at EOF;
        // throws Error on corrupted framing or truncated records.
        [[nodiscard]] bool readNext(CrawledPage &outPage);

    private:
        std::ifstream stream_;
        std::vector<char> ioBuffer_;
    };
} // namespace webscout::storage
