#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace webscout::crawler
{
    class Url
    {
    public:
        static constexpr std::size_t DefaultMaxUrlBytes = 8192;

        Url() = default;

        [[nodiscard]]
        static Url parse(
            std::string_view input,
            std::size_t maxBytes = DefaultMaxUrlBytes);

        [[nodiscard]]
        static std::optional<Url> tryParse(
            std::string_view input,
            std::size_t maxBytes = DefaultMaxUrlBytes) noexcept;

        [[nodiscard]]
        static Url resolve(
            const Url &base,
            std::string_view reference,
            std::size_t maxBytes = DefaultMaxUrlBytes);

        [[nodiscard]]
        static std::optional<Url> tryResolve(
            const Url &base,
            std::string_view reference,
            std::size_t maxBytes = DefaultMaxUrlBytes) noexcept;

        [[nodiscard]] bool empty() const noexcept
        {
            return canonical_.empty();
        }

        [[nodiscard]] std::string_view scheme() const noexcept;
        [[nodiscard]] std::string_view host() const noexcept;
        [[nodiscard]] std::uint16_t port() const noexcept { return port_; }
        [[nodiscard]] std::uint16_t effectivePort() const noexcept;
        [[nodiscard]] std::string_view path() const noexcept;
        [[nodiscard]] std::string_view query() const noexcept;
        [[nodiscard]] std::string_view origin() const noexcept;
        [[nodiscard]] std::string_view pathAndQuery() const noexcept;

        [[nodiscard]] const std::string &toString() const noexcept
        {
            return canonical_;
        }

        [[nodiscard]] std::uint64_t hash() const noexcept
        {
            return hash_;
        }

        friend bool operator==(const Url &lhs, const Url &rhs) noexcept
        {
            return lhs.hash_ == rhs.hash_ &&
                   lhs.canonical_ == rhs.canonical_;
        }

        friend std::strong_ordering operator<=>(
            const Url &lhs,
            const Url &rhs) noexcept
        {
            return lhs.canonical_ <=> rhs.canonical_;
        }

    private:
        Url(
            std::string canonical,
            std::size_t schemeLength,
            std::size_t hostStart,
            std::size_t hostLength,
            std::size_t originEnd,
            std::size_t pathEnd,
            std::size_t queryStart,
            std::uint16_t port,
            std::uint64_t hash) noexcept;

        std::string canonical_;
        std::size_t schemeLength_{0};
        std::size_t hostStart_{0};
        std::size_t hostLength_{0};
        std::size_t originEnd_{0};
        std::size_t pathEnd_{0};
        std::size_t queryStart_{0};
        std::uint16_t port_{0};
        std::uint64_t hash_{0};
    };
} // namespace webscout::crawler

template <>
struct std::hash<webscout::crawler::Url>
{
    std::size_t operator()(const webscout::crawler::Url &url) const noexcept
    {
        return static_cast<std::size_t>(url.hash());
    }
};
