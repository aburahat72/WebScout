#pragma once

#include "webscout/storage/crawl_store.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace webscout::storage
{
    struct DocumentMetadata
    {
        std::uint32_t docId{0};
        std::uint64_t urlHash{0};
        std::uint64_t dataOffset{0};
        std::uint32_t dataSize{0};
        std::uint32_t titleTokenCount{0};
        std::uint32_t bodyTokenCount{0};
        std::uint32_t outLinkCount{0};
        std::int64_t fetchedAtEpochSeconds{0};
    };

    struct StoredDocument
    {
        DocumentMetadata meta;
        std::string url;
        std::string canonicalUrl;
        std::string title;
        std::string description;
        std::string language;
        std::string text;
    };

    struct DocumentCollectionStats
    {
        std::uint32_t documentCount{0};
        std::uint64_t totalTitleTokens{0};
        std::uint64_t totalBodyTokens{0};

        [[nodiscard]] double avgTitleTokens() const noexcept
        {
            return documentCount == 0
                ? 0.0
                : static_cast<double>(totalTitleTokens) /
                      static_cast<double>(documentCount);
        }

        [[nodiscard]] double avgBodyTokens() const noexcept
        {
            return documentCount == 0
                ? 0.0
                : static_cast<double>(totalBodyTokens) /
                      static_cast<double>(documentCount);
        }
    };

    struct DocumentStoreWriterOptions
    {
        std::size_t maxStoredTextBytes{512U * 1024U};
    };

    class DocumentStoreWriter
    {
    public:
        explicit DocumentStoreWriter(
            const std::filesystem::path &directory,
            DocumentStoreWriterOptions options = {});
        ~DocumentStoreWriter();

        DocumentStoreWriter(const DocumentStoreWriter &) = delete;
        DocumentStoreWriter &operator=(const DocumentStoreWriter &) = delete;

        std::uint32_t addDocument(
            const CrawledPage &page,
            std::uint32_t titleTokenCount,
            std::uint32_t bodyTokenCount);

        std::uint32_t addDocument(StoredDocument document);

        void flush();
        void close();

        [[nodiscard]] DocumentCollectionStats stats() const noexcept;

    private:
        void writeIndexHeaderLocked();

        DocumentStoreWriterOptions options_;
        std::ofstream indexStream_;
        std::ofstream dataStream_;
        std::vector<char> indexBuffer_;
        std::vector<char> dataBuffer_;
        mutable std::mutex mutex_;
        DocumentCollectionStats stats_;
        std::uint64_t currentDataOffset_{0};
        bool closed_{false};
    };

    class DocumentStoreReader
    {
    public:
        explicit DocumentStoreReader(const std::filesystem::path &directory);

        [[nodiscard]] const DocumentCollectionStats &stats() const noexcept
        {
            return stats_;
        }

        [[nodiscard]] std::uint32_t documentCount() const noexcept
        {
            return stats_.documentCount;
        }

        [[nodiscard]] const DocumentMetadata &getMeta(
            std::uint32_t docId) const;

        [[nodiscard]] std::optional<DocumentMetadata> tryGetMeta(
            std::uint32_t docId) const noexcept;

        [[nodiscard]] StoredDocument getDocument(std::uint32_t docId) const;

    private:
        DocumentCollectionStats stats_;
        std::vector<DocumentMetadata> metadata_;
        mutable std::ifstream dataStream_;
        mutable std::mutex readMutex_;
    };
} // namespace webscout::storage
