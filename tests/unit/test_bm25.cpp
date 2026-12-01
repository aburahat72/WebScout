#include "webscout/errors/error.hpp"
#include "webscout/ranking/bm25.hpp"

#include <gtest/gtest.h>

namespace webscout::ranking
{
    TEST(Bm25Test, ComputesPositiveSmoothedIdfAndOrdersByRarity)
    {
        const double rareIdf = Bm25Scorer::computeIdf(100, 2);
        const double commonIdf = Bm25Scorer::computeIdf(100, 80);

        EXPECT_GT(rareIdf, commonIdf);
        EXPECT_GT(commonIdf, 0.0);
        EXPECT_DOUBLE_EQ(Bm25Scorer::computeIdf(0, 1), 0.0);
        EXPECT_DOUBLE_EQ(Bm25Scorer::computeIdf(10, 0), 0.0);
    }

    TEST(Bm25Test, WeightsTitleMatchesHigherAndAppliesLengthNormalization)
    {
        const Bm25Scorer scorer;

        storage::DocumentCollectionStats stats;
        stats.documentCount = 10;
        stats.totalTitleTokens = 30;
        stats.totalBodyTokens = 1000;

        storage::DocumentMetadata titleDoc;
        titleDoc.titleTokenCount = 3;
        titleDoc.bodyTokenCount = 100;

        storage::DocumentMetadata bodyDoc = titleDoc;

        storage::DocumentMetadata longBodyDoc;
        longBodyDoc.titleTokenCount = 3;
        longBodyDoc.bodyTokenCount = 400;

        const double idf = Bm25Scorer::computeIdf(stats.documentCount, 2);
        const double titleScore =
            scorer.scoreTerm(idf, 1U, 0U, titleDoc, stats);
        const double bodyScore =
            scorer.scoreTerm(idf, 0U, 1U, bodyDoc, stats);
        const double longBodyScore =
            scorer.scoreTerm(idf, 0U, 1U, longBodyDoc, stats);

        EXPECT_GT(titleScore, bodyScore);
        EXPECT_GT(bodyScore, longBodyScore);
    }

    TEST(Bm25Test, RejectsInvalidOptions)
    {
        Bm25Options bad;
        bad.bodyB = 1.5;
        EXPECT_THROW((void)Bm25Scorer(bad), errors::Error);

        bad.bodyB = 0.75;
        bad.k1 = -0.1;
        EXPECT_THROW((void)Bm25Scorer(bad), errors::Error);
    }
} // namespace webscout::ranking
