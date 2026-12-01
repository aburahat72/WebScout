#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace webscout::indexer
{
    struct Token
    {
        std::string text;
        std::uint32_t position{0};
        std::uint32_t startOffset{0};
        std::uint32_t endOffset{0};
    };

    struct TokenizerOptions
    {
        std::size_t maxInputBytes{16U * 1024U * 1024U};
        std::size_t minTokenBytes{1};
        std::size_t maxTokenBytes{64};
        std::size_t maxTokens{200000};

        bool lowercase{true};
        bool keepNumbers{true};
        bool removeStopWords{false};
        bool enableStemming{false};
    };

    class Tokenizer
    {
    public:
        using TokenVisitor = std::function<bool(
            std::string_view term,
            std::uint32_t position,
            std::uint32_t startOffset,
            std::uint32_t endOffset)>;

        explicit Tokenizer(TokenizerOptions options = {});

        // Streams normalized tokens without allocating a vector of Token objects.
        // Stops early if visitor returns false or maxTokens is reached.
        void forEach(
            std::string_view text,
            const TokenVisitor &visitor) const;

        void tokenizeInto(
            std::string_view text,
            std::vector<Token> &outTokens) const;

        [[nodiscard]]
        std::vector<Token> tokenize(std::string_view text) const;

        [[nodiscard]]
        std::vector<std::string> tokenizeTerms(std::string_view text) const;

        [[nodiscard]]
        static bool isStopWord(std::string_view lowerTerm) noexcept;

        [[nodiscard]]
        const TokenizerOptions &options() const noexcept
        {
            return options_;
        }

    private:
        TokenizerOptions options_;
    };
} // namespace webscout::indexer
