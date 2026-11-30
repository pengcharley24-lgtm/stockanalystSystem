#include "analyst.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace analyst {
namespace {

constexpr std::size_t stochastic_days = 9;
constexpr std::size_t band_days = 20;
constexpr std::size_t return_days = 20;
constexpr double annual_sessions = 252.0;

struct Moments {
    std::size_t count = 0;
    double mean = 0;
    double squares = 0;

    void add(double value) {
        ++count;
        const double delta = value - mean;
        mean += delta / static_cast<double>(count);
        squares += delta * (value - mean);
    }

    double deviation(bool sample) const {
        const auto denominator = sample ? count - 1 : count;
        return std::sqrt(std::max(0.0, squares) / static_cast<double>(denominator));
    }
};

double daily_return(const Series& bars, std::size_t i) {
    return bars[i].close / bars[i - 1].close - 1.0;
}

// Online centered sums are sufficient to fit a two-feature ridge regression.
// The intercept is handled by centering and is not penalized.
struct Ridge {
    std::size_t n = 0;
    double mx = 0, my = 0, mt = 0;
    double xx = 0, xy = 0, yy = 0, xt = 0, yt = 0;

    void add(double x, double y, double target) {
        ++n;
        const double dx = x - mx;
        const double dy = y - my;
        const double dt = target - mt;
        mx += dx / static_cast<double>(n);
        my += dy / static_cast<double>(n);
        mt += dt / static_cast<double>(n);
        xx += dx * (x - mx);
        xy += dx * (y - my);
        yy += dy * (y - my);
        xt += dx * (target - mt);
        yt += dy * (target - mt);
    }

    double estimate(double x, double y) const {
        // Inputs and target are percentage points. Fixed penalty in those units.
        constexpr double penalty = 1.0;
        const double a = xx + penalty;
        const double b = yy + penalty;
        const double determinant = a * b - xy * xy;
        if (!(determinant > 0) || !std::isfinite(determinant)) return mt;
        const double bx = (b * xt - xy * yt) / determinant;
        const double by = (a * yt - xy * xt) / determinant;
        return mt + bx * (x - mx) + by * (y - my);
    }
};

std::array<double, 2> features(const Series& bars, std::size_t day) {
    return {100 * daily_return(bars, day),
            100 * (bars[day].close / bars[day - 5].close - 1)};
}
} // namespace

std::vector<Point> analyze(const Series& bars) {
    std::vector<Point> points(bars.size());
    double k = 50, d = 50;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        const auto& today = bars[i];
        auto& p = points[i];
        if (i > 0) {
            p.change = today.close - bars[i - 1].close;
            p.pct = 100 * daily_return(bars, i);
        }

        if (i + 1 >= stochastic_days) {
            double high = today.high, low = today.low;
            for (auto j = i + 1 - stochastic_days; j <= i; ++j) {
                high = std::max(high, bars[j].high);
                low = std::min(low, bars[j].low);
            }
            const double rsv = high == low ? 50 : 100 * (today.close - low) / (high - low);
            k = (2 * k + rsv) / 3;
            d = (2 * d + k) / 3;
            p.k = k;
            p.d = d;
            p.j = 3 * k - 2 * d;
        }

        if (i + 1 >= band_days) {
            Moments closes;
            for (auto j = i + 1 - band_days; j <= i; ++j) closes.add(bars[j].close);
            const double spread = 2 * closes.deviation(false);
            p.mid = closes.mean;
            p.upper = closes.mean + spread;
            p.lower = closes.mean - spread;
        }

        if (i >= return_days) {
            Moments returns;
            for (auto j = i + 1 - return_days; j <= i; ++j) returns.add(daily_return(bars, j));
            const double sd = returns.deviation(true);
            if (sd > 1e-12) p.sharpe = std::sqrt(annual_sessions) * returns.mean / sd;
        }

        // Compare today's return with the previous 20. Today is excluded.
        if (i > return_days) {
            Moments history;
            for (auto j = i - return_days; j < i; ++j) history.add(daily_return(bars, j));
            const double sd = history.deviation(true);
            if (sd > 1e-12) p.z = (daily_return(bars, i) - history.mean) / sd;
        }
    }
    return points;
}

Model backtest(const Series& bars) {
    Model result;
    Ridge regression;
    // Day t can only train on outcomes that have closed by day t.
    for (std::size_t t = 6; t < bars.size(); ++t) {
        const auto previous = features(bars, t - 1);
        regression.add(previous[0], previous[1], 100 * daily_return(bars, t));
        if (regression.n < 16) continue;
        const auto current = features(bars, t);
        const double estimated_return = regression.estimate(current[0], current[1]);
        const double prediction = bars[t].close * (1 + estimated_return / 100.0);
        if (t + 1 == bars.size()) {
            result.next_close = prediction;
        } else {
            ++result.tested;
            result.mae += std::abs(prediction - bars[t + 1].close);
            result.baseline_mae += std::abs(bars[t].close - bars[t + 1].close);
        }
    }
    if (result.tested) {
        result.mae /= static_cast<double>(result.tested);
        result.baseline_mae /= static_cast<double>(result.tested);
    }
    return result;
}

Value metric(const Point& point, const std::string& field) {
    if (field == "change") return point.change;
    if (field == "pct") return point.pct;
    if (field == "sharpe") return point.sharpe;
    if (field == "k") return point.k;
    if (field == "d") return point.d;
    if (field == "j") return point.j;
    if (field == "mid") return point.mid;
    if (field == "upper") return point.upper;
    if (field == "lower") return point.lower;
    if (field == "z") return point.z;
    throw std::invalid_argument("未知指标，请用 change/pct/sharpe/k/d/j/mid/upper/lower/z");
}

std::string format(Value number, int precision) {
    if (!number || !std::isfinite(*number)) return "--";
    std::ostringstream out;
    out << std::fixed << std::setprecision(precision) << *number;
    return out.str();
}
} // namespace analyst
