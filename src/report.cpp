#include "analyst.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace analyst {
namespace {

std::string html(const std::string& input) {
    std::string escaped;
    for (char c : input) {
        switch (c) {
        case '&': escaped += "&amp;"; break;
        case '<': escaped += "&lt;"; break;
        case '>': escaped += "&gt;"; break;
        case '"': escaped += "&quot;"; break;
        case '\'': escaped += "&#39;"; break;
        default: escaped += c;
        }
    }
    return escaped;
}

void table_cell(std::ostream& out, Value v) {
    out << "<td>" << format(v, 2) << "</td>";
}

void check_series(const Series& bars, const std::vector<Point>& points) {
    if (bars.empty() || bars.size() != points.size())
        throw std::invalid_argument("行情为空或指标日期未对齐");
}

struct Scale {
    double lo, hi;
    double price_y(double p) const {
        return 290 - (p - lo) / (hi - lo) * 256;
    }
};

void line(std::ostream& out, double x1, double y1, double x2, double y2, const char* color) {
    out << "<line x1='" << x1 << "' y1='" << y1 << "' x2='" << x2 << "' y2='" << y2
        << "' stroke='" << color << "'/>";
}

void label(std::ostream& out, double x, double y, const std::string& text,
           const char* anchor = "start") {
    out << "<text x='" << x << "' y='" << y << "' text-anchor='" << anchor << "'>"
        << html(text) << "</text>";
}
} // namespace

void write_chart(const fs::path& path, const Series& bars, const std::vector<Point>& points,
                 const std::vector<Article>& news) {
    check_series(bars, points);
    const std::size_t end = bars.size();
    const std::size_t begin = end > 90 ? end - 90 : 0;
    const auto& last = bars.back();
    const auto& latest = points.back();
    const auto currency = last.market == "CN" ? "CNY" : "USD";
    double lo = bars[begin].low, hi = bars[begin].high;
    std::int64_t max_volume = 1;
    for (auto i = begin; i < end; ++i) {
        lo = std::min({lo, bars[i].low, points[i].lower.value_or(bars[i].low)});
        hi = std::max({hi, bars[i].high, points[i].upper.value_or(bars[i].high)});
        max_volume = std::max(max_volume, bars[i].volume);
    }
    const double pad = std::max((hi - lo) * 0.055, hi * 0.001);
    const Scale scale{lo - pad, hi + pad};
    const double step = 860.0 / static_cast<double>(end - begin);
    const double width = std::min(14.0, step * 0.68);
    const auto center = [&](std::size_t i) {
        return 80.0 + step * (static_cast<double>(i - begin) + 0.5);
    };

    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "<!doctype html><html lang='zh-CN'><meta charset='utf-8'>"
        << "<meta name='viewport' content='width=device-width,initial-scale=1'><title>"
        << html(last.symbol) << " · 历史行情</title>"
        << R"(<style>
*{box-sizing:border-box}body{margin:0;background:#f5f3ed;color:#172e33;font:16px/1.6 system-ui,sans-serif}
main{max-width:1100px;margin:auto;padding:32px 20px}header{border-block:3px solid #23434b;padding:18px 0}
h1{margin:0;font:700 clamp(30px,6vw,54px)/1.25 Georgia,serif}h2{font-size:20px}
p{margin:8px 0}.plot{overflow:auto;background:white;border:1px solid #c1ccc7}
svg{display:block;width:100%;min-width:660px}svg text{font:12px system-ui;fill:#42545c}
table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums}
td,th{padding:6px 10px;border-bottom:1px solid #cad2cb;text-align:right;white-space:nowrap}
td:first-child,th:first-child{text-align:left}a{color:#175375}.scroll{overflow-x:auto}
</style><main><header>)";
    out << "<h1>" << html(last.symbol) << "</h1><p>" << last.market << " · "
        << currency << " · " << bars[begin].date << " 至 " << last.date << " · "
        << end - begin << " 个交易日</p></header>"
        << "<h2>日 K 线与成交量</h2><p>阳线为蓝绿，阴线为橙红。金色为布林中轨，灰蓝色为上下轨。"
        << "悬停在蜡烛上可读当日开高低收。</p><div class='plot'>"
        << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 970 410' role='img' "
        << "aria-label='股票历史日 K 线、布林带及成交量'>";
    for (int tick = 0; tick <= 4; ++tick) {
        const double p = scale.lo + tick * (scale.hi - scale.lo) / 4;
        const double y = scale.price_y(p);
        line(out, 80, y, 940, y, "#e2e7e3");
        label(out, 72, y + 4, format(p, 2), "end");
    }

    for (auto field : {&Point::upper, &Point::lower, &Point::mid}) {
        out << "<polyline fill='none' stroke='" << (field == &Point::mid ? "#ac7816" : "#798e9f")
            << "' stroke-width='1.5' points='";
        for (auto i = begin; i < end; ++i) {
            const auto value = points[i].*field;
            if (value) out << center(i) << ',' << scale.price_y(*value) << ' ';
        }
        out << "'/>";
    }
    line(out, 80, 375, 940, 375, "#9aa8a7");
    label(out, 73, 330, "量 / 股", "end");
    for (auto i = begin; i < end; ++i) {
        const auto& b = bars[i];
        const char* color = b.close >= b.open ? "#087c73" : "#bc5130";
        const double x = center(i);
        const double top = scale.price_y(std::max(b.open, b.close));
        const double height = std::max(1.4, std::abs(scale.price_y(b.open) - scale.price_y(b.close)));
        const double vol = 58.0 * static_cast<double>(b.volume) / static_cast<double>(max_volume);
        out << "<g><title>" << b.date << " 开 " << format(b.open, 2) << " 高 " << format(b.high, 2)
            << " 低 " << format(b.low, 2) << " 收 " << format(b.close, 2) << " 量 " << b.volume
            << "</title>";
        line(out, x, scale.price_y(b.high), x, scale.price_y(b.low), color);
        out << "<rect fill='" << color << "' x='" << x-width/2 << "' y='" << top
            << "' width='" << width << "' height='" << height << "'/>"
            << "<rect fill='" << color << "' opacity='.65' x='" << x-width/2 << "' y='"
            << 375-vol << "' width='" << width << "' height='" << vol << "'/></g>";
    }
    label(out, 80, 398, bars[begin].date);
    label(out, 940, 398, last.date, "end");
    out << "</svg></div><h2>收盘摘要</h2><p>最新收盘 " << format(last.close, 2) << " "
        << currency << "，涨跌幅 " << format(latest.pct) << "%，20 日年化夏普 "
        << format(latest.sharpe) << "。</p><h2>最近 10 条记录</h2><div class='scroll'><table>"
        << "<tr><th>日期</th><th>开</th><th>高</th><th>低</th><th>收</th><th>成交量</th>"
        << "<th>K</th><th>D</th><th>J</th></tr>";
    for (auto i = end; i > (end > 10 ? end - 10 : 0);) {
        --i;
        const auto& b = bars[i];
        out << "<tr><td>" << b.date << "</td>";
        for (Value v : {Value(b.open),Value(b.high),Value(b.low),Value(b.close)}) table_cell(out,v);
        out << "<td>" << b.volume << "</td>";
        for (Value v : {points[i].k,points[i].d,points[i].j}) table_cell(out,v);
        out << "</tr>";
    }
    out << "</table></div><h2>区间内的公司与行业新闻</h2>";
    bool found = false;
    for (const auto& n : news) {
        if (n.market != last.market || n.symbol != last.symbol ||
            n.date < bars[begin].date || n.date > last.date) continue;
        out << "<p>" << n.date << " · <a href='" << html(n.url) << "'>" << html(n.headline)
            << "</a> · " << html(n.source) << "</p>";
        found = true;
    }
    if (!found) out << "<p>本区间暂无已导入的相关新闻。</p>";
    out << "</main></html>";
    save_text(path, out.str());
}

void write_metrics(const fs::path& path, const Series& bars, const std::vector<Point>& points) {
    check_series(bars, points);
    std::ostringstream out;
    out << "market,symbol,date,close,change,pct,sharpe,k,d,j,boll_mid,boll_upper,boll_lower,return_z\n";
    out << std::setprecision(12);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        const auto& b = bars[i];
        const auto& p = points[i];
        out << b.market << ',' << b.symbol << ',' << b.date << ',' << b.close;
        for (Value v : {p.change,p.pct,p.sharpe,p.k,p.d,p.j,p.mid,p.upper,p.lower,p.z}) {
            out << ',';
            if (v) out << *v;
        }
        out << '\n';
    }
    save_text(path, out.str());
}
} // namespace analyst
