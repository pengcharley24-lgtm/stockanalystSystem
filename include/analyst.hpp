#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace analyst {

namespace fs = std::filesystem;
using Value = std::optional<double>;

struct Bar {
    std::string market, symbol, date;
    double open, high, low, close;
    std::int64_t volume;
};

struct Article {
    std::string market, symbol, date, source, headline, url;
};

using Series = std::vector<Bar>;
// Keys include the market so an identical local ticker cannot collide.
using Universe = std::map<std::string, Series>;

struct ImportStats {
    int accepted = 0;
    int rejected = 0;
    int repeated = 0;
    std::vector<std::string> reasons;
};

struct Library {
    Universe stocks;
    std::vector<Article> news;
};

struct Point {
    Value change, pct, sharpe, k, d, j, mid, upper, lower, z;
};

struct Model {
    Value next_close;
    std::size_t tested = 0;
    double mae = 0, baseline_mae = 0;
};

std::string trim(std::string s);
std::string upper(std::string s);
std::string key(const std::string& market, const std::string& symbol);
bool valid_date(const std::string& date);
ImportStats read_quotes(const fs::path& path, Universe& stocks);
ImportStats read_news(const fs::path& path, std::vector<Article>& news);
void write_quotes(const fs::path& path, const Universe& stocks);
void write_news(const fs::path& path, const std::vector<Article>& news);
void save_text(const fs::path& path, const std::string& text);
const Series& find_stock(const Universe& stocks, const std::string& query);
std::vector<Point> analyze(const Series& bars);
Model backtest(const Series& bars);
Value metric(const Point& point, const std::string& field);
std::string format(Value number, int precision = 3);
void write_chart(const fs::path& path, const Series& bars, const std::vector<Point>& points,
                 const std::vector<Article>& news);
void write_metrics(const fs::path& path, const Series& bars, const std::vector<Point>& points);
} // namespace analyst
