#pragma once
// Small numeric helpers shared by the metrics, downsampling and hitch code. Deterministic: no thread use, fixed order.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ludoris::analysis {

// Neumaier compensated summation. Accumulating in arrival order keeps results reproducible bit for bit.
class CompensatedSum {
public:
    void add(double x) {
        const double t = sum_ + x;
        if (std::fabs(sum_) >= std::fabs(x)) comp_ += (sum_ - t) + x; else comp_ += (x - t) + sum_;
        sum_ = t;
    }
    double value() const { return sum_ + comp_; }

private:
    double sum_ = 0.0;
    double comp_ = 0.0;
};

// Median of a non-empty vector (mean of the two middle values for an even count). Reorders `v`.
inline double medianInPlace(std::vector<double>& v) {
    const std::size_t n = v.size();
    const std::size_t mid = n / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
    const double upper = v[mid];
    if (n % 2 == 1) return upper;
    const double lower = *std::max_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid));
    return lower + (upper - lower) / 2.0;
}

inline bool isValidDuration(double ms) { return std::isfinite(ms) && ms > 0.0; }

// Nearest-rank index for percentile p = numerator/denominator over n sorted values: ceil(p*n) - 1, in exact integer
// arithmetic (no floating-point rounding at boundaries such as 0.999 * 1000).
inline std::size_t nearestRankIndex(std::size_t n, std::int64_t numerator, std::int64_t denominator) {
    const std::int64_t count = static_cast<std::int64_t>(n);
    const std::int64_t rank = (numerator * count + denominator - 1) / denominator;  // ceil(p*n)
    return static_cast<std::size_t>(rank <= 0 ? 0 : rank - 1);
}

}  // namespace ludoris::analysis
