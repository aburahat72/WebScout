#include "webscout/indexer/inverted_index.hpp"

#include "webscout/errors/error.hpp"
#include "webscout/storage/crawl_store.hpp"
#include "webscout/storage/document_store.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace webscout::indexer
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        constexpr std::array<char, 4> LexiconMagic{'W', 'S', 'L', 'X'};
        constexpr std::array<char, 4> PostingsMagic{'W', 'S', 'P', 'S'};
        constexpr std::uint32_t FormatVersion = 1;
        constexpr std::size_t LexiconHeaderBytes = 24;
        constexpr std::size_t PostingsHeaderBytes = 8;
        constexpr std::size_t IoBufferBytes = 64U * 1024U;

        template <typename T>
        void appendLe(std::string &buffer, T value)
        {
            const std::size_t start = buffer.size();
            buffer.resize(start + sizeof(T));

            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                buffer[start + i] = static_cast<char>(
                    (static_cast<std::uint64_t>(value) >> (i * 8U)) & 0xFFU);
            }
        }

        template <typename T>
        bool readLe(
            const char *&cursor,
            const char *end,
            T &value) noexcept
        {
            if (static_cast<std::size_t>(end - cursor) < sizeof(T))
            {
                return false;
            }

            std::uint64_t raw = 0;

            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                raw |= static_cast<std::uint64_t>(
                           static_cast<unsigned char>(cursor[i]))
                       << (i * 8U);
            }

            cursor += sizeof(T);
            value = static_cast<T>(raw);
            return true;
        }

        void appendVarInt(std::string &buffer, std::uint32_t value)
        {
            while (value >= 0x80U)
            {
                buffer.push_back(
                    static_cast<char>((value & 0x7FU) | 0x80U));
                value >>= 7U;
            }

            buffer.push_back(static_cast<char>(value));
        }

        bool readVarInt(
            const char *&cursor,
            const char *end,
            std::uint32_t &value) noexcept
        {
            std::uint32_t result = 0;
            unsigned int shift = 0;

            while (cursor < end && shift < 35U)
            {
                const unsigned char byte = static_cast<unsigned char>(*cursor++);
                result |= static_cast<std::uint32_t>(byte & 0x7FU) << shift;

                if ((byte & 0x80U) == 0U)
                {
                    value = result;
                    return true;
                }

                shift += 7U;
            }

            return false;
        }

        struct RawSegmentEntry
        {
            std::string term;
            std::uint32_t docFreq{0};
            std::uint64_t postingsOffset{0};
            std::uint32_t postingsBytes{0};
        };

        void writeLexiconAndPostingsHeader(
            std::ofstream &lexStream,
            std::ofstream &pstStream,
            std::uint64_t termCount,
            std::uint64_t totalPostings)
        {
            std::string lexHeader;
            lexHeader.reserve(LexiconHeaderBytes);
            lexHeader.append(LexiconMagic.data(), LexiconMagic.size());
            appendLe<std::uint32_t>(lexHeader, FormatVersion);
            appendLe<std::uint64_t>(lexHeader, termCount);
            appendLe<std::uint64_t>(lexHeader, totalPostings);

            lexStream.seekp(0, std::ios::beg);
            lexStream.write(
                lexHeader.data(),
                static_cast<std::streamsize>(lexHeader.size()));
            lexStream.seekp(0, std::ios::end);

            std::string pstHeader;
            pstHeader.reserve(PostingsHeaderBytes);
            pstHeader.append(PostingsMagic.data(), PostingsMagic.size());
            appendLe<std::uint32_t>(pstHeader, FormatVersion);

            pstStream.seekp(0, std::ios::beg);
            pstStream.write(
                pstHeader.data(),
                static_cast<std::streamsize>(pstHeader.size()));
            pstStream.seekp(0, std::ios::end);
        }

        void appendLexiconEntry(
            std::ofstream &lexStream,
            std::string_view term,
            std::uint32_t docFreq,
            std::uint64_t postingsOffset,
            std::uint32_t postingsBytes)
        {
            if (term.size() > std::numeric_limits<std::uint16_t>::max())
            {
                throw Error(
                    ErrorCode::INDEX_WRITE_FAILED,
                    "Term exceeds maximum serialized length.");
            }

            std::string record;
            record.reserve(18 + term.size());
            appendLe<std::uint16_t>(
                record, static_cast<std::uint16_t>(term.size()));
            record.append(term);
            appendLe<std::uint32_t>(record, docFreq);
            appendLe<std::uint64_t>(record, postingsOffset);
            appendLe<std::uint32_t>(record, postingsBytes);

            lexStream.write(
                record.data(),
                static_cast<std::streamsize>(record.size()));

            if (!lexStream)
            {
                throw Error(
                    ErrorCode::INDEX_WRITE_FAILED,
                    "Failed to write lexicon entry.");
            }
        }

        class SegmentCursor
        {
        public:
            SegmentCursor(
                const std::filesystem::path &lexPath,
                const std::filesystem::path &pstPath)
                : lexBuffer_(IoBufferBytes),
                  pstBuffer_(IoBufferBytes)
            {
                lexStream_.rdbuf()->pubsetbuf(
                    lexBuffer_.data(),
                    static_cast<std::streamsize>(lexBuffer_.size()));
                pstStream_.rdbuf()->pubsetbuf(
                    pstBuffer_.data(),
                    static_cast<std::streamsize>(pstBuffer_.size()));

                lexStream_.open(lexPath, std::ios::binary);
                pstStream_.open(pstPath, std::ios::binary);

                if (!lexStream_.is_open() || !pstStream_.is_open())
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Failed to open segment files for merging.");
                }

                std::array<char, LexiconHeaderBytes> lexHdr{};
                lexStream_.read(
                    lexHdr.data(),
                    static_cast<std::streamsize>(lexHdr.size()));

                const char *cursor = lexHdr.data() + LexiconMagic.size();
                const char *end = lexHdr.data() + lexHdr.size();
                std::uint32_t version = 0;
                std::uint64_t totalPostings = 0;

                if (lexStream_.gcount() !=
                        static_cast<std::streamsize>(lexHdr.size()) ||
                    std::memcmp(
                        lexHdr.data(),
                        LexiconMagic.data(),
                        LexiconMagic.size()) != 0 ||
                    !readLe(cursor, end, version) ||
                    version != FormatVersion ||
                    !readLe(cursor, end, remainingTerms_) ||
                    !readLe(cursor, end, totalPostings))
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Corrupted segment lexicon header.");
                }

                std::array<char, PostingsHeaderBytes> pstHdr{};
                pstStream_.read(
                    pstHdr.data(),
                    static_cast<std::streamsize>(pstHdr.size()));

                const char *pCursor = pstHdr.data() + PostingsMagic.size();
                std::uint32_t pstVersion = 0;

                if (pstStream_.gcount() !=
                        static_cast<std::streamsize>(pstHdr.size()) ||
                    std::memcmp(
                        pstHdr.data(),
                        PostingsMagic.data(),
                        PostingsMagic.size()) != 0 ||
                    !readLe(
                        pCursor,
                        pstHdr.data() + pstHdr.size(),
                        pstVersion) ||
                    pstVersion != FormatVersion)
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Corrupted segment postings header.");
                }

                (void)advance();
            }

            [[nodiscard]] bool valid() const noexcept { return valid_; }

            [[nodiscard]] const RawSegmentEntry &current() const noexcept
            {
                return current_;
            }

            std::vector<PositionalPosting> readCurrentPostings()
            {
                std::vector<char> raw(current_.postingsBytes);
                pstStream_.seekg(
                    static_cast<std::streamoff>(current_.postingsOffset),
                    std::ios::beg);
                pstStream_.read(
                    raw.data(), static_cast<std::streamsize>(raw.size()));

                if (pstStream_.gcount() !=
                    static_cast<std::streamsize>(raw.size()))
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Truncated segment postings block.");
                }

                std::vector<PositionalPosting> postings;
                postings.reserve(current_.docFreq);

                const char *cursor = raw.data();
                const char *end = raw.data() + raw.size();
                std::uint32_t prevDocId = 0;

                for (std::uint32_t i = 0; i < current_.docFreq; ++i)
                {
                    std::uint32_t deltaDoc = 0;
                    std::uint32_t titleFreq = 0;
                    std::uint32_t bodyFreq = 0;
                    std::uint32_t posCount = 0;

                    if (!readVarInt(cursor, end, deltaDoc) ||
                        !readVarInt(cursor, end, titleFreq) ||
                        !readVarInt(cursor, end, bodyFreq) ||
                        !readVarInt(cursor, end, posCount))
                    {
                        throw Error(
                            ErrorCode::INDEX_CORRUPTED,
                            "Malformed segment posting entry.");
                    }

                    PositionalPosting posting;
                    posting.docId = i == 0 ? deltaDoc : prevDocId + deltaDoc;
                    prevDocId = posting.docId;
                    posting.titleFreq = titleFreq;
                    posting.bodyFreq = bodyFreq;
                    posting.bodyPositions.reserve(posCount);

                    std::uint32_t prevPos = 0;

                    for (std::uint32_t p = 0; p < posCount; ++p)
                    {
                        std::uint32_t deltaPos = 0;

                        if (!readVarInt(cursor, end, deltaPos))
                        {
                            throw Error(
                                ErrorCode::INDEX_CORRUPTED,
                                "Malformed position delta in segment.");
                        }

                        const std::uint32_t pos =
                            p == 0 ? deltaPos : prevPos + deltaPos;
                        prevPos = pos;
                        posting.bodyPositions.push_back(pos);
                    }

                    postings.push_back(std::move(posting));
                }

                return postings;
            }

            bool advance()
            {
                if (remainingTerms_ == 0)
                {
                    valid_ = false;
                    return false;
                }

                std::uint16_t termLen = 0;
                std::array<char, 2> lenBuf{};
                lexStream_.read(lenBuf.data(), 2);

                if (lexStream_.gcount() != 2)
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Truncated segment lexicon entry.");
                }

                const char *lenCursor = lenBuf.data();
                (void)readLe(lenCursor, lenBuf.data() + 2, termLen);

                current_.term.resize(termLen);
                if (termLen > 0)
                {
                    lexStream_.read(current_.term.data(), termLen);

                    if (lexStream_.gcount() != termLen)
                    {
                        throw Error(
                            ErrorCode::INDEX_CORRUPTED,
                            "Truncated segment term bytes.");
                    }
                }

                std::array<char, 16> tail{};
                lexStream_.read(tail.data(), 16);

                if (lexStream_.gcount() != 16)
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Truncated segment lexicon metadata.");
                }

                const char *tailCursor = tail.data();
                const char *tailEnd = tail.data() + 16;

                (void)readLe(tailCursor, tailEnd, current_.docFreq);
                (void)readLe(tailCursor, tailEnd, current_.postingsOffset);
                (void)readLe(tailCursor, tailEnd, current_.postingsBytes);

                --remainingTerms_;
                valid_ = true;
                return true;
            }

        private:
            std::vector<char> lexBuffer_;
            std::vector<char> pstBuffer_;
            std::ifstream lexStream_;
            std::ifstream pstStream_;
            std::uint64_t remainingTerms_{0};
            RawSegmentEntry current_;
            bool valid_{false};
        };

        void encodePositionalPostings(
            const std::vector<PositionalPosting> &postings,
            std::string &encodedOut)
        {
            encodedOut.clear();
            std::uint32_t prevDocId = 0;

            for (std::size_t i = 0; i < postings.size(); ++i)
            {
                const PositionalPosting &p = postings[i];
                const std::uint32_t deltaDoc =
                    i == 0 ? p.docId : p.docId - prevDocId;
                prevDocId = p.docId;

                appendVarInt(encodedOut, deltaDoc);
                appendVarInt(encodedOut, p.titleFreq);
                appendVarInt(encodedOut, p.bodyFreq);
                appendVarInt(
                    encodedOut,
                    static_cast<std::uint32_t>(p.bodyPositions.size()));

                std::uint32_t prevPos = 0;

                for (std::size_t k = 0; k < p.bodyPositions.size(); ++k)
                {
                    const std::uint32_t deltaPos =
                        k == 0 ? p.bodyPositions[k]
                               : p.bodyPositions[k] - prevPos;
                    prevPos = p.bodyPositions[k];
                    appendVarInt(encodedOut, deltaPos);
                }
            }
        }
    } // namespace

    struct InvertedIndexWriter::Impl
    {
        struct InMemoryTerm
        {
            std::vector<PositionalPosting> postings;
        };

        std::filesystem::path directory;
        Tokenizer tokenizer;
        InvertedIndexWriterOptions options;

        std::unordered_map<std::string, InMemoryTerm> terms;
        std::size_t estimatedBytes{0};

        std::uint64_t documentsIndexed{0};
        std::uint64_t totalPostings{0};
        std::uint32_t lastDocId{0};
        bool hasLastDocId{false};
        bool finished{false};

        std::vector<std::pair<std::filesystem::path, std::filesystem::path>>
            segmentFiles;

        Impl(
            std::filesystem::path dir,
            Tokenizer tok,
            InvertedIndexWriterOptions opts)
            : directory(std::move(dir)),
              tokenizer(std::move(tok)),
              options(opts)
        {
            if (options.memoryBudgetBytes == 0)
            {
                throw Error(
                    ErrorCode::INVALID_ARGUMENT,
                    "InvertedIndex memoryBudgetBytes must be greater than zero.");
            }

            std::error_code ec;
            std::filesystem::create_directories(directory, ec);

            if (ec)
            {
                throw Error(
                    ErrorCode::INDEX_INITIALIZATION_FAILED,
                    "Failed to create index directory: " + ec.message());
            }
        }

        void flushSegment()
        {
            if (terms.empty())
            {
                return;
            }

            std::vector<std::string> sortedTerms;
            sortedTerms.reserve(terms.size());

            for (const auto &[term, _] : terms)
            {
                sortedTerms.push_back(term);
            }

            std::sort(sortedTerms.begin(), sortedTerms.end());

            const std::size_t segIndex = segmentFiles.size();
            const std::filesystem::path lexPath =
                directory / ("seg_" + std::to_string(segIndex) + ".lex");
            const std::filesystem::path pstPath =
                directory / ("seg_" + std::to_string(segIndex) + ".pst");

            std::vector<char> lexBuf(IoBufferBytes);
            std::vector<char> pstBuf(IoBufferBytes);
            std::ofstream lexStream;
            std::ofstream pstStream;

            lexStream.rdbuf()->pubsetbuf(
                lexBuf.data(), static_cast<std::streamsize>(lexBuf.size()));
            pstStream.rdbuf()->pubsetbuf(
                pstBuf.data(), static_cast<std::streamsize>(pstBuf.size()));

            lexStream.open(lexPath, std::ios::binary | std::ios::trunc);
            pstStream.open(pstPath, std::ios::binary | std::ios::trunc);

            if (!lexStream.is_open() || !pstStream.is_open())
            {
                throw Error(
                    ErrorCode::INDEX_WRITE_FAILED,
                    "Failed to open segment files for writing.");
            }

            std::uint64_t segPostingsCount = 0;

            for (const auto &term : sortedTerms)
            {
                segPostingsCount += terms.at(term).postings.size();
            }

            writeLexiconAndPostingsHeader(
                lexStream,
                pstStream,
                sortedTerms.size(),
                segPostingsCount);

            std::uint64_t pstOffset = PostingsHeaderBytes;
            std::string encoded;

            for (const auto &term : sortedTerms)
            {
                const auto &termData = terms.at(term);
                encodePositionalPostings(termData.postings, encoded);

                const std::uint32_t encodedLen =
                    static_cast<std::uint32_t>(encoded.size());

                pstStream.write(
                    encoded.data(),
                    static_cast<std::streamsize>(encoded.size()));

                if (!pstStream)
                {
                    throw Error(
                        ErrorCode::INDEX_WRITE_FAILED,
                        "Failed to write postings to segment.");
                }

                appendLexiconEntry(
                    lexStream,
                    term,
                    static_cast<std::uint32_t>(termData.postings.size()),
                    pstOffset,
                    encodedLen);

                pstOffset += encodedLen;
            }

            lexStream.flush();
            pstStream.flush();
            lexStream.close();
            pstStream.close();

            segmentFiles.emplace_back(lexPath, pstPath);
            terms.clear();
            estimatedBytes = 0;
        }

        IndexBuildStats mergeAndFinalize()
        {
            flushSegment();

            const std::filesystem::path finalLex = directory / "lexicon.bin";
            const std::filesystem::path finalPst = directory / "postings.bin";

            if (segmentFiles.empty())
            {
                std::ofstream lexStream(finalLex, std::ios::binary | std::ios::trunc);
                std::ofstream pstStream(finalPst, std::ios::binary | std::ios::trunc);
                writeLexiconAndPostingsHeader(lexStream, pstStream, 0, 0);
                return IndexBuildStats{documentsIndexed, 0, 0, 0};
            }

            const std::uint64_t flushedCount = segmentFiles.size();

            if (segmentFiles.size() == 1)
            {
                std::error_code ec;
                std::filesystem::rename(segmentFiles[0].first, finalLex, ec);
                if (ec)
                {
                    throw Error(
                        ErrorCode::INDEX_WRITE_FAILED,
                        "Failed to finalize lexicon.bin: " + ec.message());
                }

                std::filesystem::rename(segmentFiles[0].second, finalPst, ec);
                if (ec)
                {
                    throw Error(
                        ErrorCode::INDEX_WRITE_FAILED,
                        "Failed to finalize postings.bin: " + ec.message());
                }

                SegmentCursor counter(finalLex, finalPst);
                std::uint64_t uniqueCount = 0;
                while (counter.valid())
                {
                    ++uniqueCount;
                    (void)counter.advance();
                }

                segmentFiles.clear();
                return IndexBuildStats{
                    documentsIndexed,
                    uniqueCount,
                    totalPostings,
                    flushedCount
                };
            }

            // K-way merge across multiple segments.
            std::vector<std::unique_ptr<SegmentCursor>> cursors;
            cursors.reserve(segmentFiles.size());

            for (const auto &[lexPath, pstPath] : segmentFiles)
            {
                cursors.push_back(
                    std::make_unique<SegmentCursor>(lexPath, pstPath));
            }

            struct HeapItem
            {
                std::string term;
                std::size_t cursorIndex;

                bool operator>(const HeapItem &other) const noexcept
                {
                    if (term != other.term)
                    {
                        return term > other.term;
                    }

                    return cursorIndex > other.cursorIndex;
                }
            };

            std::priority_queue<
                HeapItem,
                std::vector<HeapItem>,
                std::greater<HeapItem>> minHeap;

            for (std::size_t i = 0; i < cursors.size(); ++i)
            {
                if (cursors[i]->valid())
                {
                    minHeap.push(HeapItem{cursors[i]->current().term, i});
                }
            }

            std::vector<char> lexBuf(IoBufferBytes);
            std::vector<char> pstBuf(IoBufferBytes);
            std::ofstream lexStream;
            std::ofstream pstStream;

            lexStream.rdbuf()->pubsetbuf(
                lexBuf.data(), static_cast<std::streamsize>(lexBuf.size()));
            pstStream.rdbuf()->pubsetbuf(
                pstBuf.data(), static_cast<std::streamsize>(pstBuf.size()));

            lexStream.open(finalLex, std::ios::binary | std::ios::trunc);
            pstStream.open(finalPst, std::ios::binary | std::ios::trunc);

            if (!lexStream.is_open() || !pstStream.is_open())
            {
                throw Error(
                    ErrorCode::INDEX_WRITE_FAILED,
                    "Failed to open final index files.");
            }

            writeLexiconAndPostingsHeader(lexStream, pstStream, 0, 0);
            std::uint64_t pstOffset = PostingsHeaderBytes;
            std::uint64_t uniqueTermCount = 0;
            std::string encoded;

            while (!minHeap.empty())
            {
                const std::string currentTerm = minHeap.top().term;
                std::vector<PositionalPosting> mergedPostings;

                while (!minHeap.empty() && minHeap.top().term == currentTerm)
                {
                    const std::size_t idx = minHeap.top().cursorIndex;
                    minHeap.pop();

                    auto segPostings = cursors[idx]->readCurrentPostings();
                    mergedPostings.insert(
                        mergedPostings.end(),
                        std::make_move_iterator(segPostings.begin()),
                        std::make_move_iterator(segPostings.end()));

                    if (cursors[idx]->advance())
                    {
                        minHeap.push(
                            HeapItem{cursors[idx]->current().term, idx});
                    }
                }

                std::sort(
                    mergedPostings.begin(),
                    mergedPostings.end(),
                    [](const PositionalPosting &a, const PositionalPosting &b)
                    {
                        return a.docId < b.docId;
                    });

                encodePositionalPostings(mergedPostings, encoded);
                const std::uint32_t encodedLen =
                    static_cast<std::uint32_t>(encoded.size());

                pstStream.write(
                    encoded.data(),
                    static_cast<std::streamsize>(encoded.size()));

                appendLexiconEntry(
                    lexStream,
                    currentTerm,
                    static_cast<std::uint32_t>(mergedPostings.size()),
                    pstOffset,
                    encodedLen);

                pstOffset += encodedLen;
                ++uniqueTermCount;
            }

            writeLexiconAndPostingsHeader(
                lexStream, pstStream, uniqueTermCount, totalPostings);

            lexStream.flush();
            pstStream.flush();
            lexStream.close();
            pstStream.close();

            cursors.clear();

            for (const auto &[lexPath, pstPath] : segmentFiles)
            {
                std::error_code ec;
                std::filesystem::remove(lexPath, ec);
                std::filesystem::remove(pstPath, ec);
            }

            segmentFiles.clear();

            return IndexBuildStats{
                documentsIndexed,
                uniqueTermCount,
                totalPostings,
                flushedCount
            };
        }
    };

    InvertedIndexWriter::InvertedIndexWriter(
        const std::filesystem::path &directory,
        Tokenizer tokenizer,
        InvertedIndexWriterOptions options)
        : impl_(std::make_unique<Impl>(
              directory, std::move(tokenizer), options))
    {
    }

    InvertedIndexWriter::~InvertedIndexWriter() = default;

    std::pair<std::uint32_t, std::uint32_t> InvertedIndexWriter::addDocument(
        std::uint32_t docId,
        std::string_view title,
        std::string_view body)
    {
        if (impl_->finished)
        {
            throw Error(
                ErrorCode::INDEX_WRITE_FAILED,
                "Cannot add document after InvertedIndexWriter::finish().");
        }

        if (impl_->hasLastDocId && docId <= impl_->lastDocId)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Document IDs added to InvertedIndexWriter must be strictly increasing.");
        }

        impl_->hasLastDocId = true;
        impl_->lastDocId = docId;

        struct DocTermEntry
        {
            std::uint32_t titleFreq{0};
            std::uint32_t bodyFreq{0};
            std::vector<std::uint32_t> positions;
        };

        std::unordered_map<std::string, DocTermEntry> docTerms;
        std::uint32_t titleTokens = 0;
        std::uint32_t bodyTokens = 0;

        impl_->tokenizer.forEach(
            title,
            [&](std::string_view term,
                std::uint32_t,
                std::uint32_t,
                std::uint32_t) -> bool
            {
                ++titleTokens;
                ++docTerms[std::string(term)].titleFreq;
                return true;
            });

        impl_->tokenizer.forEach(
            body,
            [&](std::string_view term,
                std::uint32_t position,
                std::uint32_t,
                std::uint32_t) -> bool
            {
                ++bodyTokens;
                DocTermEntry &entry = docTerms[std::string(term)];
                ++entry.bodyFreq;

                if (impl_->options.storePositions &&
                    entry.positions.size() <
                        impl_->options.maxPositionsPerDocTerm)
                {
                    entry.positions.push_back(position);
                }

                return true;
            });

        for (auto &[term, entry] : docTerms)
        {
            auto [it, inserted] = impl_->terms.try_emplace(term);

            if (inserted)
            {
                impl_->estimatedBytes +=
                    term.size() + sizeof(Impl::InMemoryTerm) + 32U;
            }

            PositionalPosting posting;
            posting.docId = docId;
            posting.titleFreq = entry.titleFreq;
            posting.bodyFreq = entry.bodyFreq;
            posting.bodyPositions = std::move(entry.positions);

            impl_->estimatedBytes +=
                sizeof(PositionalPosting) +
                posting.bodyPositions.size() * sizeof(std::uint32_t);

            it->second.postings.push_back(std::move(posting));
            ++impl_->totalPostings;
        }

        ++impl_->documentsIndexed;

        if (impl_->estimatedBytes >= impl_->options.memoryBudgetBytes)
        {
            impl_->flushSegment();
        }

        return {titleTokens, bodyTokens};
    }

    void InvertedIndexWriter::flushSegment()
    {
        impl_->flushSegment();
    }

    IndexBuildStats InvertedIndexWriter::finish()
    {
        if (impl_->finished)
        {
            throw Error(
                ErrorCode::INDEX_WRITE_FAILED,
                "InvertedIndexWriter::finish() has already been called.");
        }

        impl_->finished = true;
        return impl_->mergeAndFinalize();
    }

    InvertedIndexReader::InvertedIndexReader(
        const std::filesystem::path &directory)
    {
        const std::filesystem::path lexPath = directory / "lexicon.bin";
        const std::filesystem::path pstPath = directory / "postings.bin";

        std::ifstream lexStream(lexPath, std::ios::binary | std::ios::ate);

        if (!lexStream.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_FILE_NOT_FOUND,
                "Failed to open lexicon.bin: " + lexPath.string());
        }

        const std::streamoff lexSize = lexStream.tellg();

        if (lexSize < static_cast<std::streamoff>(LexiconHeaderBytes))
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "lexicon.bin is truncated.");
        }

        lexStream.seekg(0, std::ios::beg);

        std::vector<char> rawLex(static_cast<std::size_t>(lexSize));
        lexStream.read(rawLex.data(), lexSize);

        if (lexStream.gcount() != lexSize)
        {
            throw Error(
                ErrorCode::STORAGE_READ_FAILED,
                "Failed to read lexicon.bin.");
        }

        const char *cursor = rawLex.data();
        const char *end = rawLex.data() + rawLex.size();

        if (std::memcmp(cursor, LexiconMagic.data(), LexiconMagic.size()) != 0)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Invalid lexicon.bin header.");
        }

        cursor += LexiconMagic.size();

        std::uint32_t version = 0;
        std::uint64_t termCountVal = 0;

        if (!readLe(cursor, end, version) ||
            version != FormatVersion ||
            !readLe(cursor, end, termCountVal) ||
            !readLe(cursor, end, totalPostings_))
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Malformed lexicon.bin header.");
        }

        postingsStream_.open(pstPath, std::ios::binary);

        if (!postingsStream_.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_FILE_NOT_FOUND,
                "Failed to open postings.bin: " + pstPath.string());
        }

        std::array<char, PostingsHeaderBytes> pstHdr{};
        postingsStream_.read(
            pstHdr.data(),
            static_cast<std::streamsize>(pstHdr.size()));

        const char *pstCursor = pstHdr.data() + PostingsMagic.size();
        std::uint32_t pstVersion = 0;

        if (postingsStream_.gcount() !=
                static_cast<std::streamsize>(pstHdr.size()) ||
            std::memcmp(
                pstHdr.data(),
                PostingsMagic.data(),
                PostingsMagic.size()) != 0 ||
            !readLe(
                pstCursor,
                pstHdr.data() + pstHdr.size(),
                pstVersion) ||
            pstVersion != FormatVersion)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Invalid postings.bin header.");
        }

        if (termCountVal > static_cast<std::uint64_t>(end - cursor) / 18ULL)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "lexicon.bin term count exceeds file size.");
        }

        entries_.reserve(static_cast<std::size_t>(termCountVal));
        termArena_.reserve(static_cast<std::size_t>(end - cursor));

        for (std::uint64_t i = 0; i < termCountVal; ++i)
        {
            std::uint16_t termLen = 0;

            if (!readLe(cursor, end, termLen) ||
                static_cast<std::size_t>(end - cursor) < termLen)
            {
                throw Error(
                    ErrorCode::INDEX_CORRUPTED,
                    "Malformed lexicon term entry.");
            }

            const std::uint32_t termOffset =
                static_cast<std::uint32_t>(termArena_.size());
            termArena_.append(cursor, termLen);
            cursor += termLen;

            LexiconEntry entry;
            entry.termOffset = termOffset;
            entry.termLength = termLen;

            if (!readLe(cursor, end, entry.docFreq) ||
                !readLe(cursor, end, entry.postingsOffset) ||
                !readLe(cursor, end, entry.postingsBytes) ||
                entry.postingsOffset < PostingsHeaderBytes)
            {
                throw Error(
                    ErrorCode::INDEX_CORRUPTED,
                    "Malformed lexicon metadata entry.");
            }

            entries_.push_back(entry);
        }

        if (cursor != end)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Trailing bytes in lexicon.bin.");
        }
    }

    std::string_view InvertedIndexReader::entryTerm(
        const LexiconEntry &entry) const noexcept
    {
        return std::string_view(
            termArena_.data() + entry.termOffset,
            entry.termLength);
    }

    std::optional<TermInfo> InvertedIndexReader::findTerm(
        std::string_view term) const noexcept
    {
        const auto it = std::lower_bound(
            entries_.begin(),
            entries_.end(),
            term,
            [this](const LexiconEntry &entry, std::string_view target) noexcept
            {
                return entryTerm(entry) < target;
            });

        if (it == entries_.end() || entryTerm(*it) != term)
        {
            return std::nullopt;
        }

        return TermInfo{
            it->docFreq,
            it->postingsOffset,
            it->postingsBytes
        };
    }

    std::vector<char> InvertedIndexReader::readRawPostings(
        const TermInfo &info) const
    {
        std::vector<char> raw(info.postingsBytes);

        {
            std::lock_guard<std::mutex> lock(readMutex_);
            postingsStream_.clear();
            postingsStream_.seekg(
                static_cast<std::streamoff>(info.postingsOffset),
                std::ios::beg);
            postingsStream_.read(
                raw.data(), static_cast<std::streamsize>(raw.size()));

            if (!postingsStream_ ||
                postingsStream_.gcount() !=
                    static_cast<std::streamsize>(raw.size()))
            {
                throw Error(
                    ErrorCode::STORAGE_READ_FAILED,
                    "Failed to read postings block from postings.bin.");
            }
        }

        return raw;
    }

    std::vector<Posting> InvertedIndexReader::readPostings(
        std::string_view term) const
    {
        const auto info = findTerm(term);

        if (!info.has_value())
        {
            return {};
        }

        const std::vector<char> raw = readRawPostings(*info);
        std::vector<Posting> postings;
        postings.reserve(info->docFreq);

        const char *cursor = raw.data();
        const char *end = raw.data() + raw.size();
        std::uint32_t prevDocId = 0;

        for (std::uint32_t i = 0; i < info->docFreq; ++i)
        {
            std::uint32_t deltaDoc = 0;
            std::uint32_t titleFreq = 0;
            std::uint32_t bodyFreq = 0;
            std::uint32_t posCount = 0;

            if (!readVarInt(cursor, end, deltaDoc) ||
                !readVarInt(cursor, end, titleFreq) ||
                !readVarInt(cursor, end, bodyFreq) ||
                !readVarInt(cursor, end, posCount))
            {
                throw Error(
                    ErrorCode::INDEX_CORRUPTED,
                    "Malformed posting entry in postings.bin.");
            }

            const std::uint32_t docId =
                i == 0 ? deltaDoc : prevDocId + deltaDoc;
            prevDocId = docId;

            for (std::uint32_t p = 0; p < posCount; ++p)
            {
                std::uint32_t ignoredDelta = 0;

                if (!readVarInt(cursor, end, ignoredDelta))
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Malformed position entry in postings.bin.");
                }
            }

            postings.push_back(Posting{docId, titleFreq, bodyFreq});
        }

        if (cursor != end)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Trailing bytes in postings block.");
        }

        return postings;
    }

    std::vector<PositionalPosting> InvertedIndexReader::readPositionalPostings(
        std::string_view term) const
    {
        const auto info = findTerm(term);

        if (!info.has_value())
        {
            return {};
        }

        const std::vector<char> raw = readRawPostings(*info);
        std::vector<PositionalPosting> postings;
        postings.reserve(info->docFreq);

        const char *cursor = raw.data();
        const char *end = raw.data() + raw.size();
        std::uint32_t prevDocId = 0;

        for (std::uint32_t i = 0; i < info->docFreq; ++i)
        {
            std::uint32_t deltaDoc = 0;
            std::uint32_t titleFreq = 0;
            std::uint32_t bodyFreq = 0;
            std::uint32_t posCount = 0;

            if (!readVarInt(cursor, end, deltaDoc) ||
                !readVarInt(cursor, end, titleFreq) ||
                !readVarInt(cursor, end, bodyFreq) ||
                !readVarInt(cursor, end, posCount))
            {
                throw Error(
                    ErrorCode::INDEX_CORRUPTED,
                    "Malformed positional posting in postings.bin.");
            }

            PositionalPosting posting;
            posting.docId = i == 0 ? deltaDoc : prevDocId + deltaDoc;
            prevDocId = posting.docId;
            posting.titleFreq = titleFreq;
            posting.bodyFreq = bodyFreq;
            posting.bodyPositions.reserve(posCount);

            std::uint32_t prevPos = 0;

            for (std::uint32_t p = 0; p < posCount; ++p)
            {
                std::uint32_t deltaPos = 0;

                if (!readVarInt(cursor, end, deltaPos))
                {
                    throw Error(
                        ErrorCode::INDEX_CORRUPTED,
                        "Malformed position entry in postings.bin.");
                }

                const std::uint32_t pos =
                    p == 0 ? deltaPos : prevPos + deltaPos;
                prevPos = pos;
                posting.bodyPositions.push_back(pos);
            }

            postings.push_back(std::move(posting));
        }

        if (cursor != end)
        {
            throw Error(
                ErrorCode::INDEX_CORRUPTED,
                "Trailing bytes in postings block.");
        }

        return postings;
    }

    IndexBuildStats buildIndexFromCrawlStore(
        const std::filesystem::path &crawlStorePath,
        const std::filesystem::path &indexDirectory,
        const Tokenizer &tokenizer,
        InvertedIndexWriterOptions indexOptions)
    {
        storage::CrawlStoreReader crawlReader(crawlStorePath);
        storage::DocumentStoreWriter docWriter(indexDirectory);
        InvertedIndexWriter indexWriter(
            indexDirectory, tokenizer, indexOptions);

        storage::CrawledPage page;
        std::uint32_t nextDocId = 0;

        while (crawlReader.readNext(page))
        {
            const auto [titleTokens, bodyTokens] =
                indexWriter.addDocument(nextDocId, page.title, page.text);
            (void)docWriter.addDocument(page, titleTokens, bodyTokens);
            ++nextDocId;
        }

        docWriter.close();
        return indexWriter.finish();
    }
} // namespace webscout::indexer
