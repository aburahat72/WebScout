#include "webscout/storage/crawl_store.hpp"

#include "webscout/errors/error.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string_view>
#include <vector>

namespace webscout::storage
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        constexpr std::array<char, 4> Magic{'W', 'S', 'C', 'R'};
        constexpr std::uint32_t FormatVersion = 1;
        constexpr std::size_t IoBufferBytes = 64U * 1024U;
        constexpr std::size_t MaxRecordStringBytes = 32U * 1024U * 1024U;
        constexpr std::size_t MaxRecordLinks = 100000U;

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
                    "Crawl record string exceeds maximum serialized length.");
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

            if (len > MaxRecordStringBytes ||
                static_cast<std::size_t>(end - cursor) < len)
            {
                return false;
            }

            out.assign(cursor, len);
            cursor += len;
            return true;
        }
    } // namespace

    CrawlStoreWriter::CrawlStoreWriter(const std::filesystem::path &filePath)
        : ioBuffer_(IoBufferBytes)
    {
        if (filePath.has_parent_path())
        {
            std::error_code ec;
            std::filesystem::create_directories(filePath.parent_path(), ec);

            if (ec)
            {
                throw Error(
                    ErrorCode::STORAGE_INITIALIZATION_FAILED,
                    "Failed to create directory for crawl store: " +
                        ec.message());
            }
        }

        stream_.rdbuf()->pubsetbuf(
            ioBuffer_.data(),
            static_cast<std::streamsize>(ioBuffer_.size()));

        stream_.open(filePath, std::ios::binary | std::ios::trunc);

        if (!stream_.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_INITIALIZATION_FAILED,
                "Failed to open crawl store for writing: " +
                    filePath.string());
        }

        std::string header;
        header.reserve(8);
        header.append(Magic.data(), Magic.size());
        appendLe<std::uint32_t>(header, FormatVersion);

        stream_.write(
            header.data(),
            static_cast<std::streamsize>(header.size()));

        if (!stream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write crawl store header.");
        }
    }

    CrawlStoreWriter::~CrawlStoreWriter()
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

    void CrawlStoreWriter::write(const CrawledPage &page)
    {
        if (page.outLinks.size() > MaxRecordLinks)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Crawl record out-link count exceeds maximum limit.");
        }

        std::string payload;
        payload.reserve(
            64 + page.url.size() + page.canonicalUrl.size() +
            page.title.size() + page.description.size() +
            page.language.size() + page.text.size() +
            page.outLinks.size() * 32U);

        appendLe<std::uint64_t>(payload, page.urlHash);
        appendLe<std::uint16_t>(payload, page.statusCode);
        appendLe<std::uint64_t>(
            payload, static_cast<std::uint64_t>(page.fetchedAtEpochSeconds));

        appendString(payload, page.url);
        appendString(payload, page.canonicalUrl);
        appendString(payload, page.title);
        appendString(payload, page.description);
        appendString(payload, page.language);
        appendString(payload, page.text);

        appendLe<std::uint32_t>(
            payload, static_cast<std::uint32_t>(page.outLinks.size()));

        for (const auto &link : page.outLinks)
        {
            appendString(payload, link);
        }

        if (payload.size() > std::numeric_limits<std::uint32_t>::max())
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Crawl record payload exceeds maximum serialized size.");
        }

        const std::uint32_t payloadSize =
            static_cast<std::uint32_t>(payload.size());
        const std::uint32_t checksum =
            fnv1a32(payload.data(), payload.size());

        std::string frame;
        frame.reserve(sizeof(payloadSize) + payload.size() + sizeof(checksum));
        appendLe<std::uint32_t>(frame, payloadSize);
        frame.append(payload);
        appendLe<std::uint32_t>(frame, checksum);

        std::lock_guard<std::mutex> lock(mutex_);

        if (closed_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Cannot write to a closed crawl store.");
        }

        stream_.write(
            frame.data(),
            static_cast<std::streamsize>(frame.size()));

        if (!stream_)
        {
            throw Error(
                ErrorCode::STORAGE_WRITE_FAILED,
                "Failed to write record to crawl store.");
        }

        ++recordCount_;
    }

    void CrawlStoreWriter::flush()
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (!closed_ && stream_.is_open())
        {
            stream_.flush();

            if (!stream_)
            {
                throw Error(
                    ErrorCode::STORAGE_WRITE_FAILED,
                    "Failed to flush crawl store.");
            }
        }
    }

    void CrawlStoreWriter::close()
    {
        std::lock_guard<std::mutex> lock(mutex_);

        if (closed_)
        {
            return;
        }

        closed_ = true;

        if (stream_.is_open())
        {
            stream_.flush();
            stream_.close();
        }
    }

    std::uint64_t CrawlStoreWriter::recordCount() const noexcept
    {
        return recordCount_;
    }

    CrawlStoreReader::CrawlStoreReader(const std::filesystem::path &filePath)
        : ioBuffer_(IoBufferBytes)
    {
        stream_.rdbuf()->pubsetbuf(
            ioBuffer_.data(),
            static_cast<std::streamsize>(ioBuffer_.size()));

        stream_.open(filePath, std::ios::binary);

        if (!stream_.is_open())
        {
            throw Error(
                ErrorCode::STORAGE_FILE_NOT_FOUND,
                "Failed to open crawl store for reading: " +
                    filePath.string());
        }

        std::array<char, 8> header{};
        stream_.read(
            header.data(),
            static_cast<std::streamsize>(header.size()));

        if (stream_.gcount() != static_cast<std::streamsize>(header.size()) ||
            std::memcmp(header.data(), Magic.data(), Magic.size()) != 0)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Invalid crawl store file header.");
        }

        const char *cursor = header.data() + Magic.size();
        std::uint32_t version = 0;

        if (!readLe(cursor, header.data() + header.size(), version) ||
            version != FormatVersion)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Unsupported crawl store format version.");
        }
    }

    bool CrawlStoreReader::readNext(CrawledPage &outPage)
    {
        std::array<char, sizeof(std::uint32_t)> sizeBytes{};
        stream_.read(
            sizeBytes.data(),
            static_cast<std::streamsize>(sizeBytes.size()));

        const std::streamsize got = stream_.gcount();

        if (got == 0 && stream_.eof())
        {
            return false;
        }

        if (got != static_cast<std::streamsize>(sizeBytes.size()))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Truncated record size in crawl store.");
        }

        const char *sizeCursor = sizeBytes.data();
        std::uint32_t payloadSize = 0;
        (void)readLe(
            sizeCursor,
            sizeBytes.data() + sizeBytes.size(),
            payloadSize);

        if (payloadSize == 0 || payloadSize > MaxRecordStringBytes * 2U)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Invalid record payload size in crawl store.");
        }

        std::vector<char> buffer(payloadSize + sizeof(std::uint32_t));
        stream_.read(
            buffer.data(),
            static_cast<std::streamsize>(buffer.size()));

        if (stream_.gcount() != static_cast<std::streamsize>(buffer.size()))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Truncated record payload in crawl store.");
        }

        const char *cursor = buffer.data();
        const char *payloadEnd = buffer.data() + payloadSize;

        std::uint32_t storedChecksum = 0;
        const char *checksumCursor = payloadEnd;
        (void)readLe(
            checksumCursor,
            buffer.data() + buffer.size(),
            storedChecksum);

        if (fnv1a32(buffer.data(), payloadSize) != storedChecksum)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Checksum mismatch in crawl store record.");
        }

        CrawledPage parsed;
        std::uint64_t fetchedRaw = 0;

        if (!readLe(cursor, payloadEnd, parsed.urlHash) ||
            !readLe(cursor, payloadEnd, parsed.statusCode) ||
            !readLe(cursor, payloadEnd, fetchedRaw) ||
            !readString(cursor, payloadEnd, parsed.url) ||
            !readString(cursor, payloadEnd, parsed.canonicalUrl) ||
            !readString(cursor, payloadEnd, parsed.title) ||
            !readString(cursor, payloadEnd, parsed.description) ||
            !readString(cursor, payloadEnd, parsed.language) ||
            !readString(cursor, payloadEnd, parsed.text))
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Malformed record fields in crawl store.");
        }

        parsed.fetchedAtEpochSeconds = static_cast<std::int64_t>(fetchedRaw);

        std::uint32_t linkCount = 0;

        if (!readLe(cursor, payloadEnd, linkCount) ||
            linkCount > MaxRecordLinks)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Invalid out-link count in crawl store.");
        }

        parsed.outLinks.resize(linkCount);

        for (std::uint32_t i = 0; i < linkCount; ++i)
        {
            if (!readString(cursor, payloadEnd, parsed.outLinks[i]))
            {
                throw Error(
                    ErrorCode::STORAGE_CORRUPTED,
                    "Malformed out-link string in crawl store.");
            }
        }

        if (cursor != payloadEnd)
        {
            throw Error(
                ErrorCode::STORAGE_CORRUPTED,
                "Trailing bytes in crawl store record.");
        }

        outPage = std::move(parsed);
        return true;
    }
} // namespace webscout::storage
