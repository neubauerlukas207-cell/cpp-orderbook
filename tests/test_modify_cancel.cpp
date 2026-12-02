#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace ob::test {
namespace {

constexpr Side B = Side::Buy;
constexpr Side S = Side::Sell;

std::vector<OrderId> ids_at(const OrderBook& book, Side side, Price price) {
    std::vector<OrderId> ids;
    for (const auto& o : book.orders_at(side, price)) ids.push_back(o.id);
    return ids;
}

TEST(Cancel, RemovesOrderAndEmptyLevel) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    EXPECT_TRUE(b.cancel(1));
    EXPECT_TRUE(b.book.empty());
    EXPECT_EQ(b.book.level_count(B), 0u);
    EXPECT_EQ(b.book.best_bid(), std::nullopt);
}

TEST(Cancel, UnknownOrderReturnsFalse) {
    Book b;
    EXPECT_FALSE(b.cancel(42));
    b.submit(limit(1, B, 100, 5));
    EXPECT_FALSE(b.cancel(2));
    EXPECT_EQ(b.book.order_count(), 1u);
}

TEST(Cancel, TwiceFailsSecondTime) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    EXPECT_TRUE(b.cancel(1));
    EXPECT_FALSE(b.cancel(1));
}

TEST(Cancel, FilledOrderCannotBeCancelled) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    b.submit(limit(2, S, 100, 5));
    EXPECT_FALSE(b.cancel(1));
    EXPECT_FALSE(b.cancel(2));
}

TEST(Cancel, MiddleHeadAndTailOfQueue) {
    Book b;
    for (OrderId id = 1; id <= 5; ++id) b.submit(limit(id, S, 100, static_cast<Quantity>(id)));
    EXPECT_TRUE(b.cancel(3));  // prostředek
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{1, 2, 4, 5}));
    EXPECT_TRUE(b.cancel(1));  // hlava
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{2, 4, 5}));
    EXPECT_TRUE(b.cancel(5));  // konec
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{2, 4}));
    EXPECT_EQ(b.book.depth(S), (std::vector<LevelInfo>{{100, 6, 2}}));

    // nový příkaz se zařadí na konec za 4
    b.submit(limit(6, S, 100, 1));
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{2, 4, 6}));
    b.submit(limit(7, B, 100, 7));
    ASSERT_EQ(b.trades.size(), 3u);
    EXPECT_EQ(b.trades[0].maker, 2u);
    EXPECT_EQ(b.trades[1].maker, 4u);
    EXPECT_EQ(b.trades[2].maker, 6u);
}

TEST(Cancel, KeepsOtherLevelsIntact) {
    Book b;
    b.submit(limit(1, B, 99, 5));
    b.submit(limit(2, B, 100, 5));
    b.submit(limit(3, B, 101, 5));
    EXPECT_TRUE(b.cancel(2));
    EXPECT_EQ(b.book.depth(B), (std::vector<LevelInfo>{{101, 5, 1}, {99, 5, 1}}));
    EXPECT_TRUE(b.cancel(3));
    EXPECT_EQ(b.book.best_bid(), 99);
}

TEST(Modify, ReduceQuantityKeepsPriority) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    b.submit(limit(2, B, 100, 10));
    const auto r = b.modify(1, 100, 4);
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 0, 4, RejectReason::None}));
    EXPECT_EQ(ids_at(b.book, B, 100), (std::vector<OrderId>{1, 2}));
    EXPECT_EQ(b.book.depth(B), (std::vector<LevelInfo>{{100, 14, 2}}));

    b.submit(limit(3, S, 100, 5));
    ASSERT_EQ(b.trades.size(), 2u);
    EXPECT_EQ(b.trades[0], (Trade{3, 1, S, 100, 4}));
    EXPECT_EQ(b.trades[1], (Trade{3, 2, S, 100, 1}));
}

TEST(Modify, SameQuantitySamePriceIsNoop) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    b.submit(limit(2, B, 100, 10));
    EXPECT_EQ(b.modify(1, 100, 10).status, OrderStatus::Resting);
    EXPECT_EQ(ids_at(b.book, B, 100), (std::vector<OrderId>{1, 2}));
}

TEST(Modify, IncreaseQuantityLosesPriority) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    b.submit(limit(2, B, 100, 10));
    const auto r = b.modify(1, 100, 11);
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 0, 11, RejectReason::None}));
    EXPECT_EQ(ids_at(b.book, B, 100), (std::vector<OrderId>{2, 1}));
    EXPECT_EQ(b.book.depth(B), (std::vector<LevelInfo>{{100, 21, 2}}));
}

TEST(Modify, PriceChangeMovesOrderToNewLevel) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    b.submit(limit(2, B, 99, 10));
    b.modify(1, 99, 10);
    EXPECT_EQ(b.book.level_count(B), 1u);
    EXPECT_EQ(ids_at(b.book, B, 99), (std::vector<OrderId>{2, 1}));
    EXPECT_EQ(b.book.find(1), (OrderInfo{1, B, 99, 10}));
}

TEST(Modify, RepriceThroughSpreadTrades) {
    Book b;
    b.submit(limit(1, S, 101, 3));
    b.submit(limit(2, B, 99, 10));
    const auto r = b.modify(2, 101, 10);
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 3, 7, RejectReason::None}));
    ASSERT_EQ(b.trades.size(), 1u);
    EXPECT_EQ(b.trades[0], (Trade{2, 1, B, 101, 3}));
    EXPECT_EQ(b.book.best_bid(), 101);
    EXPECT_EQ(b.book.best_ask(), std::nullopt);
}

TEST(Modify, RepriceCanFillCompletely) {
    Book b;
    b.submit(limit(1, S, 101, 10));
    b.submit(limit(2, B, 99, 4));
    EXPECT_EQ(b.modify(2, 102, 4).status, OrderStatus::Filled);
    EXPECT_EQ(b.book.find(2), std::nullopt);
    EXPECT_EQ(b.book.find(1)->qty, 6);
}

TEST(Modify, ToZeroCancels) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    EXPECT_EQ(b.modify(1, 100, 0), (ExecReport{OrderStatus::Cancelled, 0, 0, RejectReason::None}));
    EXPECT_TRUE(b.book.empty());
}

TEST(Modify, UnknownOrderIsRejected) {
    Book b;
    EXPECT_EQ(b.modify(7, 100, 5).reason, RejectReason::UnknownOrder);
}

TEST(Modify, InvalidArgumentsLeaveOrderUntouched) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    b.submit(limit(2, B, 100, 10));
    EXPECT_EQ(b.modify(1, 100, -1).reason, RejectReason::InvalidQuantity);
    EXPECT_EQ(b.modify(1, 0, 5).reason, RejectReason::InvalidPrice);
    EXPECT_EQ(ids_at(b.book, B, 100), (std::vector<OrderId>{1, 2}));
    EXPECT_EQ(b.book.find(1)->qty, 10);
}

TEST(Modify, PartiallyFilledOrderModifiesRemainingQuantity) {
    Book b;
    b.submit(limit(1, S, 100, 10));
    b.submit(limit(2, S, 100, 10));
    b.submit(limit(3, B, 100, 6));  // z 1 zbývají 4
    // 4 -> 3 je snížení: pořadí zůstane
    EXPECT_EQ(b.modify(1, 100, 3).resting, 3);
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{1, 2}));
    // 3 -> 5 je zvýšení: jde na konec
    b.modify(1, 100, 5);
    EXPECT_EQ(ids_at(b.book, S, 100), (std::vector<OrderId>{2, 1}));
}

TEST(Pool, RecyclesOrdersWithoutLeaks) {
    // Opakované vkládání a rušení – invarianty kontrolují i počty v poolech.
    Book b;
    for (int round = 0; round < 50; ++round) {
        for (OrderId id = 1; id <= 20; ++id) {
            b.submit(limit(
                id, id % 2 == 0 ? B : S,
                id % 2 == 0 ? 100 - static_cast<Price>(id) : 200 + static_cast<Price>(id), 5));
        }
        for (OrderId id = 1; id <= 20; ++id) EXPECT_TRUE(b.cancel(id));
        ASSERT_TRUE(b.book.empty());
    }
}

}  // namespace
}  // namespace ob::test
