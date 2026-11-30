#include "analyst.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace analyst {
namespace {

const std::string quotes_header = "market,symbol,date,open,high,low,close,volume";
const std::string news_header = "market,symbol,date,source,headline,url";

std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> columns;
    std::string field;
    bool quoted = false;
    bool closed = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c != '"') {
                field += c;
            } else if (i + 1 < line.size() && line[i + 1] == '"') {
                field += '"';
                ++i;
            } else {
                quoted = false;
                closed = true;
            }
        } else if (c == ',') {
            columns.push_back(trim(field));
            field.clear();
            closed = false;
        } else if (c == '"' && field.empty() && !closed) {
            quoted = true;
        } else if (c == '"' || (closed && c != ' ' && c != '\t')) {
            throw std::invalid_argument("CSV 引号格式错误");
        } else {
            field += c;
        }
    }
    if (quoted) throw std::invalid_argument("CSV 引号未闭合");
    columns.push_back(trim(field));
    return columns;
}

std::string quote_field(const std::string& text) {
    std::string result = "\"";
    for (char c : text) {
        if (c == '"') result += '"';
        result += c;
    }
    return result + '"';
}

bool ticker_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '.' || c == '-' || c == '_';
}

void normalize_id(std::vector<std::string>& values) {
    values[0] = upper(values[0]);
    values[1] = upper(values[1]);
    if (values[0] != "US" && values[0] != "CN")
        throw std::invalid_argument("市场应为 US 或 CN");
    if (values[1].empty() || values[1].size() > 32 ||
        !std::all_of(values[1].begin(), values[1].end(), ticker_char))
        throw std::invalid_argument("股票代码无效");
    if (!valid_date(values[2]))
        throw std::invalid_argument("日期无效，应为 YYYY-MM-DD");
}

double price(const std::string& field) {
    std::istringstream in(field);
    in.imbue(std::locale::classic());
    double value = 0;
    if (!(in >> value) || !in.eof() || !std::isfinite(value) || value < 1e-9 || value > 1e12)
        throw std::invalid_argument("价格缺失或超出范围 [10^-9, 10^12]");
    return value;
}

std::int64_t volume(const std::string& field) {
    std::int64_t value = 0;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < 0)
        throw std::invalid_argument("成交量应为非负整数");
    return value;
}

template<class Accept>
ImportStats read_rows(const fs::path& path, const std::string& expected, Accept accept) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("无法打开 " + path.u8string());
    std::string line;
    std::getline(in, line);
    if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
    if (trim(line) != expected)
        throw std::runtime_error("CSV 表头应为 " + expected);

    ImportStats stats;
    int line_no = 1;
    while (std::getline(in, line)) {
        ++line_no;
        line = trim(line);
        if (line.empty()) continue;
        try {
            if (accept(fields(line))) ++stats.accepted;
            else ++stats.repeated;
        } catch (const std::invalid_argument& e) {
            ++stats.rejected;
            if (stats.reasons.size() < 8)
                stats.reasons.push_back("第 " + std::to_string(line_no) + " 行：" + e.what());
        }
    }
    if (in.bad()) throw std::runtime_error("读取中断 " + path.u8string());
    return stats;
}
} // namespace

std::string trim(std::string s) {
    const auto begin = s.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    return s.substr(begin, s.find_last_not_of(" \t\r\n") - begin + 1);
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

std::string key(const std::string& market, const std::string& symbol) {
    return market + ":" + symbol;
}

bool valid_date(const std::string& s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (std::size_t i = 0; i < s.size(); ++i)
        if (i != 4 && i != 7 && (s[i] < '0' || s[i] > '9')) return false;
    const int year = std::stoi(s.substr(0, 4));
    const int month = std::stoi(s.substr(5, 2));
    const int day = std::stoi(s.substr(8, 2));
    if (year == 0 || month < 1 || month > 12) return false;
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int days[] = {31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return day >= 1 && day <= days[month - 1];
}

ImportStats read_quotes(const fs::path& path, Universe& stocks) {
    // Ordered day maps also handle unsorted files and overlapping vendor downloads.
    std::map<std::string, std::map<std::string, Bar>> days;
    for (const auto& [id, bars] : stocks)
        for (const auto& bar : bars) days[id].emplace(bar.date, bar);
    auto stats = read_rows(path, quotes_header, [&](std::vector<std::string> v) {
        if (v.size() != 8) throw std::invalid_argument("日线需要 8 列");
        normalize_id(v);
        Bar bar{v[0], v[1], v[2], price(v[3]), price(v[4]), price(v[5]), price(v[6]), volume(v[7])};
        if (bar.low > std::min(bar.open, bar.close) || bar.high < std::max(bar.open, bar.close))
            throw std::invalid_argument("最高价或最低价与开收盘价矛盾");
        auto& series = days[key(bar.market, bar.symbol)];
        // Preserve the first valid record. Re-import never silently revises historical prices.
        return series.emplace(v[2], std::move(bar)).second;
    });
    Universe clean;
    for (auto& [id, series] : days) {
        auto& dest = clean[id];
        dest.reserve(series.size());
        for (auto& item : series) dest.push_back(std::move(item.second));
    }
    stocks.swap(clean);
    return stats;
}

ImportStats read_news(const fs::path& path, std::vector<Article>& news) {
    auto updated = news;
    std::set<std::pair<std::string,std::string>> seen;
    for (const auto& item : news) seen.emplace(key(item.market, item.symbol), item.url);
    const auto stats = read_rows(path, news_header, [&](std::vector<std::string> v) {
        if (v.size() != 6) throw std::invalid_argument("新闻需要 6 列");
        normalize_id(v);
        if (v[3].empty() || v[4].empty() || v[5].compare(0, 8, "https://") != 0 ||
            v[5].size() <= 8 || v[5].find_first_of(" \t<>\"") != std::string::npos)
            throw std::invalid_argument("新闻需含来源、标题和 HTTPS 链接");
        if (!seen.emplace(key(v[0], v[1]), v[5]).second) return false;
        updated.push_back({v[0],v[1],v[2],v[3],v[4],v[5]});
        return true;
    });
    std::stable_sort(updated.begin(), updated.end(), [](const Article& a, const Article& b) {
        return a.date < b.date;
    });
    news.swap(updated);
    return stats;
}

void save_text(const fs::path& path, const std::string& text) {
    if (!path.parent_path().empty()) fs::create_directories(path.parent_path());
    auto tmp = path;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    tmp += ".tmp-" + std::to_string(stamp) + "-" + std::to_string(std::random_device{}());
    try {
        std::ofstream out(tmp, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << text;
        out.close();
#ifdef _WIN32
        if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("无法替换文件 " + path.u8string());
#else
        fs::rename(tmp, path);
#endif
    } catch (...) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw;
    }
}

void write_quotes(const fs::path& path, const Universe& stocks) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << quotes_header << '\n' << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (const auto& [id, bars] : stocks) {
        (void)id;
        for (const auto& b : bars)
            out << b.market << ',' << b.symbol << ',' << b.date << ',' << b.open << ','
                << b.high << ',' << b.low << ',' << b.close << ',' << b.volume << '\n';
    }
    save_text(path, out.str());
}

void write_news(const fs::path& path, const std::vector<Article>& news) {
    std::ostringstream out;
    out << news_header << '\n';
    for (const auto& n : news)
        out << n.market << ',' << n.symbol << ',' << n.date << ',' << quote_field(n.source)
            << ',' << quote_field(n.headline) << ',' << quote_field(n.url) << '\n';
    save_text(path, out.str());
}

const Series& find_stock(const Universe& stocks, const std::string& query) {
    const auto input = upper(trim(query));
    const auto exact = stocks.find(input);
    if (exact != stocks.end()) return exact->second;
    const Series* match = nullptr;
    for (const auto& [id, bars] : stocks) {
        (void)id;
        if (!bars.empty() && bars.front().symbol == input) {
            if (match) throw std::invalid_argument("代码重名，请指定市场，如 US:AAPL");
            match = &bars;
        }
    }
    if (!match) throw std::invalid_argument("未知股票代码 " + query);
    return *match;
}
} // namespace analyst
