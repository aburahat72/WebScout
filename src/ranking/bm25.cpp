#include "webscout/ranking/bm25.hpp"

#include "webscout/errors/error.hpp"

#include <algorithm>
#include <cmath>

namespace webscout::ranking
{
    namespace
    {
        using webscout::errors::Error;
        using webscout::errors::ErrorCode;

        double normalizeFieldFreq(
            std::uint32_t freq,
            std::uint32_t fieldLength,
            double avgFieldLength,
            double b,
            double weight) noexcept
        {
            if (freq == 0 || weight <= 0.0)
            {
                return 0.0;
            }

            double norm = 1.0;

            if (avgFieldLength > 0.0)
            {
                const double ratio =
                    static_cast<double>(fieldLength) / avgFieldLength;
                norm = (1.0 - b) + b * ratio;
                norm = std::max(norm, 0.1);
            }

            return (static_cast<double>(freq) * weight) / norm;
        }
    } // namespace

    Bm25Scorer::Bm25Scorer(Bm25Options options)
        : options_(options)
    {
        if (!std::isfinite(options_.k1) || options_.k1 < 0.0 ||
            !std::isfinite(options_.titleWeight) || options_.titleWeight < 0.0 ||
            !std::isfinite(options_.bodyWeight) || options_.bodyWeight < 0.0 ||
            !std::isfinite(options_.titleB) ||
            options_.titleB < 0.0 || options_.titleB > 1.0 ||
            !std::isfinite(options_.bodyB) ||
            options_.bodyB < 0.0 || options_.bodyB > 1.0)
        {
            throw Error(
                ErrorCode::INVALID_ARGUMENT,
                "Invalid BM25 configuration.");
        }
    }

    double Bm25Scorer::computeIdf(
        std::uint32_t totalDocuments,
        std::uint32_t docFreq) noexcept
    {
        if (totalDocuments == 0 || docFreq == 0)
        {
            return 0.0;
        }

        const double n = static_cast<double>(totalDocuments);
        const double df = static_cast<double>(std::min(docFreq, totalDocuments));
        return std::log(1.0 + (n - df + 0.5) / (df + 0.5));
    }

    double Bm25Scorer::scoreTerm(
        double idf,
        std::uint32_t titleFreq,
        std::uint32_t bodyFreq,
        const storage::DocumentMetadata &docMeta,
        const storage::DocumentCollectionStats &collectionStats) const noexcept
    {
        if (idf <= 0.0 || (titleFreq == 0 && bodyFreq == 0))
        {
            return 0.0;
        }

        const double normTitle = normalizeFieldFreq(
            titleFreq,
            docMeta.titleTokenCount,
            collectionStats.avgTitleTokens(),
            options_.titleB,
            options_.titleWeight);

        const double normBody = normalizeFieldFreq(
            bodyFreq,
            docMeta.bodyTokenCount,
            collectionStats.avgBodyTokens(),
            options_.bodyB,
            options_.bodyWeight);

        const double combinedTf = normTitle + normBody;

        if (combinedTf <= 0.0)
        {
            return 0.0;
        }

        const double numerator = combinedTf * (options_.k1 + 1.0);
        const double denominator = combinedTf + options_.k1;
        return idf * (numerator / denominator);
    }
} // namespace webscout::ranking
