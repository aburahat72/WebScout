#include "webscout/indexer/tokenizer.hpp"

#include "webscout/errors/error.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace webscout::indexer
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        struct DecodedCodepoint
        {
            std::uint32_t codepoint{0};
            std::size_t bytes{1};
            bool valid{false};
        };

        DecodedCodepoint decodeUtf8(
            std::string_view text,
            std::size_t pos) noexcept
        {
            const auto b = [&](std::size_t offset) noexcept -> unsigned char
            {
                return static_cast<unsigned char>(text[pos + offset]);
            };

            const unsigned char b0 = b(0);

            if (b0 <= 0x7FU)
            {
                return {b0, 1, true};
            }

            if (b0 >= 0xC2U && b0 <= 0xDFU)
            {
                if (text.size() - pos < 2)
                {
                    return {0, 1, false};
                }

                const unsigned char b1 = b(1);

                if ((b1 & 0xC0U) != 0x80U)
                {
                    return {0, 1, false};
                }

                const std::uint32_t cp =
                    ((static_cast<std::uint32_t>(b0 & 0x1FU)) << 6U) |
                    static_cast<std::uint32_t>(b1 & 0x3FU);
                return {cp, 2, true};
            }

            if (b0 >= 0xE0U && b0 <= 0xEFU)
            {
                if (text.size() - pos < 3)
                {
                    return {0, 1, false};
                }

                const unsigned char b1 = b(1);
                const unsigned char b2 = b(2);

                const bool validSecond =
                    b0 == 0xE0U ? (b1 >= 0xA0U && b1 <= 0xBFU) :
                    b0 == 0xEDU ? (b1 >= 0x80U && b1 <= 0x9FU) :
                                  ((b1 & 0xC0U) == 0x80U);

                if (!validSecond || (b2 & 0xC0U) != 0x80U)
                {
                    return {0, 1, false};
                }

                const std::uint32_t cp =
                    ((static_cast<std::uint32_t>(b0 & 0x0FU)) << 12U) |
                    ((static_cast<std::uint32_t>(b1 & 0x3FU)) << 6U) |
                    static_cast<std::uint32_t>(b2 & 0x3FU);
                return {cp, 3, true};
            }

            if (b0 >= 0xF0U && b0 <= 0xF4U)
            {
                if (text.size() - pos < 4)
                {
                    return {0, 1, false};
                }

                const unsigned char b1 = b(1);
                const unsigned char b2 = b(2);
                const unsigned char b3 = b(3);

                const bool validSecond =
                    b0 == 0xF0U ? (b1 >= 0x90U && b1 <= 0xBFU) :
                    b0 == 0xF4U ? (b1 >= 0x80U && b1 <= 0x8FU) :
                                  ((b1 & 0xC0U) == 0x80U);

                if (!validSecond ||
                    (b2 & 0xC0U) != 0x80U ||
                    (b3 & 0xC0U) != 0x80U)
                {
                    return {0, 1, false};
                }

                const std::uint32_t cp =
                    ((static_cast<std::uint32_t>(b0 & 0x07U)) << 18U) |
                    ((static_cast<std::uint32_t>(b1 & 0x3FU)) << 12U) |
                    ((static_cast<std::uint32_t>(b2 & 0x3FU)) << 6U) |
                    static_cast<std::uint32_t>(b3 & 0x3FU);
                return {cp, 4, true};
            }

            return {0, 1, false};
        }

        void appendUtf8(std::string &out, std::uint32_t cp)
        {
            if (cp <= 0x7FU)
            {
                out.push_back(static_cast<char>(cp));
            }
            else if (cp <= 0x7FFU)
            {
                out.push_back(static_cast<char>(0xC0U | ((cp >> 6U) & 0x1FU)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
            else if (cp <= 0xFFFFU)
            {
                out.push_back(static_cast<char>(0xE0U | ((cp >> 12U) & 0x0FU)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0U | ((cp >> 18U) & 0x07U)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
                out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
            }
        }

        bool isAsciiAlpha(std::uint32_t cp) noexcept
        {
            return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
        }

        bool isAsciiDigit(std::uint32_t cp) noexcept
        {
            return cp >= '0' && cp <= '9';
        }

        bool isSeparatorCodepoint(std::uint32_t cp) noexcept
        {
            if (cp <= 0x7FU)
            {
                return !isAsciiAlpha(cp) && !isAsciiDigit(cp);
            }

            // Unicode spaces, general punctuation, and BOM/zero-width markers.
            if (cp == 0x00A0U || cp == 0x00ADU || cp == 0xFEFFU ||
                (cp >= 0x2000U && cp <= 0x206FU) ||
                (cp >= 0x2E00U && cp <= 0x2E7FU) ||
                (cp >= 0x3000U && cp <= 0x303FU))
            {
                return true;
            }

            // Latin-1 symbols/punctuation (excluding Latin letters).
            if (cp >= 0x0080U && cp <= 0x00BFU)
            {
                return true;
            }

            if (cp == 0x00D7U || cp == 0x00F7U)
            {
                return true;
            }

            return false;
        }

        std::uint32_t toLowerCodepoint(std::uint32_t cp) noexcept
        {
            if (cp >= 'A' && cp <= 'Z')
            {
                return cp + ('a' - 'A');
            }

            // Latin-1 uppercase letters (À-Ö, Ø-Þ).
            if ((cp >= 0x00C0U && cp <= 0x00D6U) ||
                (cp >= 0x00D8U && cp <= 0x00DEU))
            {
                return cp + 0x20U;
            }

            // Latin Extended-A alternating uppercase/lowercase pairs (0x0100..0x0136, etc.).
            if ((cp >= 0x0100U && cp <= 0x012EU && (cp & 1U) == 0U) ||
                (cp >= 0x0132U && cp <= 0x0136U && (cp & 1U) == 0U) ||
                (cp >= 0x0139U && cp <= 0x0147U && (cp & 1U) == 1U) ||
                (cp >= 0x014AU && cp <= 0x0176U && (cp & 1U) == 0U) ||
                (cp >= 0x0179U && cp <= 0x017DU && (cp & 1U) == 1U))
            {
                return cp + 1U;
            }

            if (cp == 0x0178U)
            {
                return 0x00FFU;
            }

            return cp;
        }

        bool isAsciiOnlyWord(std::string_view word) noexcept
        {
            for (unsigned char ch : word)
            {
                if (ch < 'a' || ch > 'z')
                {
                    return false;
                }
            }

            return true;
        }

        bool isNumericOnly(std::string_view word) noexcept
        {
            for (unsigned char ch : word)
            {
                if (ch < '0' || ch > '9')
                {
                    return false;
                }
            }

            return !word.empty();
        }

        // Standard Porter Stemmer helpers operating on lowercase ASCII [a-z] words.
        bool isConsonant(std::string_view w, std::size_t i) noexcept
        {
            const char ch = w[i];

            if (ch == 'a' || ch == 'e' || ch == 'i' || ch == 'o' || ch == 'u')
            {
                return false;
            }

            if (ch == 'y')
            {
                return i == 0 ? true : !isConsonant(w, i - 1);
            }

            return true;
        }

        // Counts VC sequences in stem [0, len).
        int measure(std::string_view stem) noexcept
        {
            int m = 0;
            std::size_t i = 0;
            const std::size_t n = stem.size();

            while (i < n && isConsonant(stem, i))
            {
                ++i;
            }

            while (i < n)
            {
                while (i < n && !isConsonant(stem, i))
                {
                    ++i;
                }

                if (i >= n)
                {
                    break;
                }

                ++m;

                while (i < n && isConsonant(stem, i))
                {
                    ++i;
                }
            }

            return m;
        }

        bool containsVowel(std::string_view stem) noexcept
        {
            for (std::size_t i = 0; i < stem.size(); ++i)
            {
                if (!isConsonant(stem, i))
                {
                    return true;
                }
            }

            return false;
        }

        bool endsDoubleConsonant(std::string_view stem) noexcept
        {
            if (stem.size() < 2)
            {
                return false;
            }

            const std::size_t n = stem.size();
            return stem[n - 1] == stem[n - 2] && isConsonant(stem, n - 1);
        }

        bool endsCvc(std::string_view stem) noexcept
        {
            if (stem.size() < 3)
            {
                return false;
            }

            const std::size_t n = stem.size();
            const char last = stem[n - 1];

            if (last == 'w' || last == 'x' || last == 'y')
            {
                return false;
            }

            return isConsonant(stem, n - 1) &&
                   !isConsonant(stem, n - 2) &&
                   isConsonant(stem, n - 3);
        }

        bool replaceSuffixIfMeasureGt0(
            std::string &word,
            std::string_view suffix,
            std::string_view replacement,
            int minMeasure = 0)
        {
            if (!word.ends_with(suffix))
            {
                return false;
            }

            const std::size_t stemLen = word.size() - suffix.size();

            if (measure(std::string_view(word.data(), stemLen)) > minMeasure)
            {
                word.replace(stemLen, suffix.size(), replacement);
            }

            return true;
        }

        void applyPorterStem(std::string &word)
        {
            if (word.size() <= 2 || !isAsciiOnlyWord(word))
            {
                return;
            }

            // Step 1a
            if (word.ends_with("sses"))
            {
                word.resize(word.size() - 2);
            }
            else if (word.ends_with("ies"))
            {
                word.resize(word.size() - 2);
            }
            else if (!word.ends_with("ss") && word.ends_with('s'))
            {
                word.pop_back();
            }

            // Step 1b
            bool step1bExtra = false;

            if (word.ends_with("eed"))
            {
                const std::size_t stemLen = word.size() - 3;

                if (measure(std::string_view(word.data(), stemLen)) > 0)
                {
                    word.pop_back();
                }
            }
            else if (word.ends_with("ed"))
            {
                const std::size_t stemLen = word.size() - 2;

                if (containsVowel(std::string_view(word.data(), stemLen)))
                {
                    word.resize(stemLen);
                    step1bExtra = true;
                }
            }
            else if (word.ends_with("ing"))
            {
                const std::size_t stemLen = word.size() - 3;

                if (containsVowel(std::string_view(word.data(), stemLen)))
                {
                    word.resize(stemLen);
                    step1bExtra = true;
                }
            }

            if (step1bExtra)
            {
                if (word.ends_with("at") ||
                    word.ends_with("bl") ||
                    word.ends_with("iz"))
                {
                    word.push_back('e');
                }
                else if (endsDoubleConsonant(word) &&
                         word.back() != 'l' &&
                         word.back() != 's' &&
                         word.back() != 'z')
                {
                    word.pop_back();
                }
                else if (measure(word) == 1 && endsCvc(word))
                {
                    word.push_back('e');
                }
            }

            // Step 1c
            if (word.size() > 1 &&
                word.back() == 'y' &&
                containsVowel(std::string_view(word.data(), word.size() - 1)))
            {
                word.back() = 'i';
            }

            // Step 2
            struct SuffixRule
            {
                std::string_view suffix;
                std::string_view replacement;
            };

            static constexpr std::array<SuffixRule, 20> Step2Rules{{
                {"ational", "ate"},
                {"tional", "tion"},
                {"enci", "ence"},
                {"anci", "ance"},
                {"izer", "ize"},
                {"bli", "ble"},
                {"alli", "al"},
                {"entli", "ent"},
                {"eli", "e"},
                {"ousli", "ous"},
                {"ization", "ize"},
                {"ation", "ate"},
                {"ator", "ate"},
                {"alism", "al"},
                {"iveness", "ive"},
                {"fulness", "ful"},
                {"ousness", "ous"},
                {"aliti", "al"},
                {"iviti", "ive"},
                {"biliti", "ble"}
            }};

            for (const auto &rule : Step2Rules)
            {
                if (replaceSuffixIfMeasureGt0(
                        word, rule.suffix, rule.replacement, 0))
                {
                    break;
                }
            }

            // Step 3
            static constexpr std::array<SuffixRule, 7> Step3Rules{{
                {"icate", "ic"},
                {"ative", ""},
                {"alize", "al"},
                {"iciti", "ic"},
                {"ical", "ic"},
                {"ful", ""},
                {"ness", ""}
            }};

            for (const auto &rule : Step3Rules)
            {
                if (replaceSuffixIfMeasureGt0(
                        word, rule.suffix, rule.replacement, 0))
                {
                    break;
                }
            }

            // Step 4
            static constexpr std::array<std::string_view, 18> Step4Suffixes{{
                "al", "ance", "ence", "er", "ic", "able", "ible", "ant",
                "ement", "ment", "ent", "ou", "ism", "ate", "iti", "ous",
                "ive", "ize"
            }};

            bool matchedStep4 = false;

            for (const std::string_view suffix : Step4Suffixes)
            {
                if (word.ends_with(suffix))
                {
                    const std::size_t stemLen = word.size() - suffix.size();

                    if (measure(std::string_view(word.data(), stemLen)) > 1)
                    {
                        word.resize(stemLen);
                    }

                    matchedStep4 = true;
                    break;
                }
            }

            if (!matchedStep4 && word.ends_with("ion"))
            {
                const std::size_t stemLen = word.size() - 3;

                if (stemLen > 0 &&
                    (word[stemLen - 1] == 's' || word[stemLen - 1] == 't') &&
                    measure(std::string_view(word.data(), stemLen)) > 1)
                {
                    word.resize(stemLen);
                }
            }

            // Step 5a
            if (word.ends_with('e'))
            {
                const std::size_t stemLen = word.size() - 1;
                const std::string_view stem(word.data(), stemLen);
                const int m = measure(stem);

                if (m > 1 || (m == 1 && !endsCvc(stem)))
                {
                    word.pop_back();
                }
            }

            // Step 5b
            if (measure(word) > 1 &&
                endsDoubleConsonant(word) &&
                word.back() == 'l')
            {
                word.pop_back();
            }
        }
    } // namespace

    Tokenizer::Tokenizer(TokenizerOptions options)
        : options_(options)
    {
        if (options_.maxInputBytes == 0 ||
            options_.maxInputBytes >
                static_cast<std::size_t>(
                    std::numeric_limits<std::uint32_t>::max()) ||
            options_.minTokenBytes == 0 ||
            options_.maxTokenBytes == 0 ||
            options_.minTokenBytes > options_.maxTokenBytes ||
            options_.maxTokens == 0)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Invalid tokenizer configuration.");
        }
    }

    bool Tokenizer::isStopWord(std::string_view lowerTerm) noexcept
    {
        static const std::unordered_set<std::string_view> StopWords{
            "a", "an", "and", "are", "as", "at", "be", "but", "by", "for",
            "from", "has", "have", "he", "in", "is", "it", "its", "of", "on",
            "or", "that", "the", "this", "to", "was", "were", "will", "with"
        };

        return StopWords.contains(lowerTerm);
    }

    void Tokenizer::forEach(
        std::string_view text,
        const TokenVisitor &visitor) const
    {
        if (!visitor)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Tokenizer visitor callback cannot be empty.");
        }

        if (text.size() > options_.maxInputBytes)
        {
            throw Error(
                ErrorCode::MEMORY_LIMIT_EXCEEDED,
                "Tokenizer input exceeds the configured size limit.");
        }

        if (text.empty())
        {
            return;
        }

        std::string current;
        current.reserve(std::min<std::size_t>(options_.maxTokenBytes, 64U));

        std::size_t tokenStart = 0;
        std::size_t tokenEnd = 0;
        std::uint32_t position = 0;
        std::size_t emitted = 0;
        bool inToken = false;

        const auto flushToken = [&]() -> bool
        {
            if (!inToken)
            {
                return true;
            }

            inToken = false;

            if (current.empty())
            {
                return true;
            }

            if (!options_.keepNumbers && isNumericOnly(current))
            {
                current.clear();
                return true;
            }

            if (options_.removeStopWords && isStopWord(current))
            {
                current.clear();
                return true;
            }

            if (options_.enableStemming)
            {
                applyPorterStem(current);
            }

            if (current.size() < options_.minTokenBytes ||
                current.size() > options_.maxTokenBytes)
            {
                current.clear();
                return true;
            }

            const bool keepGoing = visitor(
                current,
                position,
                static_cast<std::uint32_t>(tokenStart),
                static_cast<std::uint32_t>(tokenEnd));

            current.clear();
            ++position;
            ++emitted;
            return keepGoing && emitted < options_.maxTokens;
        };

        std::size_t pos = 0;

        while (pos < text.size())
        {
            const DecodedCodepoint decoded = decodeUtf8(text, pos);

            if (!decoded.valid || isSeparatorCodepoint(decoded.codepoint))
            {
                if (!flushToken())
                {
                    return;
                }

                pos += decoded.bytes;
                continue;
            }

            if (!inToken)
            {
                inToken = true;
                tokenStart = pos;
            }

            const std::uint32_t normalizedCp =
                options_.lowercase
                    ? toLowerCodepoint(decoded.codepoint)
                    : decoded.codepoint;

            if (current.size() < options_.maxTokenBytes * 2U)
            {
                appendUtf8(current, normalizedCp);
            }

            pos += decoded.bytes;
            tokenEnd = pos;
        }

        (void)flushToken();
    }

    void Tokenizer::tokenizeInto(
        std::string_view text,
        std::vector<Token> &outTokens) const
    {
        outTokens.clear();

        forEach(
            text,
            [&outTokens](
                std::string_view term,
                std::uint32_t position,
                std::uint32_t startOffset,
                std::uint32_t endOffset) -> bool
            {
                outTokens.push_back(Token{
                    std::string(term),
                    position,
                    startOffset,
                    endOffset
                });
                return true;
            });
    }

    std::vector<Token> Tokenizer::tokenize(std::string_view text) const
    {
        std::vector<Token> tokens;
        tokenizeInto(text, tokens);
        return tokens;
    }

    std::vector<std::string> Tokenizer::tokenizeTerms(
        std::string_view text) const
    {
        std::vector<std::string> terms;

        forEach(
            text,
            [&terms](
                std::string_view term,
                std::uint32_t,
                std::uint32_t,
                std::uint32_t) -> bool
            {
                terms.emplace_back(term);
                return true;
            });

        return terms;
    }
} // namespace webscout::indexer
