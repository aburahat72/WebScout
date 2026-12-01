#pragma once

#include "webscout/indexer/inverted_index.hpp"
#include "webscout/indexer/tokenizer.hpp"
#include "webscout/ranking/bm25.hpp"
#include "webscout/storage/document_store.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::search
{
    enum class QueryOperator
    {
        And,
        Or
    };

    struct SearchOptions
    {
        std::size_t limit{10};
        std::size_t offset{0};
        QueryOperator defaultOperator{QueryOperator::And};
        std::size_t maxSnippetBytes{200};
        std::string highlightPrefix{};
        std::string highlightSuffix{};
    };

    struct SearchResult
    {
        std::uint32_t docId{0};
        double score{0.0};
        std::string url;
        std::string title;
        std::string description;
        std::string snippet;
    };

    struct SearchResponse
    {
        std::size_t totalHits{0};
        std::uint64_t queryTimeMicros{0};
        std::vector<std::string> normalizedTerms;
        std::vector<SearchResult> results;
    };

    class QueryEngine
    {
    public:
        explicit QueryEngine(
            const std::filesystem::path &indexDirectory,
            indexer::Tokenizer tokenizer = indexer::Tokenizer{},
            ranking::Bm25Scorer scorer = ranking::Bm25Scorer{});

        ~QueryEngine();

        QueryEngine(const QueryEngine &) = delete;
        QueryEngine &operator=(const QueryEngine &) = delete;
        QueryEngine(QueryEngine &&) noexcept;
        QueryEngine &operator=(QueryEngine &&) noexcept;

        [[nodiscard]]
        SearchResponse search(
            std::string_view query,
            const SearchOptions &options = {}) const;

        [[nodiscard]]
        std::uint32_t documentCount() const noexcept;

        [[nodiscard]]
        std::size_t termCount() const noexcept;

    private:
        struct Impl;

        std::unique_ptr<Impl> impl_;
    };
} // namespace webscout::search
