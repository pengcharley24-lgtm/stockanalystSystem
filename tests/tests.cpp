#include "analyst.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>

namespace {
using namespace analyst;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void near(Value got, double expected, const char* name) {
    check(got && std::isfinite(*got) && std::abs(*got - expected) < 1e-7, name);
}

std::string read_all(const fs::path& p) {
    std::ifstream file(p, std::ios::binary);
    check(file.good(), "unreadable output");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct Scratch {
    fs::path path;
    Scratch() {
        const auto n = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("stockanalyst-test-" + std::to_string(n) + "-"
                                             + std::to_string(std::random_device{}()));
        check(fs::create_directory(path), "unique scratch directory required");
    }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

void dates() {
    check(valid_date("2000-02-29"), "century leap year");
    check(!valid_date("1900-02-29"), "century normal year");
    check(valid_date("2024-02-29"), "ordinary leap year");
    check(!valid_date("2024-04-31"), "short month");
    check(!valid_date("2024-13-01"), "invalid month");
    check(!valid_date("2024-12-00"), "invalid day");
    check(!valid_date("0000-10-12"), "invalid year");
    check(!valid_date("2024-1-12"), "require padded month");
}

void clean_and_store(const fs::path& root) {
    const auto file = root / "test.csv";
    const std::string header = "market,symbol,date,open,high,low,close,volume\n";
    save_text(file, "\xEF\xBB\xBF" + header +
        " us , xyz ,2024-01-03,2,3,2,3,0\n"
        "US,XYZ,2024-01-02,1,2,1,2,100\n"
        "US,XYZ,2024-01-02,1,9,1,8,333\n"
        "US,XYZ,2024-01-04,3,4,3,5,5\n"
        "US,XYZ,2024-01-04,3,4,3,3.5,-1\n"
        "US,XYZ,2024-01-04,3,4,3,nan,1\n"
        "US,XYZ,2024-01-04,3,4,3,,1\n"
        "CN,XYZ,2024-01-03,2,3,2,3,45\n");
    Universe stocks;
    auto s = read_quotes(file, stocks);
    check(s.accepted == 3 && s.repeated == 1 && s.rejected == 4, "cleaning counters");
    check(stocks.size() == 2, "market identity");
    const auto& us = find_stock(stocks,"us:xyz");
    check(us.size() == 2 && us[0].date == "2024-01-02", "chronological order");
    near(us[0].close, 2, "first valid duplicate wins");
    bool ambiguous = false;
    try { (void)find_stock(stocks,"xyz"); } catch (const std::invalid_argument&) { ambiguous = true; }
    check(ambiguous, "ambiguous ticker must be qualified");
    auto repeated = read_quotes(file, stocks);
    check(repeated.accepted == 0 && repeated.repeated == 4, "idempotent import");
    const auto saved = root / "snapshot" / "quotes.csv";
    write_quotes(saved, stocks);
    Universe restored;
    check(read_quotes(saved, restored).accepted == 3, "persistent snapshot");
    check(find_stock(restored,"CN:XYZ")[0].volume == 45, "volume correctly restored");

    save_text(file, "invalid,header\n");
    bool failed = false;
    try { read_quotes(file, restored); } catch (const std::runtime_error&) { failed = true; }
    check(failed && restored.size() == 2, "bad header leaves current library intact");
}

void indicators() {
    Series rising;
    for (int n = 1; n <= 25; ++n) {
        double p = static_cast<double>(n);
        rising.push_back({"US","T","",p,p,p,p,100});
    }
    auto values = analyze(rising);
    check(!values[0].pct && !values[7].k && !values[18].mid && !values[19].sharpe,
          "individual warm-up periods");
    near(values[1].change, 1, "price difference");
    near(values[1].pct, 100, "percent not fraction");
    near(values[8].k, 200.0/3.0, "K first smoothed value");
    near(values[8].d, 500.0/9.0, "D first smoothed value");
    near(values[8].j, 800.0/9.0, "J is not clipped");
    near(values[19].mid, 10.5, "20-day mean");
    near(values[19].upper, 10.5 + 2 * std::sqrt(33.25), "population upper band");
    near(values[19].lower, 10.5 - 2 * std::sqrt(33.25), "population lower band");

    // Independent arithmetic uses sum/sum-of-squares rather than the online update.
    double sum = 0, sum_sq = 0;
    for (int i = 1; i <= 20; ++i) {
        const double r = 1.0 / i;
        sum += r;
        sum_sq += r*r;
    }
    const double sd = std::sqrt((sum_sq - sum*sum/20) / 19);
    near(values[20].sharpe, std::sqrt(252.0) * (sum/20) / sd, "annualized sample Sharpe");
    near(values[21].z, (1.0/21 - sum/20) / sd, "z excludes day being evaluated");
    check(!values[20].z, "z needs twenty prior returns");

    Series flat(25, {"CN","T","",10,10,10,10,0});
    const auto fixed = analyze(flat);
    near(fixed.back().j, 50, "neutral stochastic for flat range");
    near(fixed.back().upper, 10, "flat Bollinger");
    check(!fixed.back().sharpe && !fixed.back().z, "zero volatility is undefined");

    // Ordinary alternating returns establish the baseline before one isolated jump.
    Series spike;
    double close = 100;
    for (int day = 0; day < 23; ++day) {
        const double previous = close;
        if (day > 0) close *= day == 22 ? 1.20 : (day % 2 ? 1.005 : 0.995);
        spike.push_back({"US","TEST","",previous,std::max(close,previous),
                         std::min(close,previous),close,100});
    }
    const auto surprise = analyze(spike);
    check(surprise[21].z && std::abs(*surprise[21].z) < 3, "ordinary day unflagged");
    check(surprise[22].z && *surprise[22].z > 3, "new spike is flagged");
}

void models(const Series& bars) {
    check(bars.size() >= 25, "enough actual sessions for backtest");
    check(!backtest(Series(bars.begin(),bars.begin()+21)).next_close, "model warm-up");
    auto first = backtest(Series(bars.begin(),bars.begin()+22));
    check(first.next_close && first.tested == 0, "first possible forecast");
    double total = 0, naive = 0;
    for (std::size_t n = 22; n < bars.size(); ++n) {
        const auto fit = backtest(Series(bars.begin(),bars.begin()+n));
        check(fit.next_close.has_value(), "prefix forecast exists");
        total += std::abs(*fit.next_close - bars[n].close);
        naive += std::abs(bars[n-1].close - bars[n].close);
    }
    const auto full = backtest(bars);
    check(full.tested == bars.size()-22, "aligned out-of-sample targets");
    near(full.mae, total/static_cast<double>(full.tested), "past predictions invariant to future data");
    near(full.baseline_mae, naive/static_cast<double>(full.tested), "baseline uses identical targets");
}

void reports(const fs::path& root, const fs::path& samples) {
    Universe stocks;
    std::vector<Article> news;
    check(read_quotes(samples/"quotes.csv", stocks).accepted == 125, "historical fixture");
    check(read_news(samples/"news.csv", news).accepted == 5, "news associations");
    const auto& bars = find_stock(stocks,"NVDA");
    models(bars);
    const auto items = analyze(bars);
    const auto news_file = root/"news.csv";
    save_text(news_file, "market,symbol,date,source,headline,url\n"
        "US,NVDA,2024-11-12,source,\"<script>, \"\"quoted\"\"\",https://example.com/event\n"
        "US,NVDA,2024-11-12,source,dup,https://example.com/event\n"
        "US,NVDA,2024-11-12,source,bad,javascript:bad\n");
    auto n = read_news(news_file, news);
    check(n.accepted == 1 && n.repeated == 1 && n.rejected == 1, "news validation");
    write_news(news_file, news);
    std::vector<Article> restored;
    check(read_news(news_file, restored).accepted == 6, "news persistence");
    write_chart(root/"chart.html", bars, items, restored);
    auto chart = read_all(root/"chart.html");
    check(chart.find("<svg") != chart.npos && chart.find("<polyline") != chart.npos, "inline chart");
    check(chart.find("&lt;script&gt;, &quot;quoted&quot;") != chart.npos, "escaped headline");
    check(chart.find("smics.com") == chart.npos, "article belongs to selected stock");
    write_metrics(root/"metrics.csv",bars,items);
    const auto csv = read_all(root/"metrics.csv");
    check(csv.find("return_z\n") != csv.npos, "CSV contains expected fields");
    const auto first_row = csv.substr(csv.find('\n')+1);
    check(first_row.substr(0, first_row.find('\n')).find(",,,,,,,,,,") != csv.npos,
          "unavailable metrics exported as empty fields");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("missing sample directory");
        Scratch scratch;
        dates();
        clean_and_store(scratch.path);
        indicators();
        reports(scratch.path, analyst::fs::u8path(argv[1]));
        std::cout << "Data, metrics, persistence, backtest and chart checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
