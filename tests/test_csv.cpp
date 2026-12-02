#include <gtest/gtest.h>

#include <sstream>

#include "orderbook/csv.hpp"
#include "test_helpers.hpp"

namespace ob::csv {
namespace {

TEST(Price, ParsesWholeAndDecimalValues) {
    EXPECT_EQ(parse_price("100"), 10000);
    EXPECT_EQ(parse_price("100.5"), 10050);
    EXPECT_EQ(parse_price("100.25"), 10025);
    EXPECT_EQ(parse_price("100.05"), 10005);
    EXPECT_EQ(parse_price("0.01"), 1);
    EXPECT_EQ(parse_price("007.10"), 710);
}

TEST(Price, RejectsInvalidValues) {
    for (const char* bad : {"", "abc", "-1", "+1", "1e3", "100.", ".5", "100.255", "1.2.3", "0",
                            "0.00", "10 0", "99999999999999999999"}) {
        EXPECT_EQ(parse_price(bad), std::nullopt) << "vstup: '" << bad << "'";
    }
}

TEST(Price, FormatRoundTrips) {
    EXPECT_EQ(format_price(10025), "100.25");
    EXPECT_EQ(format_price(10005), "100.05");
    EXPECT_EQ(format_price(10000), "100.00");
    EXPECT_EQ(format_price(1), "0.01");
    for (const char* text : {"1.00", "12.34", "999.99", "0.10"}) {
        EXPECT_EQ(format_price(*parse_price(text)), text);
    }
}

TEST(Command, ParsesNewLimit) {
    const Command c = parse_command("NEW,7,BUY,LIMIT,101.50,30,IOC");
    EXPECT_EQ(c.kind, CommandKind::New);
    EXPECT_EQ(c.order.id, 7u);
    EXPECT_EQ(c.order.side, Side::Buy);
    EXPECT_EQ(c.order.type, OrderType::Limit);
    EXPECT_EQ(c.order.tif, TimeInForce::IOC);
    EXPECT_EQ(c.order.price, 10150);
    EXPECT_EQ(c.order.qty, 30);
}

TEST(Command, DefaultsAndCaseInsensitivity) {
    const Command limit = parse_command(" new , 1 , sell , limit , 99 , 5 ");
    EXPECT_EQ(limit.order.side, Side::Sell);
    EXPECT_EQ(limit.order.tif, TimeInForce::GTC);
    EXPECT_EQ(limit.order.price, 9900);

    const Command market = parse_command("NEW,2,BUY,MARKET,,5");
    EXPECT_EQ(market.order.type, OrderType::Market);
    EXPECT_EQ(market.order.tif, TimeInForce::IOC);

    EXPECT_EQ(parse_command("NEW,3,BUY,MARKET,,5,FOK").order.tif, TimeInForce::FOK);
}

TEST(Command, ParsesCancelAndModify) {
    const Command cancel = parse_command("CANCEL,12");
    EXPECT_EQ(cancel.kind, CommandKind::Cancel);
    EXPECT_EQ(cancel.order.id, 12u);

    const Command modify = parse_command("MODIFY,12,100.10,0");
    EXPECT_EQ(modify.kind, CommandKind::Modify);
    EXPECT_EQ(modify.order.price, 10010);
    EXPECT_EQ(modify.order.qty, 0);
}

TEST(Command, RejectsMalformedLines) {
    for (const char* bad : {
             "HELLO,1",
             "NEW,1,BUY,LIMIT,100",          // chybí množství
             "NEW,1,BUY,LIMIT,100,5,GTC,x",  // pole navíc
             "NEW,x,BUY,LIMIT,100,5",        // id
             "NEW,-1,BUY,LIMIT,100,5",       // záporné id
             "NEW,1,HOLD,LIMIT,100,5",       // strana
             "NEW,1,BUY,STOP,100,5",         // typ
             "NEW,1,BUY,LIMIT,100,0",        // nulové množství
             "NEW,1,BUY,LIMIT,100,-3",       // záporné množství
             "NEW,1,BUY,LIMIT,,5",           // limit bez ceny
             "NEW,1,BUY,MARKET,100,5",       // market s cenou
             "NEW,1,BUY,MARKET,,5,GTC",      // market GTC
             "NEW,1,BUY,LIMIT,100,5,DAY",    // TIF
             "CANCEL",                       // chybí id
             "CANCEL,1,2",                   // pole navíc
             "MODIFY,1,100",                 // chybí množství
             "MODIFY,1,100,-1",              // záporné množství
         }) {
        EXPECT_THROW(parse_command(bad), std::invalid_argument) << "vstup: '" << bad << "'";
    }
}

TEST(Replay, WritesTradesAndStats) {
    std::istringstream in(
        "action,id,side,type,price,qty,tif\n"
        "# komentář\n"
        "NEW,1,SELL,LIMIT,100.00,10\n"
        "\n"
        "NEW,2,SELL,LIMIT,100.50,10\n"
        "NEW,3,BUY,LIMIT,100.00,15\r\n"
        "NEW,4,BUY,LIMIT,99,5,FOK\n"
        "CANCEL,99\n"
        "MODIFY,3,99.00,5\n");
    std::ostringstream trades;
    std::ostringstream events;
    OrderBook book;
    const ReplayStats stats = replay(in, book, trades, &events);

    EXPECT_EQ(trades.str(),
              "trade_id,taker_id,maker_id,aggressor,price,qty\n"
              "1,3,1,BUY,100.00,10\n");
    EXPECT_EQ(stats.commands, 6u);
    EXPECT_EQ(stats.trades, 1u);
    EXPECT_EQ(stats.volume, 10);
    EXPECT_EQ(stats.rejected, 1u);
    EXPECT_EQ(stats.killed, 1u);
    EXPECT_EQ(events.str(),
              "line 7: NEW 4 KILLED\n"
              "line 8: CANCEL 99 REJECTED UNKNOWN_ORDER\n");
    EXPECT_EQ(book.find(3), (OrderInfo{3, Side::Buy, 9900, 5}));
    EXPECT_EQ(book.best_ask(), 10050);
}

TEST(Replay, ReportsLineNumberOfBadInput) {
    std::istringstream in("NEW,1,SELL,LIMIT,100,10\n\nNEW,2,BUY,LIMIT,abc,10\n");
    std::ostringstream trades;
    OrderBook book;
    try {
        replay(in, book, trades);
        FAIL() << "čekal jsem ParseError";
    } catch (const ParseError& e) {
        EXPECT_EQ(e.line(), 3u);
        EXPECT_NE(std::string(e.what()).find("abc"), std::string::npos);
    }
    EXPECT_EQ(book.order_count(), 1u);  // příkazy před chybou se provedly
}

}  // namespace
}  // namespace ob::csv
