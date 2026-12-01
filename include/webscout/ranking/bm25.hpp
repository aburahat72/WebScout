#pragma once

#include "webscout/storage/document_store.hpp"

#include <cstdint>

namespace webscout::ranking
{
    struct Bm25Options
    {
        double k1{1.2};
        double titleWeight{2.5};
        double bodyWeight{1.0};
        double titleB{0.5};
        double bodyB{0.75};
    };

    class Bm25Scorer
    {
    public:
        explicit Bm25Scorer(Bm25Options options = {});

        [[nodiscard]]
        static double computeIdf(
            std::uint32_t totalDocuments,
            std::uint32_t docFreq) noexcept;

        [[nodiscard]]
        double scoreTerm(
            double idf,
            std::uint32_t titleFreq,
            std::uint32_t bodyFreq,
            const storage::DocumentMetadata &docMeta,
            const storage::DocumentCollectionStats &collectionStats) const noexcept;

        [[nodiscard]]
        const Bm25Options &options() const noexcept
        {
            return options_;
        }

    private:
        Bm25Options options_;
    };
} // namespace webscout::ranking
