#pragma once

#include "webscout/indexer/tokenizer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::indexer
{
    struct Posting
    {
        std::uint32_t docId{0};
        std::uint32_t titleFreq{0};
        std::uint32_t bodyFreq{0};
    };

    struct PositionalPosting
    {
        std::uint32_t docId{0};
        std::uint32_t titleFreq{0};
        std::uint32_t bodyFreq{0};
        std::vector<std::uint32_t> bodyPositions;
    };

    struct TermInfo
    {
        std::uint32_t docFreq{0};
        std::uint64_t postingsOffset{0};
        std::uint32_t postingsBytes{0};
    };

    struct InvertedIndexWriterOptions
    {
        std::size_t memoryBudgetBytes{64U * 1024U * 1024U};
        bool storePositions{true};
        std::size_t maxPositionsPerDocTerm{256};
    };

    struct IndexBuildStats
    {
        std::uint64_t documentsIndexed{0};
        std::uint64_t uniqueTerms{0};
        std::uint64_t totalPostings{0};
        std::uint64_t segmentsFlushed{0};
    };

    class InvertedIndexWriter
    {
    public:
        explicit InvertedIndexWriter(
            const std::filesystem::path &directory,
            Tokenizer tokenizer = Tokenizer{},
            InvertedIndexWriterOptions options = {});
        ~InvertedIndexWriter();

        InvertedIndexWriter(const InvertedIndexWriter &) = delete;
        InvertedIndexWriter &operator=(const InvertedIndexWriter &) = delete;

        // Indexes title and body for strictly increasing docId.
        // Returns {titleTokenCount, bodyTokenCount}.
        std::pair<std::uint32_t, std::uint32_t> addDocument(
            std::uint32_t docId,
            std::string_view title,
            std::string_view body);

        void flushSegment();
        IndexBuildStats finish();

    private:
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };

    class InvertedIndexReader
    {
    public:
        explicit InvertedIndexReader(const std::filesystem::path &directory);

        [[nodiscard]] std::size_t termCount() const noexcept
        {
            return entries_.size();
        }

        [[nodiscard]] std::uint64_t totalPostings() const noexcept
        {
            return totalPostings_;
        }

        [[nodiscard]] std::optional<TermInfo> findTerm(
            std::string_view term) const noexcept;

        [[nodiscard]] std::vector<Posting> readPostings(
            std::string_view term) const;

        [[nodiscard]] std::vector<PositionalPosting> readPositionalPostings(
            std::string_view term) const;

    private:
        struct LexiconEntry
        {
            std::uint32_t termOffset{0};
            std::uint16_t termLength{0};
            std::uint32_t docFreq{0};
            std::uint64_t postingsOffset{0};
            std::uint32_t postingsBytes{0};
        };

        [[nodiscard]] std::string_view entryTerm(
            const LexiconEntry &entry) const noexcept;

        [[nodiscard]] std::vector<char> readRawPostings(
            const TermInfo &info) const;

        std::string termArena_;
        std::vector<LexiconEntry> entries_;
        std::uint64_t totalPostings_{0};
        mutable std::ifstream postingsStream_;
        mutable std::mutex readMutex_;
    };

    // Builds both DocumentStore (docs.idx/docs.bin) and InvertedIndex
    // (lexicon.bin/postings.bin) from a CrawlStore (.wscr) file.
    [[nodiscard]] IndexBuildStats buildIndexFromCrawlStore(
        const std::filesystem::path &crawlStorePath,
        const std::filesystem::path &indexDirectory,
        const Tokenizer &tokenizer = Tokenizer{},
        InvertedIndexWriterOptions indexOptions = {});
} // namespace webscout::indexer
