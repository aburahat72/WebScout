#include "webscout/errors/error.hpp"
#include "webscout/indexer/tokenizer.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace webscout::indexer
{
    TEST(TokenizerTest, TokenizesLowercasesAndTracksOffsetsAndPositions)
    {
        const Tokenizer tokenizer;
        const std::string text = "Hello, C++20 Search-Engine!";
        const std::vector<Token> tokens = tokenizer.tokenize(text);

        ASSERT_EQ(tokens.size(), 5U);

        EXPECT_EQ(tokens[0].text, "hello");
        EXPECT_EQ(tokens[0].position, 0U);
        EXPECT_EQ(text.substr(tokens[0].startOffset,
                              tokens[0].endOffset - tokens[0].startOffset),
                  "Hello");

        EXPECT_EQ(tokens[1].text, "c");
        EXPECT_EQ(tokens[1].position, 1U);

        EXPECT_EQ(tokens[2].text, "20");
        EXPECT_EQ(tokens[2].position, 2U);

        EXPECT_EQ(tokens[3].text, "search");
        EXPECT_EQ(tokens[3].position, 3U);

        EXPECT_EQ(tokens[4].text, "engine");
        EXPECT_EQ(tokens[4].position, 4U);
    }

    TEST(TokenizerTest, HandlesFullSearchEngineTextAndStopWords)
    {
        TokenizerOptions options;
        options.removeStopWords = true;

        const Tokenizer tokenizer(options);
        const auto terms = tokenizer.tokenizeTerms(
            "The quick brown fox and the lazy dog in 2026.");

        const std::vector<std::string> expected{
            "quick", "brown", "fox", "lazy", "dog", "2026"
        };
        EXPECT_EQ(terms, expected);
    }

    TEST(TokenizerTest, NormalizesUnicodeSpacesPunctuationAndLatinCase)
    {
        const Tokenizer tokenizer;
        const std::string input =
            "\xE2\x80\x9C" "Caf\xC3\x89" "\xE2\x80\x9D"
            "\xC2\xA0" "\xC3\x9C" "ber\xE2\x80\x94" "Search";

        const auto terms = tokenizer.tokenizeTerms(input);

        ASSERT_EQ(terms.size(), 3U);
        EXPECT_EQ(terms[0], "caf\xC3\xA9");
        EXPECT_EQ(terms[1], "\xC3\xBC" "ber");
        EXPECT_EQ(terms[2], "search");
    }

    TEST(TokenizerTest, AppliesPorterStemmingConsistently)
    {
        TokenizerOptions options;
        options.enableStemming = true;

        const Tokenizer tokenizer(options);

        const auto docTerms = tokenizer.tokenizeTerms(
            "Indexing crawled documents efficiently with searches");
        const auto queryTerms = tokenizer.tokenizeTerms(
            "index crawling document search");

        EXPECT_EQ(docTerms[0], queryTerms[0]); // index
        EXPECT_EQ(docTerms[1], queryTerms[1]); // crawl
        EXPECT_EQ(docTerms[2], queryTerms[2]); // document
        EXPECT_EQ(docTerms[5], queryTerms[3]); // search
    }

    TEST(TokenizerTest, FiltersNumbersLengthBoundsAndMalformedUtf8)
    {
        TokenizerOptions options;
        options.keepNumbers = false;
        options.minTokenBytes = 2;
        options.maxTokenBytes = 8;

        const Tokenizer tokenizer(options);

        std::string input = "a 2026 go ";
        input.append("\xFF\xFE");
        input += " webscout toolongtoken";

        const auto terms = tokenizer.tokenizeTerms(input);
        const std::vector<std::string> expected{"go", "webscout"};
        EXPECT_EQ(terms, expected);
    }

    TEST(TokenizerTest, StreamsTokensAndHonorsMaxTokensAndEarlyStop)
    {
        TokenizerOptions options;
        options.maxTokens = 3;

        const Tokenizer tokenizer(options);
        std::vector<std::string> collected;

        tokenizer.forEach(
            "one two three four five",
            [&collected](
                std::string_view term,
                std::uint32_t,
                std::uint32_t,
                std::uint32_t) -> bool
            {
                collected.emplace_back(term);
                return collected.size() < 2;
            });

        ASSERT_EQ(collected.size(), 2U);
        EXPECT_EQ(collected[0], "one");
        EXPECT_EQ(collected[1], "two");

        EXPECT_EQ(tokenizer.tokenizeTerms("one two three four").size(), 3U);
    }

    TEST(TokenizerTest, RejectsInvalidOptionsAndOversizedInput)
    {
        TokenizerOptions bad;
        bad.minTokenBytes = 10;
        bad.maxTokenBytes = 5;
        EXPECT_THROW((void)Tokenizer(bad), errors::Error);

        TokenizerOptions tiny;
        tiny.maxInputBytes = 4;
        const Tokenizer tokenizer(tiny);
        EXPECT_THROW((void)tokenizer.tokenize("hello world"), errors::Error);
    }
} // namespace webscout::indexer
