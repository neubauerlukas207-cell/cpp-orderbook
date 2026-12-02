// ob_replay: přehraje tok příkazů z CSV a vypíše obchody.
//
//   ob_replay [--events] [--depth N] <soubor.csv | ->
//
// Obchody jdou jako CSV na stdout, souhrn a výsledná kniha na stderr.

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

#include "orderbook/csv.hpp"
#include "orderbook/order_book.hpp"

namespace {

void usage() {
    std::cerr << "použití: ob_replay [--events] [--depth N] <soubor.csv | ->\n";
}

void print_book(const ob::OrderBook& book, std::size_t levels) {
    const auto bids = book.depth(ob::Side::Buy, levels);
    const auto asks = book.depth(ob::Side::Sell, levels);
    std::cerr << "        BID (qty/příkazů) |          ASK (qty/příkazů)\n";
    const std::size_t rows = std::max(bids.size(), asks.size());
    for (std::size_t i = 0; i < rows; ++i) {
        std::string left;
        std::string right;
        if (i < bids.size()) {
            left = std::to_string(bids[i].qty) + "/" + std::to_string(bids[i].orders) + " @ " +
                   ob::csv::format_price(bids[i].price);
        }
        if (i < asks.size()) {
            right = ob::csv::format_price(asks[i].price) + " @ " + std::to_string(asks[i].qty) +
                    "/" + std::to_string(asks[i].orders);
        }
        std::cerr << std::setw(25) << left << " | " << right << '\n';
    }
    if (rows == 0) std::cerr << "              (prázdná kniha)\n";
}

}  // namespace

int main(int argc, char** argv) {
    bool events = false;
    std::size_t depth = 5;
    std::string path;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--events") {
            events = true;
        } else if (arg == "--depth" && i + 1 < argc) {
            depth = static_cast<std::size_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "-h" || arg == "--help") {
            usage();
            return 0;
        } else if (path.empty()) {
            path = arg;
        } else {
            usage();
            return 2;
        }
    }
    if (path.empty()) {
        usage();
        return 2;
    }

    std::ifstream file;
    std::istream* in = &std::cin;
    if (path != "-") {
        file.open(path);
        if (!file) {
            std::cerr << "nelze otevřít " << path << '\n';
            return 2;
        }
        in = &file;
    }

    ob::OrderBook book;
    try {
        const auto stats = ob::csv::replay(*in, book, std::cout, events ? &std::cerr : nullptr);
        std::cout.flush();
        std::cerr << "příkazů: " << stats.commands << ", obchodů: " << stats.trades
                  << ", objem: " << stats.volume << ", odmítnuto: " << stats.rejected
                  << ", FOK zabito: " << stats.killed << ", v knize: " << book.order_count()
                  << '\n';
        if (depth > 0) print_book(book, depth);
    } catch (const ob::csv::ParseError& e) {
        std::cout.flush();
        std::cerr << "chyba: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
