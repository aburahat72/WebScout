#include "webscout/search/query_engine.hpp"

#include "webscout/errors/error.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace webscout::search
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;
        using webscout::indexer::Posting;
        using webscout::indexer::PositionalPosting;
        using webscout::indexer::TermInfo;
        using webscout::indexer::Tokenizer;
        using webscout::ranking::Bm25Scorer;
        using webscout::storage::DocumentCollectionStats;
        using webscout::storage::DocumentMetadata;
        using webscout::storage::DocumentStoreReader;
        using webscout::storage::StoredDocument;

        struct ParsedQuery
        {
            struct TermWeight
            {
                std::string term;
                std::uint32_t queryFreq{1};
                TermInfo info{};
            };

            std::vector<TermWeight> terms;
            std::vector<std::vector<std::string>> phrases;
            std::vector<std::string> displayTerms;
        };

        struct ScoredDoc
        {
            std::uint32_t docId{0};
            double score{0.0};
        };

        bool isBetterDoc(const ScoredDoc &a, const ScoredDoc &b) noexcept
        {
            if (a.score != b.score)
            {
                return a.score > b.score;
            }

            return a.docId < b.docId;
        }

        void addTermsFromSegment(
            std::string_view segment,
            const Tokenizer &tokenizer,
            std::unordered_map<std::string, std::size_t> &termIndexByText,
            ParsedQuery &parsed)
        {
            tokenizer.forEach(
                segment,
                [&](std::string_view term,
                    std::uint32_t,
                    std::uint32_t,
                    std::uint32_t) -> bool
                {
                    std::string termStr(term);
                    auto [it, inserted] = termIndexByText.try_emplace(
                        termStr, parsed.terms.size());

                    if (inserted)
                    {
                        parsed.displayTerms.push_back(termStr);
                        parsed.terms.push_back(
                            ParsedQuery::TermWeight{std::move(termStr), 1U, {}});
                    }
                    else
                    {
                        ++parsed.terms[it->second].queryFreq;
                    }

                    return true;
                });
        }

        ParsedQuery parseQueryString(
            std::string_view query,
            const Tokenizer &tokenizer)
        {
            ParsedQuery parsed;
            std::unordered_map<std::string, std::size_t> termIndexByText;

            std::size_t pos = 0;

            while (pos < query.size())
            {
                const std::size_t openQuote = query.find('"', pos);

                if (openQuote == std::string_view::npos)
                {
                    addTermsFromSegment(
                        query.substr(pos),
                        tokenizer,
                        termIndexByText,
                        parsed);
                    break;
                }

                if (openQuote > pos)
                {
                    addTermsFromSegment(
                        query.substr(pos, openQuote - pos),
                        tokenizer,
                        termIndexByText,
                        parsed);
                }

                const std::size_t closeQuote =
                    query.find('"', openQuote + 1);

                if (closeQuote == std::string_view::npos)
                {
                    addTermsFromSegment(
                        query.substr(openQuote + 1),
                        tokenizer,
                        termIndexByText,
                        parsed);
                    break;
                }

                const std::string_view phraseText =
                    query.substr(openQuote + 1, closeQuote - openQuote - 1);
                std::vector<std::string> phraseTerms =
                    tokenizer.tokenizeTerms(phraseText);

                if (!phraseTerms.empty())
                {
                    for (const auto &pt : phraseTerms)
                    {
                        addTermsFromSegment(
                            pt, tokenizer, termIndexByText, parsed);
                    }

                    if (phraseTerms.size() >= 2)
                    {
                        parsed.phrases.push_back(std::move(phraseTerms));
                    }
                }

                pos = closeQuote + 1;
            }

            return parsed;
        }

        bool containsContiguousPhrase(
            const std::vector<std::string> &haystack,
            const std::vector<std::string> &needle) noexcept
        {
            if (needle.empty() || haystack.size() < needle.size())
            {
                return false;
            }

            for (std::size_t i = 0; i <= haystack.size() - needle.size(); ++i)
            {
                bool match = true;

                for (std::size_t j = 0; j < needle.size(); ++j)
                {
                    if (haystack[i + j] != needle[j])
                    {
                        match = false;
                        break;
                    }
                }

                if (match)
                {
                    return true;
                }
            }

            return false;
        }

        bool hasBodyPhraseMatch(
            const std::vector<const PositionalPosting *> &termDocs) noexcept
        {
            const auto &firstPositions = termDocs[0]->bodyPositions;

            for (const std::uint32_t startPos : firstPositions)
            {
                bool allMatch = true;

                for (std::size_t offset = 1; offset < termDocs.size(); ++offset)
                {
                    const auto &positions = termDocs[offset]->bodyPositions;

                    if (!std::binary_search(
                            positions.begin(),
                            positions.end(),
                            startPos + static_cast<std::uint32_t>(offset)))
                    {
                        allMatch = false;
                        break;
                    }
                }

                if (allMatch)
                {
                    return true;
                }
            }

            return false;
        }

        std::size_t utf8FloorBoundary(
            std::string_view text,
            std::size_t index) noexcept
        {
            if (index >= text.size())
            {
                return text.size();
            }

            while (index > 0 &&
                   (static_cast<unsigned char>(text[index]) & 0xC0U) == 0x80U)
            {
                --index;
            }

            return index;
        }

        std::size_t utf8CeilBoundary(
            std::string_view text,
            std::size_t index) noexcept
        {
            if (index >= text.size())
            {
                return text.size();
            }

            while (index < text.size() &&
                   (static_cast<unsigned char>(text[index]) & 0xC0U) == 0x80U)
            {
                ++index;
            }

            return index;
        }

        std::string buildSnippet(
            const StoredDocument &doc,
            const std::unordered_set<std::string> &queryTerms,
            const Tokenizer &tokenizer,
            const SearchOptions &options)
        {
            if (options.maxSnippetBytes == 0)
            {
                return {};
            }

            const std::string_view source =
                !doc.text.empty()
                    ? std::string_view(doc.text)
                    : std::string_view(doc.description);

            if (source.empty())
            {
                return {};
            }

            struct MatchSpan
            {
                std::uint32_t start{0};
                std::uint32_t end{0};
            };

            std::vector<MatchSpan> matches;
            matches.reserve(32);

            tokenizer.forEach(
                source,
                [&](std::string_view term,
                    std::uint32_t,
                    std::uint32_t startOffset,
                    std::uint32_t endOffset) -> bool
                {
                    if (queryTerms.contains(std::string(term)))
                    {
                        matches.push_back(MatchSpan{startOffset, endOffset});
                    }

                    return matches.size() < 256U;
                });

            std::size_t windowStart = 0;
            std::size_t windowEnd =
                std::min(source.size(), options.maxSnippetBytes);

            if (!matches.empty())
            {
                std::size_t bestCount = 0;
                std::size_t bestAnchorStart = matches[0].start;
                std::size_t right = 0;

                for (std::size_t left = 0; left < matches.size(); ++left)
                {
                    while (right < matches.size() &&
                           matches[right].end - matches[left].start <=
                               options.maxSnippetBytes)
                    {
                        ++right;
                    }

                    const std::size_t count = right - left;

                    if (count > bestCount)
                    {
                        bestCount = count;
                        bestAnchorStart = matches[left].start;
                    }
                }

                const std::size_t leadContext = options.maxSnippetBytes / 4U;
                windowStart = bestAnchorStart > leadContext
                    ? bestAnchorStart - leadContext
                    : 0U;

                if (windowStart > 0)
                {
                    windowStart = utf8CeilBoundary(source, windowStart);

                    const std::size_t nextSpace = source.find(' ', windowStart);
                    if (nextSpace != std::string_view::npos &&
                        nextSpace + 1 <= bestAnchorStart &&
                        nextSpace - windowStart < 24U)
                    {
                        windowStart = nextSpace + 1;
                    }
                }

                windowEnd = std::min(
                    source.size(),
                    windowStart + options.maxSnippetBytes);
                windowEnd = utf8FloorBoundary(source, windowEnd);
            }
            else
            {
                windowEnd = utf8FloorBoundary(source, windowEnd);
            }

            if (windowEnd < source.size())
            {
                const std::size_t lastSpace =
                    source.substr(windowStart, windowEnd - windowStart)
                        .rfind(' ');

                if (lastSpace != std::string_view::npos &&
                    lastSpace > (windowEnd - windowStart) / 2U)
                {
                    windowEnd = windowStart + lastSpace;
                }
            }

            std::string snippet;
            snippet.reserve((windowEnd - windowStart) + 32U);

            if (windowStart > 0)
            {
                snippet.append("...");
            }

            const bool useHighlight =
                !options.highlightPrefix.empty() ||
                !options.highlightSuffix.empty();

            if (!useHighlight || matches.empty())
            {
                snippet.append(
                    source.substr(windowStart, windowEnd - windowStart));
            }
            else
            {
                std::size_t cursor = windowStart;

                for (const auto &match : matches)
                {
                    if (match.end <= windowStart)
                    {
                        continue;
                    }

                    if (match.start >= windowEnd)
                    {
                        break;
                    }

                    const std::size_t clampedStart =
                        std::max<std::size_t>(match.start, windowStart);
                    const std::size_t clampedEnd =
                        std::min<std::size_t>(match.end, windowEnd);

                    if (clampedStart > cursor)
                    {
                        snippet.append(
                            source.substr(cursor, clampedStart - cursor));
                    }

                    snippet.append(options.highlightPrefix);
                    snippet.append(
                        source.substr(clampedStart, clampedEnd - clampedStart));
                    snippet.append(options.highlightSuffix);
                    cursor = clampedEnd;
                }

                if (cursor < windowEnd)
                {
                    snippet.append(source.substr(cursor, windowEnd - cursor));
                }
            }

            if (windowEnd < source.size())
            {
                snippet.append("...");
            }

            return snippet;
        }
    } // namespace

    struct QueryEngine::Impl
    {
        DocumentStoreReader docStore;
        indexer::InvertedIndexReader index;
        Tokenizer tokenizer;
        Bm25Scorer scorer;

        Impl(
            const std::filesystem::path &directory,
            Tokenizer tok,
            Bm25Scorer bm25)
            : docStore(directory),
              index(directory),
              tokenizer(std::move(tok)),
              scorer(std::move(bm25))
        {
        }

        void filterByPhrases(
            const std::vector<std::vector<std::string>> &phrases,
            std::vector<ScoredDoc> &candidates) const
        {
            if (phrases.empty() || candidates.empty())
            {
                return;
            }

            for (const auto &phrase : phrases)
            {
                std::vector<std::vector<PositionalPosting>> termPostings(
                    phrase.size());
                std::vector<std::size_t> cursors(phrase.size(), 0);

                for (std::size_t j = 0; j < phrase.size(); ++j)
                {
                    termPostings[j] = index.readPositionalPostings(phrase[j]);

                    if (termPostings[j].empty())
                    {
                        candidates.clear();
                        return;
                    }
                }

                std::vector<ScoredDoc> filtered;
                filtered.reserve(candidates.size());

                for (const ScoredDoc &cand : candidates)
                {
                    std::vector<const PositionalPosting *> matchedDocs(
                        phrase.size(), nullptr);
                    bool allPresent = true;
                    bool allInTitle = true;

                    for (std::size_t j = 0; j < phrase.size(); ++j)
                    {
                        auto &cur = cursors[j];
                        const auto &vec = termPostings[j];

                        while (cur < vec.size() && vec[cur].docId < cand.docId)
                        {
                            ++cur;
                        }

                        if (cur >= vec.size() || vec[cur].docId != cand.docId)
                        {
                            allPresent = false;
                            break;
                        }

                        matchedDocs[j] = &vec[cur];

                        if (vec[cur].titleFreq == 0)
                        {
                            allInTitle = false;
                        }
                    }

                    if (!allPresent)
                    {
                        continue;
                    }

                    bool phraseMatched = hasBodyPhraseMatch(matchedDocs);

                    if (!phraseMatched && allInTitle)
                    {
                        const StoredDocument doc =
                            docStore.getDocument(cand.docId);
                        const std::vector<std::string> titleTokens =
                            tokenizer.tokenizeTerms(doc.title);
                        phraseMatched =
                            containsContiguousPhrase(titleTokens, phrase);
                    }

                    if (phraseMatched)
                    {
                        filtered.push_back(cand);
                    }
                }

                candidates = std::move(filtered);

                if (candidates.empty())
                {
                    return;
                }
            }
        }

        SearchResponse executeSearch(
            std::string_view query,
            const SearchOptions &options) const
        {
            if (options.limit == 0)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "Search limit must be greater than zero.");
            }

            const auto startTime = std::chrono::steady_clock::now();
            SearchResponse response;

            if (docStore.documentCount() == 0)
            {
                return response;
            }

            ParsedQuery parsed = parseQueryString(query, tokenizer);
            response.normalizedTerms = std::move(parsed.displayTerms);

            if (parsed.terms.empty())
            {
                return response;
            }

            std::vector<ParsedQuery::TermWeight> presentTerms;
            presentTerms.reserve(parsed.terms.size());

            for (auto &qt : parsed.terms)
            {
                const auto info = index.findTerm(qt.term);

                if (!info.has_value())
                {
                    if (options.defaultOperator == QueryOperator::And)
                    {
                        const auto endTime = std::chrono::steady_clock::now();
                        response.queryTimeMicros = static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                endTime - startTime)
                                .count());
                        return response;
                    }

                    continue;
                }

                qt.info = *info;
                presentTerms.push_back(std::move(qt));
            }

            if (presentTerms.empty())
            {
                const auto endTime = std::chrono::steady_clock::now();
                response.queryTimeMicros = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        endTime - startTime)
                        .count());
                return response;
            }

            const DocumentCollectionStats &colStats = docStore.stats();
            const std::uint32_t totalDocs = colStats.documentCount;
            std::vector<ScoredDoc> candidates;

            if (options.defaultOperator == QueryOperator::And)
            {
                std::sort(
                    presentTerms.begin(),
                    presentTerms.end(),
                    [](const ParsedQuery::TermWeight &a,
                       const ParsedQuery::TermWeight &b) noexcept
                    {
                        return a.info.docFreq < b.info.docFreq;
                    });

                const auto &firstTerm = presentTerms[0];
                const double firstIdf =
                    Bm25Scorer::computeIdf(totalDocs, firstTerm.info.docFreq);
                const std::vector<Posting> firstPostings =
                    index.readPostings(firstTerm.term);

                candidates.reserve(firstPostings.size());

                for (const Posting &p : firstPostings)
                {
                    const DocumentMetadata &meta = docStore.getMeta(p.docId);
                    const double s =
                        scorer.scoreTerm(
                            firstIdf, p.titleFreq, p.bodyFreq, meta, colStats) *
                        static_cast<double>(firstTerm.queryFreq);
                    candidates.push_back(ScoredDoc{p.docId, s});
                }

                for (std::size_t t = 1;
                     t < presentTerms.size() && !candidates.empty();
                     ++t)
                {
                    const auto &qt = presentTerms[t];
                    const double idf =
                        Bm25Scorer::computeIdf(totalDocs, qt.info.docFreq);
                    const std::vector<Posting> postings =
                        index.readPostings(qt.term);

                    std::vector<ScoredDoc> intersected;
                    intersected.reserve(
                        std::min(candidates.size(), postings.size()));

                    std::size_t ci = 0;
                    std::size_t pi = 0;

                    while (ci < candidates.size() && pi < postings.size())
                    {
                        if (candidates[ci].docId == postings[pi].docId)
                        {
                            const DocumentMetadata &meta =
                                docStore.getMeta(postings[pi].docId);
                            const double addScore =
                                scorer.scoreTerm(
                                    idf,
                                    postings[pi].titleFreq,
                                    postings[pi].bodyFreq,
                                    meta,
                                    colStats) *
                                static_cast<double>(qt.queryFreq);
                            intersected.push_back(ScoredDoc{
                                candidates[ci].docId,
                                candidates[ci].score + addScore
                            });
                            ++ci;
                            ++pi;
                        }
                        else if (candidates[ci].docId < postings[pi].docId)
                        {
                            ++ci;
                        }
                        else
                        {
                            ++pi;
                        }
                    }

                    candidates = std::move(intersected);
                }
            }
            else
            {
                std::size_t sumDocFreqs = 0;
                for (const auto &qt : presentTerms)
                {
                    sumDocFreqs += qt.info.docFreq;
                }

                std::unordered_map<std::uint32_t, double> scoreMap;
                scoreMap.reserve(
                    std::min<std::size_t>(sumDocFreqs, totalDocs));

                for (const auto &qt : presentTerms)
                {
                    const double idf =
                        Bm25Scorer::computeIdf(totalDocs, qt.info.docFreq);
                    const std::vector<Posting> postings =
                        index.readPostings(qt.term);

                    for (const Posting &p : postings)
                    {
                        const DocumentMetadata &meta =
                            docStore.getMeta(p.docId);
                        const double addScore =
                            scorer.scoreTerm(
                                idf,
                                p.titleFreq,
                                p.bodyFreq,
                                meta,
                                colStats) *
                            static_cast<double>(qt.queryFreq);
                        scoreMap[p.docId] += addScore;
                    }
                }

                candidates.reserve(scoreMap.size());
                for (const auto &[docId, score] : scoreMap)
                {
                    candidates.push_back(ScoredDoc{docId, score});
                }
            }

            filterByPhrases(parsed.phrases, candidates);

            response.totalHits = candidates.size();

            if (!candidates.empty() && options.offset < candidates.size())
            {
                const std::size_t remaining =
                    candidates.size() - options.offset;
                const std::size_t keepCount =
                    options.offset + std::min(options.limit, remaining);

                // Min-heap of top-K: worst element sits at top().
                auto comp = [](const ScoredDoc &a, const ScoredDoc &b) noexcept
                {
                    return isBetterDoc(a, b);
                };

                std::priority_queue<
                    ScoredDoc,
                    std::vector<ScoredDoc>,
                    decltype(comp)> topHeap(comp);

                for (const ScoredDoc &cand : candidates)
                {
                    if (topHeap.size() < keepCount)
                    {
                        topHeap.push(cand);
                    }
                    else if (isBetterDoc(cand, topHeap.top()))
                    {
                        topHeap.pop();
                        topHeap.push(cand);
                    }
                }

                std::vector<ScoredDoc> ranked;
                ranked.reserve(topHeap.size());

                while (!topHeap.empty())
                {
                    ranked.push_back(topHeap.top());
                    topHeap.pop();
                }

                std::reverse(ranked.begin(), ranked.end());

                std::unordered_set<std::string> highlightSet;
                highlightSet.reserve(presentTerms.size());
                for (const auto &qt : presentTerms)
                {
                    highlightSet.insert(qt.term);
                }

                response.results.reserve(ranked.size() - options.offset);

                for (std::size_t i = options.offset; i < ranked.size(); ++i)
                {
                    const StoredDocument doc =
                        docStore.getDocument(ranked[i].docId);

                    SearchResult item;
                    item.docId = ranked[i].docId;
                    item.score = ranked[i].score;
                    item.url = doc.url;
                    item.title = doc.title;
                    item.description = doc.description;
                    item.snippet = buildSnippet(
                        doc, highlightSet, tokenizer, options);
                    response.results.push_back(std::move(item));
                }
            }

            const auto endTime = std::chrono::steady_clock::now();
            response.queryTimeMicros = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    endTime - startTime)
                    .count());

            return response;
        }
    };

    QueryEngine::QueryEngine(
        const std::filesystem::path &indexDirectory,
        indexer::Tokenizer tokenizer,
        ranking::Bm25Scorer scorer)
        : impl_(std::make_unique<Impl>(
              indexDirectory, std::move(tokenizer), std::move(scorer)))
    {
    }

    QueryEngine::~QueryEngine() = default;
    QueryEngine::QueryEngine(QueryEngine &&) noexcept = default;
    QueryEngine &QueryEngine::operator=(QueryEngine &&) noexcept = default;

    SearchResponse QueryEngine::search(
        std::string_view query,
        const SearchOptions &options) const
    {
        return impl_->executeSearch(query, options);
    }

    std::uint32_t QueryEngine::documentCount() const noexcept
    {
        return impl_ ? impl_->docStore.documentCount() : 0;
    }

    std::size_t QueryEngine::termCount() const noexcept
    {
        return impl_ ? impl_->index.termCount() : 0;
    }
} // namespace webscout::search
