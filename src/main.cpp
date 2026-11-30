#include "analyst.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace {
using namespace analyst;
using Args = std::vector<std::string>;

void help() {
    std::cout << R"(stockanalystSystem · 中美历史股票数据分析
不加命令进入中文菜单。命令格式：
  stockanalystSystem [--data-dir DIR] COMMAND [ARGS...]
  list                         列出代码、市场与行情日期
  show SYMBOL [YYYY-MM-DD]      单日行情、区间概览和技术指标
  rank FIELD [US|CN|ALL] [DATE] 按指标降序，各股票须有该日记录
  news [SYMBOL]                公告摘要及官方来源
  chart SYMBOL [FILE.html]     导出日 K 线、布林带、成交量及新闻
  export SYMBOL [FILE.csv]     导出全部日期及指标
  model SYMBOL                 岭回归逐日回测与下一交易日历史估计
  anomalies [SYMBOL]           筛选绝对收益率 Z 分数达到 3 的记录
  import-quotes FILE.csv       清洗、合并并保存行情
  import-news FILE.csv         清洗、合并并保存新闻
指标字段：change pct sharpe k d j mid upper lower z
代码可简写为 AAPL 或写作 US:AAPL。指定日期的格式为 YYYY-MM-DD。
)";
}

fs::path program_dir(const std::string& argv0) {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const auto n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n > 0 && n < buffer.size()) {
        buffer.resize(n);
        return fs::path(buffer).parent_path();
    }
#endif
    return fs::absolute(fs::u8path(argv0)).parent_path();
}

void require_args(const Args& a, std::size_t least, std::size_t most) {
    if (a.size() < least || a.size() > most)
        throw std::invalid_argument("参数数量有误，使用 --help 查看示例格式");
}

void show_import(const ImportStats& stats) {
    std::cout << "新增 " << stats.accepted << "，重复 " << stats.repeated
              << "，无效 " << stats.rejected << '\n';
    for (const auto& reason : stats.reasons) std::cout << "  " << reason << '\n';
}

void check_saved(const ImportStats& stats, const fs::path& path) {
    if (stats.rejected) {
        show_import(stats);
        throw std::runtime_error("已保存的文件含无效记录：" + path.u8string());
    }
}

class Application {
public:
    Application(fs::path dir, const fs::path& samples, fs::path reports)
        : directory(std::move(dir)), report_dir(std::move(reports)) {
        auto stored_or_sample = [&](const std::string& name) {
            const auto stored = directory / name;
            return fs::exists(stored) ? stored : samples / name;
        };
        const auto quotes = stored_or_sample("quotes.csv");
        const auto stories = stored_or_sample("news.csv");
        check_saved(read_quotes(quotes, library.stocks), quotes);
        check_saved(read_news(stories, library.news), stories);
    }

    void execute(const Args& args) {
        const auto& cmd = args.at(0);
        if (cmd == "list") {
            require_args(args, 1, 1);
            list();
        } else if (cmd == "rank") {
            require_args(args, 2, 4);
            rank(args);
        } else if (cmd == "show") {
            require_args(args, 2, 3);
            show(find_stock(library.stocks, args[1]), args.size() == 3 ? args[2] : "");
        } else if (cmd == "model") {
            require_args(args, 2, 2);
            model(find_stock(library.stocks, args[1]));
        } else if (cmd == "news" || cmd == "anomalies") {
            require_args(args, 1, 2);
            const Series* selected = args.size() == 2 ? &find_stock(library.stocks, args[1]) : nullptr;
            if (cmd == "news") news(selected);
            else anomalies(selected);
        } else if (cmd == "chart" || cmd == "export") {
            require_args(args, 2, 3);
            const auto& bars = find_stock(library.stocks, args[1]);
            const auto& b = bars.back();
            const bool graph = cmd == "chart";
            const auto path = args.size() == 3 ? fs::u8path(args[2]) :
                report_dir / (b.market + "-" + b.symbol + (graph ? ".html" : ".csv"));
            const auto points = analyze(bars);
            if (graph) write_chart(path, bars, points, library.news);
            else write_metrics(path, bars, points);
            std::cout << "已生成 " << fs::absolute(path).u8string() << '\n';
        } else if (cmd == "import-quotes" || cmd == "import-news") {
            require_args(args, 2, 2);
            import(cmd, fs::u8path(args[1]));
        } else {
            throw std::invalid_argument("未知命令 " + cmd);
        }
    }

private:
    Library library;
    fs::path directory, report_dir;

    void import(const std::string& cmd, const fs::path& path) {
        // Publish an in-memory change only after its on-disk snapshot is complete.
        if (cmd == "import-quotes") {
            auto updated = library.stocks;
            const auto stats = read_quotes(path, updated);
            if (stats.accepted) {
                write_quotes(directory / "quotes.csv", updated);
                library.stocks.swap(updated);
            }
            show_import(stats);
        } else {
            auto updated = library.news;
            const auto stats = read_news(path, updated);
            if (stats.accepted) {
                write_news(directory / "news.csv", updated);
                library.news.swap(updated);
            }
            show_import(stats);
        }
    }

    void list() const {
        for (const auto& [id, bars] : library.stocks) {
            std::cout << id << "  " << bars.size() << " 日  " << bars.front().date
                      << " 至 " << bars.back().date << '\n';
        }
    }

    static void show(const Series& bars, const std::string& date) {
        auto end = bars.end();
        if (!date.empty()) {
            if (!valid_date(date)) throw std::invalid_argument("日期格式错误");
            auto it = std::lower_bound(bars.begin(), end, date, [](const Bar& b, const std::string& d) {
                return b.date < d;
            });
            if (it == end || it->date != date) throw std::invalid_argument("该日期没有行情");
            end = it + 1;
        }
        const Series past(bars.begin(), end);
        const auto& last = past.back();
        const auto p = analyze(past).back();
        const auto currency = last.market == "US" ? "USD" : "CNY";
        double lowest = last.low, highest = last.high;
        for (const auto& b : past) {
            lowest = std::min(lowest, b.low);
            highest = std::max(highest, b.high);
        }
        std::cout << key(last.market,last.symbol) << "  " << last.date << "  " << currency
                  << "\n开 " << format(last.open) << "  高 " << format(last.high)
                  << "  低 " << format(last.low) << "  收 " << format(last.close)
                  << "  成交量 " << last.volume << " 股\n涨跌额 " << format(p.change)
                  << "  涨跌幅(%) " << format(p.pct) << "  年化夏普 " << format(p.sharpe)
                  << "\nK " << format(p.k) << "  D " << format(p.d) << "  J " << format(p.j)
                  << "\nBOLL 下轨 " << format(p.lower) << "  中轨 " << format(p.mid)
                  << "  上轨 " << format(p.upper) << "\n截至当日 " << past.size()
                  << " 条记录，区间最低 " << format(lowest) << "，最高 " << format(highest) << '\n';
    }

    void rank(const Args& args) const {
        const auto& field = args[1];
        metric(Point{}, field); // Validate even when the selection is empty.
        const auto market = args.size() >= 3 ? upper(args[2]) : "ALL";
        if (market != "ALL" && market != "US" && market != "CN")
            throw std::invalid_argument("市场应为 ALL、US 或 CN");
        std::string date;
        if (args.size() == 4) {
            date = args[3];
            if (!valid_date(date)) throw std::invalid_argument("日期格式错误");
        } else {
            for (const auto& item : library.stocks) {
                const auto& b = item.second.back();
                if (market == "ALL" || market == b.market) date = std::max(date, b.date);
            }
        }
        const bool by_currency = field == "change" || field == "mid" ||
                                 field == "upper" || field == "lower";
        using Row = std::pair<double,std::string>;
        std::map<std::string,std::vector<Row>> groups;
        std::size_t missing_day = 0, missing_metric = 0;
        for (const auto& [id, bars] : library.stocks) {
            if (market != "ALL" && market != bars.back().market) continue;
            const auto it = std::lower_bound(bars.begin(), bars.end(), date,
                [](const Bar& b, const std::string& d) { return b.date < d; });
            if (it == bars.end() || it->date != date) { ++missing_day; continue; }
            const auto values = analyze(bars);
            const auto v = metric(values[static_cast<std::size_t>(it - bars.begin())], field);
            if (!v) { ++missing_metric; continue; }
            auto group = by_currency ? (it->market == "CN" ? "CNY" : "USD") : field;
            groups[group].emplace_back(*v, id);
        }
        std::cout << date << "  排序指标 " << field << '\n';
        for (auto& [name, rows] : groups) {
            std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
                return a.first != b.first ? a.first > b.first : a.second < b.second;
            });
            std::cout << "[" << name << "]\n";
            for (std::size_t i = 0; i < rows.size(); ++i)
                std::cout << i+1 << "  " << rows[i].second << "  " << format(rows[i].first) << '\n';
        }
        if (groups.empty()) std::cout << "无可排序记录。\n";
        std::cout << "无当日行情 " << missing_day << "，无指标值 " << missing_metric << '\n';
    }

    void news(const Series* selected) const {
        std::size_t count = 0;
        for (const auto& n : library.news) {
            if (selected && key(n.market,n.symbol) != key(selected->back().market,selected->back().symbol))
                continue;
            std::cout << n.date << "  " << key(n.market,n.symbol) << "  " << n.headline
                      << "\n  " << n.source << "  " << n.url << '\n';
            ++count;
        }
        std::cout << "共 " << count << " 条新闻。\n";
    }

    void anomalies(const Series* selected) const {
        std::size_t count = 0, eligible = 0;
        for (const auto& [id, bars] : library.stocks) {
            if (selected && selected != &bars) continue;
            const auto values = analyze(bars);
            for (std::size_t i = 0; i < bars.size(); ++i) {
                if (!values[i].z) continue;
                ++eligible;
                if (std::abs(*values[i].z) < 3) continue;
                std::cout << bars[i].date << "  " << id << "  Z=" << format(values[i].z)
                          << "  涨跌幅(%) " << format(values[i].pct) << '\n';
                ++count;
            }
        }
        std::cout << "可比较 " << eligible << " 个交易日记录，异常 " << count << " 条。\n";
    }

    static void model(const Series& bars) {
        const auto m = backtest(bars);
        const auto& b = bars.back();
        std::cout << key(b.market,b.symbol) << "  历史截点 " << b.date << "  "
                  << (b.market == "US" ? "USD" : "CNY") << '\n';
        if (!m.next_close) {
            std::cout << "历史不足，至少需要 22 根日线才能估计。\n";
            return;
        }
        std::cout << "下一交易日收盘估计 " << format(m.next_close)
                  << "  已知最后收盘 " << format(b.close) << '\n';
        if (m.tested)
            std::cout << "逐日回测 " << m.tested << " 次，模型 MAE " << format(m.mae)
                      << "，沿用前收盘的基线 MAE " << format(m.baseline_mae) << '\n';
        else std::cout << "尚无带真实下一日收盘的测试样本。\n";
    }
};

std::string ask(const std::string& prompt) {
    std::cout << prompt << " > " << std::flush;
    std::string input;
    std::getline(std::cin, input);
    input = trim(input);
    if (input.size() >= 2 && input.front() == '"' && input.back() == '"')
        input = input.substr(1, input.size() - 2);
    return input;
}

void menu(Application& app) {
    const Args commands{"", "list", "show", "rank", "news", "chart", "export", "model",
                        "anomalies", "import-quotes", "import-news"};
    while (std::cin) {
        std::cout << "\n中美股票历史分析\n1 股票列表   2 单日行情   3 指标排行   4 新闻"
                     "\n5 K 线图     6 导出指标   7 趋势回测   8 异常筛选"
                     "\n9 导入行情  10 导入新闻   0 退出\n";
        const auto choice = ask("选择");
        if (!std::cin || choice == "0") break;
        auto it = commands.begin() + 1;
        while (it != commands.end() && std::to_string(it - commands.begin()) != choice) ++it;
        if (it == commands.end()) { std::cout << "请输入菜单编号。\n"; continue; }
        Args args{*it};
        if (*it == "rank") {
            args.push_back(ask("指标 change/pct/sharpe/k/d/j/mid/upper/lower/z"));
            auto market = ask("市场 US/CN，回车选全部");
            args.push_back(market.empty() ? "ALL" : market);
            auto date = ask("日期 YYYY-MM-DD，回车选最近");
            if (!date.empty()) args.push_back(date);
        } else if (*it == "import-quotes" || *it == "import-news") {
            args.push_back(ask("CSV 文件路径"));
        } else if (*it != "list") {
            const bool optional = *it == "news" || *it == "anomalies";
            auto stock = ask(optional ? "股票代码，回车选全部" : "股票代码，如 AAPL、NVDA、688981.SS");
            if (!stock.empty() || !optional) args.push_back(stock);
            if (*it == "show") {
                auto date = ask("日期 YYYY-MM-DD，回车选最近");
                if (!date.empty()) args.push_back(date);
            }
        }
        if (!std::cin) break;
        try { app.execute(args); }
        catch (const std::exception& e) { std::cerr << "操作失败：" << e.what() << '\n'; }
    }
}

int run(Args args) {
    try {
        const auto dir = program_dir(args.front());
        args.erase(args.begin());
        if (args == Args{"--help"} || args == Args{"-h"}) { help(); return 0; }
        auto data = dir / "data";
        if (!args.empty() && args.front() == "--data-dir") {
            if (args.size() < 2) throw std::invalid_argument("--data-dir 需要目录路径");
            data = fs::u8path(args[1]);
            args.erase(args.begin(),args.begin()+2);
        }
        Application app(data, dir / "samples", dir / "reports");
        if (args.empty()) menu(app);
        else app.execute(args);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "错误：" << e.what() << '\n';
        return 1;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    Args arguments;
    for (int i = 0; i < argc; ++i) arguments.push_back(std::filesystem::path(argv[i]).u8string());
    return run(std::move(arguments));
}
#else
int main(int argc, char* argv[]) {
    return run(Args(argv, argv+argc));
}
#endif
