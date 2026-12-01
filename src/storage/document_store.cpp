#include "webscout/storage/document_store.hpp"

#include "webscout/errors/error.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string_view>
#include <utility>

namespace webscout::storage
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        constexpr std::array<char, 4> IndexMagic{'W', 'S', 'I', 'X'};
        constexpr std::array<char, 4> DataMagic{'W', 'S', 'D', 'B'};
        constexpr std::uint32_t FormatVersion = 1;
        constexpr std::size_t IndexHeaderBytes = 32;
        constexpr std::size_t IndexEntryBytes = 40;
        constexpr std::size_t DataHeaderBytes = 8;
        constexpr std::size_t IoBufferBytes = 64U * 1024U;
        constexpr std::size_t MaxStoredFieldBytes = 32U * 1024U * 1024U;

        std::uint32_t fnv1a32(const char *data, std::size_t size) noexcept
        {
            std::uint32_t hash = 2166136261U;

            for (std::size_t i = 0; i < size; ++i)
            {
                hash ^= static_cast<unsigned char>(data[i]);
                hash *= 16777619U;
            }

            return hash;
        }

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

        void appendString(std::string &buffer, std::string_view value)
        {
            if (value.size() > std::numeric_limits<std::uint32_t>::max())
            {
                throw Error(
                    ErrorCode::STORAGE_WRITE_FAILED,
                    "Document store string exceeds maximum length.");
            }

            appendLe<std::uint32_t>(
                buffer, static_cast<std::uint32_t>(value.size()));
            buffer.append(value);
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

        bool readString(
            const char *&cursor,
            const char *end,
            std::string &out)
        {
            std::uint32_t len = 0;

            if (!readLe(cursor, end, len))
            {
                return false;
            }

            if (len > MaxStoredFieldBytes ||
                static_cast<std::size_t>(end - cursor) < len)
            {
                return false;
            }

            out.assign(cursor, len);
            cursor += len;
            return true;
        }

        std::string_view truncateUtf8(
            std::string_view text,
            std::size_t maxBytes) noexcept
        {
            if (text.size() <= maxBytes)
            {
                return text;
            }

            std::size_t end = maxBytes;

            while (end > 0 &&
                   (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U)
            {
                --end;
            }

            return text.substr(0, end);
        }
    } // namespace

    DocumentStoreWriter::DocumentStoreWriter(
        const std::filesystem::path &directory,
        DocumentStoreWriterOptions options)
        : options_(options),
          indexBuffer_(IoBufferBytes),
          dataBuffer_(IoBufferBytes)
    {
        if (options_.maxStoredTextBytes == 0 ||
            options_.maxStoredTextBytes > MaxStoredFieldBytes)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Invalid DocumentStoreWriter maxStoredTextBytes.");
        }

        std::error_code ec;
        std::filesystem::create_directories(directory, ec);

        if (ec)
        {
            throw Error(
                ErrorCode::STORAGE_INITIALIZATION_FAILED,
                "Failed to create document store directory: " + ec.message());
        }

        const std::filesystem::path indexPath = directory / "docs.idx";
        const std::filesystem::path dataPath = directory / "docs.bin";

        indexStream_.rdbuf()->pubsetbuf(
            indexBuffer_.data(),
            static_cast<std::streamsize>(indexBuffer_.size()));
        dataStream_.rdbuf()->pubsetbuf(
            dataBuffer_.data(),
            static_cast<std::streamsize>(dataBuffer_.size()));

        indexStream_.open(indexPath, std::ios::binary | std::ios::trunc);
        dataStream_.open(dataPath, std::ios::binary | std::ios::trunc);

        if (!indexStream_.is_open() || !dataStream_.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_INITIALIZATION_FAILED,
                "Failed to open document store files in: " +
                    directory.string());
        }

        std::string dataHeader;
        dataHeader.reserve(DataHeaderBytes);
        dataHeader.append(DataMagic.data(), DataMagic.size());
        appendLe<std::uint32_t>(dataHeader, FormatVersion);

        dataStream_.write(
            dataHeader.data(),
            static_cast<std::streamsize>(dataHeader.size()));

        if (!dataStream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write docs.bin header.");
        }

        currentDataOffset_ = DataHeaderBytes;

        std::lock_guard<std::mutex> lock(mutex_);
        writeIndexHeaderLocked();
    }

    DocumentStoreWriter::~DocumentStoreWriter()
    {
        try
        {
            close();
        }
        catch (...)
        {
            // Never throw from destructor.
        }
    }

    void DocumentStoreWriter::writeIndexHeaderLocked()
    {
        std::string header;
        header.reserve(IndexHeaderBytes);
        header.append(IndexMagic.data(), IndexMagic.size());
        appendLe<std::uint32_t>(header, FormatVersion);
        appendLe<std::uint32_t>(header, stats_.documentCount);
        appendLe<std::uint32_t>(header, 0U);
        appendLe<std::uint64_t>(header, stats_.totalTitleTokens);
        appendLe<std::uint64_t>(header, stats_.totalBodyTokens);

        indexStream_.seekp(0, std::ios::beg);
        indexStream_.write(
            header.data(),
            static_cast<std::streamsize>(header.size()));
        indexStream_.seekp(0, std::ios::end);

        if (!indexStream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write docs.idx header.");
        }
    }

    std::uint32_t DocumentStoreWriter::addDocument(
        const CrawledPage &page,
        std::uint32_t titleTokenCount,
        std::uint32_t bodyTokenCount)
    {
        StoredDocument doc;
        doc.meta.urlHash = page.urlHash;
        doc.meta.titleTokenCount = titleTokenCount;
        doc.meta.bodyTokenCount = bodyTokenCount;
        doc.meta.outLinkCount = static_cast<std::uint32_t>(
            std::min<std::size_t>(
                page.outLinks.size(),
                std::numeric_limits<std::uint32_t>::max()));
        doc.meta.fetchedAtEpochSeconds = page.fetchedAtEpochSeconds;
        doc.url = page.url;
        doc.canonicalUrl = page.canonicalUrl;
        doc.title = page.title;
        doc.description = page.description;
        doc.language = page.language;
        doc.text = std::string(
            truncateUtf8(page.text, options_.maxStoredTextBytes));

        return addDocument(std::move(doc));
    }

    std::uint32_t DocumentStoreWriter::addDocument(StoredDocument document)
    {
        const std::string_view storedText =
            truncateUtf8(document.text, options_.maxStoredTextBytes);

        std::string payload;
        payload.reserve(
            32 + document.url.size() + document.canonicalUrl.size() +
            document.title.size() + document.description.size() +
            document.language.size() + storedText.size());

        appendString(payload, document.url);
        appendString(payload, document.canonicalUrl);
        appendString(payload, document.title);
        appendString(payload, document.description);
        appendString(payload, document.language);
        appendString(payload, storedText);

        const std::uint32_t checksum =
            fnv1a32(payload.data(), payload.size());
        appendLe<std::uint32_t>(payload, checksum);

        if (payload.size() > std::numeric_limits<std::uint32_t>::max())
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Document record exceeds maximum binary record size.");
        }

        const std::uint32_t recordSize =
            static_cast<std::uint32_t>(payload.size());

        std::lock_guard<std::mutex> lock(mutex_);

        if (closed_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Cannot write to a closed DocumentStoreWriter.");
        }

        if (stats_.documentCount == std::numeric_limits<std::uint32_t>::max())
        {
            throw Error(
                ErrorCode::MEMORY_LIMIT_EXCEEDED,
                "DocumentStore maximum document ID capacity reached.");
        }

        const std::uint32_t docId = stats_.documentCount;
        const std::uint64_t offset = currentDataOffset_;

        dataStream_.write(
            payload.data(),
            static_cast<std::streamsize>(payload.size()));

        if (!dataStream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write record to docs.bin.");
        }

        std::string entry;
        entry.reserve(IndexEntryBytes);
        appendLe<std::uint64_t>(entry, document.meta.urlHash);
        appendLe<std::uint64_t>(entry, offset);
        appendLe<std::uint32_t>(entry, recordSize);
        appendLe<std::uint32_t>(entry, document.meta.titleTokenCount);
        appendLe<std::uint32_t>(entry, document.meta.bodyTokenCount);
        appendLe<std::uint32_t>(entry, document.meta.outLinkCount);
        appendLe<std::uint64_t>(
            entry,
            static_cast<std::uint64_t>(document.meta.fetchedAtEpochSeconds));

        indexStream_.write(
            entry.data(),
            static_cast<std::streamsize>(entry.size()));

        if (!indexStream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write entry to docs.idx.");
        }

        currentDataOffset_ += recordSize;
        ++stats_.documentCount;
        stats_.totalTitleTokens += document.meta.titleTokenCount;
        stats_.totalBodyTokens += document.meta.bodyTokenCount;

        return docId;
    }

    void DocumentStoreWriter::flush()
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (closed_)
        {
            return;
        }

        writeIndexHeaderLocked();
        dataStream_.flush();
        indexStream_.flush();

        if (!dataStream_ || !indexStream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to flush DocumentStore files.");
        }
    }

    void DocumentStoreWriter::close()
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (closed_)
        {
            return;
        }

        closed_ = true;

        if (indexStream_.is_open())
        {
            writeIndexHeaderLocked();
            indexStream_.flush();
            indexStream_.close();
        }

        if (dataStream_.is_open())
        {
            dataStream_.flush();
            dataStream_.close();
        }
    }

    DocumentCollectionStats DocumentStoreWriter::stats() const noexcept
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return stats_;
    }

    DocumentStoreReader::DocumentStoreReader(
        const std::filesystem::path &directory)
    {
        const std::filesystem::path indexPath = directory / "docs.idx";
        const std::filesystem::path dataPath = directory / "docs.bin";

        std::ifstream indexStream(indexPath, std::ios::binary | std::ios::ate);

        if (!indexStream.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_FILE_NOT_FOUND,
                "Failed to open docs.idx: " + indexPath.string());
        }

        const std::streamoff indexFileSize = indexStream.tellg();

        if (indexFileSize < static_cast<std::streamoff>(IndexHeaderBytes))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "docs.idx file is truncated.");
        }

        indexStream.seekg(0, std::ios::beg);

        std::array<char, IndexHeaderBytes> indexHeader{};
        indexStream.read(
            indexHeader.data(),
            static_cast<std::streamsize>(indexHeader.size()));

        if (indexStream.gcount() !=
                static_cast<std::streamsize>(indexHeader.size()) ||
            std::memcmp(
                indexHeader.data(), IndexMagic.data(), IndexMagic.size()) != 0)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Invalid docs.idx header.");
        }

        const char *hdrCursor = indexHeader.data() + IndexMagic.size();
        const char *hdrEnd = indexHeader.data() + indexHeader.size();
        std::uint32_t version = 0;
        std::uint32_t flags = 0;

        if (!readLe(hdrCursor, hdrEnd, version) ||
            version != FormatVersion ||
            !readLe(hdrCursor, hdrEnd, stats_.documentCount) ||
            !readLe(hdrCursor, hdrEnd, flags) ||
            !readLe(hdrCursor, hdrEnd, stats_.totalTitleTokens) ||
            !readLe(hdrCursor, hdrEnd, stats_.totalBodyTokens))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Malformed docs.idx header fields.");
        }

        const std::uint64_t expectedIndexSize =
            IndexHeaderBytes +
            static_cast<std::uint64_t>(stats_.documentCount) * IndexEntryBytes;

        if (static_cast<std::uint64_t>(indexFileSize) != expectedIndexSize)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "docs.idx size does not match header document count.");
        }

        dataStream_.open(dataPath, std::ios::binary);

        if (!dataStream_.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_FILE_NOT_FOUND,
                "Failed to open docs.bin: " + dataPath.string());
        }

        std::array<char, DataHeaderBytes> dataHeader{};
        dataStream_.read(
            dataHeader.data(),
            static_cast<std::streamsize>(dataHeader.size()));

        const char *dataHdrCursor = dataHeader.data() + DataMagic.size();
        std::uint32_t dataVersion = 0;

        if (dataStream_.gcount() !=
                static_cast<std::streamsize>(dataHeader.size()) ||
            std::memcmp(
                dataHeader.data(), DataMagic.data(), DataMagic.size()) != 0 ||
            !readLe(
                dataHdrCursor,
                dataHeader.data() + dataHeader.size(),
                dataVersion) ||
            dataVersion != FormatVersion)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Invalid docs.bin header.");
        }

        if (stats_.documentCount == 0)
        {
            return;
        }

        std::vector<char> rawEntries(
            static_cast<std::size_t>(stats_.documentCount) * IndexEntryBytes);
        indexStream.read(
            rawEntries.data(),
            static_cast<std::streamsize>(rawEntries.size()));

        if (indexStream.gcount() !=
            static_cast<std::streamsize>(rawEntries.size()))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Failed to read docs.idx entries.");
        }

        metadata_.resize(stats_.documentCount);
        const char *cursor = rawEntries.data();
        const char *end = rawEntries.data() + rawEntries.size();

        for (std::uint32_t docId = 0; docId < stats_.documentCount; ++docId)
        {
            DocumentMetadata &meta = metadata_[docId];
            meta.docId = docId;
            std::uint64_t fetchedRaw = 0;

            if (!readLe(cursor, end, meta.urlHash) ||
                !readLe(cursor, end, meta.dataOffset) ||
                !readLe(cursor, end, meta.dataSize) ||
                !readLe(cursor, end, meta.titleTokenCount) ||
                !readLe(cursor, end, meta.bodyTokenCount) ||
                !readLe(cursor, end, meta.outLinkCount) ||
                !readLe(cursor, end, fetchedRaw) ||
                meta.dataOffset < DataHeaderBytes ||
                meta.dataSize < sizeof(std::uint32_t))
            {
                throw Error(
                    ErrorCode::STORAGE_CORRUPTED,
                    "Malformed docs.idx metadata entry.");
            }

            meta.fetchedAtEpochSeconds = static_cast<std::int64_t>(fetchedRaw);
        }
    }

    const DocumentMetadata &DocumentStoreReader::getMeta(
        std::uint32_t docId) const
    {
        if (docId >= metadata_.size())
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Document ID out of range.");
        }

        return metadata_[docId];
    }

    std::optional<DocumentMetadata> DocumentStoreReader::tryGetMeta(
        std::uint32_t docId) const noexcept
    {
        if (docId >= metadata_.size())
        {
            return std::nullopt;
        }

        return metadata_[docId];
    }

    StoredDocument DocumentStoreReader::getDocument(std::uint32_t docId) const
    {
        const DocumentMetadata &meta = getMeta(docId);

        std::vector<char> buffer(meta.dataSize);

        {
            std::lock_guard<std::mutex> lock(readMutex_);
            dataStream_.clear();
            dataStream_.seekg(
                static_cast<std::streamoff>(meta.dataOffset), std::ios::beg);
            dataStream_.read(
                buffer.data(), static_cast<std::streamsize>(buffer.size()));

            if (!dataStream_ ||
                dataStream_.gcount() !=
                    static_cast<std::streamsize>(buffer.size()))
            {
                throw Error(
                    ErrorCode::STORAGE_READ_FAILED,
                    "Failed to read document payload from docs.bin.");
            }
        }

        const std::size_t payloadBytes =
            buffer.size() - sizeof(std::uint32_t);
        const char *cursor = buffer.data();
        const char *payloadEnd = buffer.data() + payloadBytes;
        const char *checksumCursor = payloadEnd;
        std::uint32_t storedChecksum = 0;

        (void)readLe(
            checksumCursor, buffer.data() + buffer.size(), storedChecksum);

        if (fnv1a32(buffer.data(), payloadBytes) != storedChecksum)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Checksum mismatch reading document from docs.bin.");
        }

        StoredDocument doc;
        doc.meta = meta;

        if (!readString(cursor, payloadEnd, doc.url) ||
            !readString(cursor, payloadEnd, doc.canonicalUrl) ||
            !readString(cursor, payloadEnd, doc.title) ||
            !readString(cursor, payloadEnd, doc.description) ||
            !readString(cursor, payloadEnd, doc.language) ||
            !readString(cursor, payloadEnd, doc.text) ||
            cursor != payloadEnd)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Malformed document fields in docs.bin.");
        }

        return doc;
    }
} // namespace webscout::storage
