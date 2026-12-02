#include <gtest/gtest.h>

#include "test_helpers.hpp"

namespace ob::test {
namespace {

constexpr Side B = Side::Buy;
constexpr Side S = Side::Sell;

TEST(Matching, EmptyBookRestsLimitOrder) {
    Book b;
    const auto r = b.submit(limit(1, B, 100, 10));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 0, 10, RejectReason::None}));
    EXPECT_TRUE(b.trades.empty());
    EXPECT_EQ(b.book.best_bid(), 100);
    EXPECT_EQ(b.book.best_ask(), std::nullopt);
    EXPECT_EQ(b.book.find(1), (OrderInfo{1, B, 100, 10}));
}

TEST(Matching, NonCrossingOrdersBothRest) {
    Book b;
    b.submit(limit(1, B, 99, 10));
    b.submit(limit(2, S, 101, 10));
    EXPECT_TRUE(b.trades.empty());
    EXPECT_EQ(b.book.best_bid(), 99);
    EXPECT_EQ(b.book.best_ask(), 101);
    EXPECT_EQ(b.book.order_count(), 2u);
}

TEST(Matching, ExactCrossFillsBothSides) {
    Book b;
    b.submit(limit(1, S, 100, 10));
    const auto r = b.submit(limit(2, B, 100, 10));
    EXPECT_EQ(r.status, OrderStatus::Filled);
    EXPECT_EQ(r.filled, 10);
    ASSERT_EQ(b.trades.size(), 1u);
    EXPECT_EQ(b.trades[0], (Trade{2, 1, B, 100, 10}));
    EXPECT_TRUE(b.book.empty());
}

TEST(Matching, TradeHappensAtMakerPrice) {
    Book b;
    b.submit(limit(1, S, 100, 5));
    b.submit(limit(2, B, 105, 5));  // kupující je ochoten víc, platí ale cenu makera
    ASSERT_EQ(b.trades.size(), 1u);
    EXPECT_EQ(b.trades[0].price, 100);

    b.submit(limit(3, B, 90, 5));
    b.submit(limit(4, S, 80, 5));
    ASSERT_EQ(b.trades.size(), 1u);
    EXPECT_EQ(b.trades[0].price, 90);
}

TEST(Matching, PartialFillOfIncomingRestsRemainder) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    const auto r = b.submit(limit(2, B, 100, 10));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 4, 6, RejectReason::None}));
    EXPECT_EQ(b.book.best_bid(), 100);
    EXPECT_EQ(b.book.best_ask(), std::nullopt);
    EXPECT_EQ(b.book.find(2)->qty, 6);
}

TEST(Matching, PartialFillOfMakerKeepsItsPriority) {
    Book b;
    b.submit(limit(1, S, 100, 10));
    b.submit(limit(2, S, 100, 10));
    b.submit(limit(3, B, 100, 3));
    ASSERT_EQ(b.trades.size(), 1u);
    EXPECT_EQ(b.trades[0].maker, 1u);
    // zbytek příkazu 1 je pořád první ve frontě
    const auto level = b.book.orders_at(S, 100);
    ASSERT_EQ(level.size(), 2u);
    EXPECT_EQ(level[0], (OrderInfo{1, S, 100, 7}));
    EXPECT_EQ(level[1], (OrderInfo{2, S, 100, 10}));
}

TEST(Matching, TimePriorityWithinLevel) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    b.submit(limit(2, B, 100, 5));
    b.submit(limit(3, B, 100, 5));
    b.submit(limit(4, S, 100, 12));
    ASSERT_EQ(b.trades.size(), 3u);
    EXPECT_EQ(b.trades[0], (Trade{4, 1, S, 100, 5}));
    EXPECT_EQ(b.trades[1], (Trade{4, 2, S, 100, 5}));
    EXPECT_EQ(b.trades[2], (Trade{4, 3, S, 100, 2}));
    EXPECT_EQ(b.book.find(3)->qty, 3);
}

TEST(Matching, PricePriorityBeatsTimePriority) {
    Book b;
    b.submit(limit(1, S, 102, 5));  // nejstarší, ale nejhorší cena
    b.submit(limit(2, S, 101, 5));
    b.submit(limit(3, S, 100, 5));
    b.submit(limit(4, B, 102, 15));
    ASSERT_EQ(b.trades.size(), 3u);
    EXPECT_EQ(b.trades[0].maker, 3u);
    EXPECT_EQ(b.trades[1].maker, 2u);
    EXPECT_EQ(b.trades[2].maker, 1u);
    EXPECT_EQ(b.trades[0].price, 100);
    EXPECT_EQ(b.trades[2].price, 102);
}

TEST(Matching, SweepStopsAtLimitPrice) {
    Book b;
    b.submit(limit(1, S, 100, 5));
    b.submit(limit(2, S, 101, 5));
    b.submit(limit(3, S, 103, 5));
    const auto r = b.submit(limit(4, B, 101, 20));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Resting, 10, 10, RejectReason::None}));
    EXPECT_EQ(b.trades.size(), 2u);
    EXPECT_EQ(b.book.best_bid(), 101);
    EXPECT_EQ(b.book.best_ask(), 103);
}

TEST(Matching, SellSideSweepsBidsFromHighest) {
    Book b;
    b.submit(limit(1, B, 98, 5));
    b.submit(limit(2, B, 100, 5));
    b.submit(limit(3, B, 99, 5));
    b.submit(limit(4, S, 99, 12));
    ASSERT_EQ(b.trades.size(), 2u);
    EXPECT_EQ(b.trades[0], (Trade{4, 2, S, 100, 5}));
    EXPECT_EQ(b.trades[1], (Trade{4, 3, S, 99, 5}));
    EXPECT_EQ(b.book.best_ask(), 99);  // zbytek 2 ks leží jako ask
    EXPECT_EQ(b.book.find(4)->qty, 2);
    EXPECT_EQ(b.book.best_bid(), 98);
}

TEST(Matching, DepthAggregatesLevels) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    b.submit(limit(2, B, 100, 7));
    b.submit(limit(3, B, 99, 1));
    b.submit(limit(4, S, 105, 2));
    b.submit(limit(5, S, 103, 3));
    EXPECT_EQ(b.book.depth(B), (std::vector<LevelInfo>{{100, 12, 2}, {99, 1, 1}}));
    EXPECT_EQ(b.book.depth(S), (std::vector<LevelInfo>{{103, 3, 1}, {105, 2, 1}}));
    EXPECT_EQ(b.book.depth(S, 1), (std::vector<LevelInfo>{{103, 3, 1}}));
    EXPECT_EQ(b.book.level_count(B), 2u);
}

TEST(Market, SweepsAnyPriceAndNeverRests) {
    Book b;
    b.submit(limit(1, S, 100, 5));
    b.submit(limit(2, S, 500, 5));
    const auto r = b.submit(market(3, B, 20));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Cancelled, 10, 0, RejectReason::None}));
    ASSERT_EQ(b.trades.size(), 2u);
    EXPECT_EQ(b.trades[1].price, 500);
    EXPECT_TRUE(b.book.empty());
}

TEST(Market, OnEmptyBookIsCancelledWithoutTrades) {
    Book b;
    const auto r = b.submit(market(1, S, 10));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Cancelled, 0, 0, RejectReason::None}));
    EXPECT_TRUE(b.trades.empty());
    EXPECT_TRUE(b.book.empty());
}

TEST(Market, FullyFilled) {
    Book b;
    b.submit(limit(1, B, 100, 10));
    const auto r = b.submit(market(2, S, 10));
    EXPECT_EQ(r.status, OrderStatus::Filled);
    EXPECT_TRUE(b.book.empty());
}

TEST(Market, GtcMarketStillDoesNotRest) {
    Book b;
    b.submit(limit(1, S, 100, 3));
    const auto r = b.submit(market(2, B, 10, TimeInForce::GTC));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Cancelled, 3, 0, RejectReason::None}));
    EXPECT_TRUE(b.book.empty());
}

TEST(Market, PriceFieldIsIgnored) {
    Book b;
    b.submit(limit(1, S, 100, 3));
    NewOrder m = market(2, B, 3);
    m.price = -42;  // u marketu nevadí
    EXPECT_EQ(b.submit(m).status, OrderStatus::Filled);
}

TEST(Ioc, RemainderIsCancelled) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    const auto r = b.submit(limit(2, B, 100, 10, TimeInForce::IOC));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Cancelled, 4, 0, RejectReason::None}));
    EXPECT_TRUE(b.book.empty());
}

TEST(Ioc, RespectsLimitPrice) {
    Book b;
    b.submit(limit(1, S, 101, 4));
    const auto r = b.submit(limit(2, B, 100, 4, TimeInForce::IOC));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Cancelled, 0, 0, RejectReason::None}));
    EXPECT_TRUE(b.trades.empty());
    EXPECT_EQ(b.book.find(1)->qty, 4);
}

TEST(Ioc, FullFillReportsFilled) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    EXPECT_EQ(b.submit(limit(2, B, 100, 4, TimeInForce::IOC)).status, OrderStatus::Filled);
}

TEST(Fok, InsufficientLiquidityKillsWithoutTouchingBook) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    b.submit(limit(2, S, 101, 4));
    const auto r = b.submit(limit(3, B, 101, 9, TimeInForce::FOK));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Killed, 0, 0, RejectReason::None}));
    EXPECT_TRUE(b.trades.empty());
    EXPECT_EQ(b.book.depth(S), (std::vector<LevelInfo>{{100, 4, 1}, {101, 4, 1}}));
}

TEST(Fok, ExactlyEnoughLiquidityFills) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    b.submit(limit(2, S, 101, 4));
    const auto r = b.submit(limit(3, B, 101, 8, TimeInForce::FOK));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Filled, 8, 0, RejectReason::None}));
    EXPECT_EQ(b.trades.size(), 2u);
    EXPECT_TRUE(b.book.empty());
}

TEST(Fok, LiquidityBeyondLimitDoesNotCount) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    b.submit(limit(2, S, 102, 100));
    const auto r = b.submit(limit(3, B, 101, 5, TimeInForce::FOK));
    EXPECT_EQ(r.status, OrderStatus::Killed);
    EXPECT_EQ(b.book.order_count(), 2u);
}

TEST(Fok, SellSide) {
    Book b;
    b.submit(limit(1, B, 100, 4));
    b.submit(limit(2, B, 99, 4));
    EXPECT_EQ(b.submit(limit(3, S, 100, 5, TimeInForce::FOK)).status, OrderStatus::Killed);
    EXPECT_EQ(b.submit(limit(4, S, 99, 5, TimeInForce::FOK)).status, OrderStatus::Filled);
    EXPECT_EQ(b.book.find(2)->qty, 3);
}

TEST(Fok, MarketFok) {
    Book b;
    b.submit(limit(1, S, 100, 4));
    EXPECT_EQ(b.submit(market(2, B, 5, TimeInForce::FOK)).status, OrderStatus::Killed);
    EXPECT_EQ(b.submit(market(3, B, 4, TimeInForce::FOK)).status, OrderStatus::Filled);
}

TEST(Validation, RejectsNonPositiveQuantity) {
    Book b;
    EXPECT_EQ(b.submit(limit(1, B, 100, 0)).reason, RejectReason::InvalidQuantity);
    EXPECT_EQ(b.submit(limit(1, B, 100, -5)).reason, RejectReason::InvalidQuantity);
    EXPECT_EQ(b.submit(market(1, B, 0)).reason, RejectReason::InvalidQuantity);
    EXPECT_TRUE(b.book.empty());
}

TEST(Validation, RejectsNonPositiveLimitPrice) {
    Book b;
    EXPECT_EQ(b.submit(limit(1, B, 0, 5)).reason, RejectReason::InvalidPrice);
    EXPECT_EQ(b.submit(limit(1, S, -1, 5)).reason, RejectReason::InvalidPrice);
    EXPECT_TRUE(b.book.empty());
}

TEST(Validation, RejectsDuplicateLiveId) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    const auto r = b.submit(limit(1, S, 200, 5));
    EXPECT_EQ(r, (ExecReport{OrderStatus::Rejected, 0, 0, RejectReason::DuplicateId}));
    EXPECT_EQ(b.book.order_count(), 1u);
    EXPECT_EQ(b.book.find(1)->side, B);
}

TEST(Validation, DuplicateIdIsRejectedEvenIfItWouldTrade) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    b.submit(limit(2, S, 101, 5));
    EXPECT_EQ(b.submit(limit(1, B, 101, 5)).reason, RejectReason::DuplicateId);
    EXPECT_TRUE(b.trades.empty());
    EXPECT_EQ(b.book.order_count(), 2u);
}

TEST(Validation, IdCanBeReusedAfterOrderLeftBook) {
    Book b;
    b.submit(limit(1, B, 100, 5));
    b.submit(limit(2, S, 100, 5));  // 1 je vyplněn
    EXPECT_EQ(b.submit(limit(1, B, 90, 5)).status, OrderStatus::Resting);
}

}  // namespace
}  // namespace ob::test
