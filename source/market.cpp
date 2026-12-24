// Implementation of the LMSR prediction market declared in market.hpp.
//
// With q_y Yes shares, q_n No shares and liquidity b, the LMSR cost function is
//     C(q_y, q_n) = b * log(exp(q_y / b) + exp(q_n / b)),
// and a purchase costs C(after) - C(before). Evaluating that directly would overflow
// exp() and cancel nearly all significant digits for large markets, so this file uses
// rearranged formulas and interval arithmetic. Quotes are taken from the upper end of
// the interval so that rounding errors favour the market maker, not the buyer.

#include "market.hpp"

#include <cstdint>
#include <stdexcept>
#include <limits>
#include <format>
#include <cassert>
#include <cmath>
#include <algorithm>

namespace market {

// Validate after initialization: if this throws, the object never comes into existence.
MarketState::MarketState(std::int64_t y_shares, std::int64_t n_shares) :
y_shares_(y_shares), n_shares_(n_shares) {
	if (y_shares < 0 || n_shares < 0)
		throw std::invalid_argument("The number of shares must be non-negative");
}

// An empty market, delegating to the validating constructor.
MarketState::MarketState() : MarketState(0, 0) {}

std::int64_t MarketState::quantity(Outcome outcome) const {
	return (outcome == Outcome::Yes ? y_shares_ : n_shares_);
}

// All checks run before any member changes, so a failed call leaves the market untouched.
void MarketState::add(Outcome outcome, std::int64_t shares) {
	if (shares < 0)
		throw std::invalid_argument("The number of shares must be non-negative");

	// Compare against the remaining capacity instead of computing the sum, because signed
	// overflow is undefined behaviour. Quantities are never negative, so the subtraction is safe.
	constexpr std::int64_t MAX_INT64 = std::numeric_limits<std::int64_t>::max();
	if (shares > MAX_INT64 - quantity(outcome))
		throw std::overflow_error("The number of shares overflows std::int64_t range");

	if (outcome == Outcome::Yes) y_shares_ += shares;
	else n_shares_ += shares;
}

// Each invalid input gets its own message. NaN is checked first because every ordered
// comparison with NaN is false, so it would slip through the range checks below.
LMSR::LMSR(double liquidity) : liquidity_(liquidity) {
	if (std::isnan(liquidity))
		throw std::invalid_argument("Liquidity must not be NaN");

	if (!std::isfinite(liquidity))
		throw std::invalid_argument("Liquidity must be finite");

	// Zero passes this check but is rejected by the minimum below.
	if (std::isless(liquidity, 0.0))
		throw std::invalid_argument("Liquidity must be positive");

	if (std::isless(liquidity, MIN_LIQUIDITY))
		throw std::invalid_argument(
			std::format("Liquidity must be at least {:.1f}", MIN_LIQUIDITY));
}

// Delegates so that the default goes through the same validation.
LMSR::LMSR() : LMSR(DEFAULT_LIQUIDITY) {}

double LMSR::liquidity() const {
	return liquidity_;
}

// The LMSR probability is the logistic function of the normalized share gap:
//     P(outcome) = 1 / (1 + exp(-x)),  x = (q_outcome - q_other) / b.
double LMSR::probability(const MarketState& state, Outcome outcome) const {
	// Subtract as integers: converting first would lose small gaps between huge quantities.
	// Both quantities are non-negative, so their difference always fits in std::int64_t.
	const double x = static_cast<double>(state.quantity(outcome)
		- state.quantity(!outcome)) / liquidity_;
	
	// The two branches are algebraically equal. Picking by sign keeps the exponent
	// nonpositive, so exp() stays within [0, 1] and can underflow but never overflow.
	if (std::isless(x, 0.0))
		return std::exp(x) / (std::exp(x) + 1.0);
	else
		return 1.0 / (1.0 + std::exp(-x));
}

// Numerical helpers, private to this file.
namespace {

constexpr double INF = std::numeric_limits<double>::infinity();

// A closed interval [lower, upper] meant to contain the exact value of a real quantity.
//
// Operations compute on the endpoints and then widen the result by one representable
// double on each side with std::nextafter. This covers basic arithmetic, which is correctly
// rounded. For exp, log1p and expm1 it assumes the standard library's error stays within
// that one step, which is typical but not guaranteed by the C++ standard.
struct Bound {
	double lower, upper;

	// Takes the endpoints as they are, without widening. The asserts catch overflow, NaN and
	// reversed endpoints in debug builds.
	Bound(double lower, double upper) : lower(lower), upper(upper) {
		assert(std::isfinite(lower) && std::isfinite(upper));
		assert(std::isgreaterequal(upper, lower));
	}

	// Encloses an integer, widening only when the conversion to double may have rounded.
	Bound(std::int64_t value) {
		double fp_value = static_cast<double>(value);

		// A double represents every integer from -2^53 through 2^53 exactly.
		constexpr std::int64_t MAX_REPR = 1ll << 53;

		if (-MAX_REPR <= value && value <= MAX_REPR) {
			// The conversion is exact, so the interval is a single point.
			this->lower = fp_value;
			this->upper = fp_value;
		} else if (value >= 0) {
			// Conversion rounds to a neighbouring double, so one step each way encloses the integer.
			this->lower = std::nextafter(fp_value, 0.0);
			this->upper = std::nextafter(fp_value, INF);
		} else {
			// Same as above, but for negative values zero lies in the upward direction.
			this->lower = std::nextafter(fp_value, -INF);
			this->upper = std::nextafter(fp_value, 0.0);
		}
	}

	// Treats a double as exact. Use it only for values that carry no error of their own.
	Bound(double value) : Bound(value, value) {}

	Bound() : Bound(0.0) {}

	// exp is increasing, so the endpoints map to the endpoints. The lower end is widened
	// towards 0 rather than -INF because exp is never negative.
	static Bound exp(const Bound& bound) {
		double lower = std::exp(bound.lower);
		double upper = std::exp(bound.upper);

		return {std::nextafter(lower, 0.0), std::nextafter(upper, INF)};
	}

	// Encloses log(1 + x), which is increasing and only defined for x > -1.
	static Bound log1p(const Bound& bound) {
		assert(std::isgreater(bound.lower, -1.0));

		double lower = std::log1p(bound.lower);
		double upper = std::log1p(bound.upper);

		return {std::nextafter(lower, -INF), std::nextafter(upper, INF)};
	}

	// Encloses exp(x) - 1, which is increasing and never falls below -1.
	static Bound expm1(const Bound& bound) {
		double lower = std::expm1(bound.lower);
		double upper = std::expm1(bound.upper);

		return {std::nextafter(lower, -1.0), std::nextafter(upper, INF)};
	}

	// Encloses the larger of two values. Selecting an endpoint is exact, so nothing is widened.
	static Bound max(const Bound& a, const Bound& b) {
		return {std::max(a.lower, b.lower), std::max(a.upper, b.upper)};
	}

	// Encloses |x|. The upper end is the larger endpoint magnitude. The lower end depends on the
	// sign: lower if the interval is nonnegative, -upper if it is nonpositive, and 0 if it
	// contains zero. The three-way max picks the right one. Handling the negative case matters:
	// a lower end of 0 there would make l() below report up to log(2) for a huge negative gap.
	static Bound abs(const Bound& bound) {
		double lower = std::abs(bound.lower);
		double upper = std::abs(bound.upper);

		return {std::max({bound.lower, -bound.upper, 0.0}), std::max(lower, upper)};
	}
};

// The extremes of a quotient lie at endpoint combinations, and which ones depends on the
// signs, so try all four. The divisor must not contain zero.
Bound operator/(const Bound& a, const Bound& b) {
	assert(std::isless(b.upper, 0.0) || std::isgreater(b.lower, 0.0));

	const auto [lower, upper] = std::minmax({
		a.lower / b.lower,
		a.lower / b.upper,
		a.upper / b.lower,
		a.upper / b.upper,
	});

	return {std::nextafter(lower, -INF), std::nextafter(upper, INF)};
}

// The smallest difference pairs a's lower end with b's upper end, and vice versa.
Bound operator-(const Bound& a, const Bound& b) {
	double lower = a.lower - b.upper;
	double upper = a.upper - b.lower;
	return {std::nextafter(lower, -INF), std::nextafter(upper, INF)};
}

// Negation is exact, so it only swaps the endpoints and needs no widening.
Bound operator-(const Bound& bound) {
	return {-bound.upper, -bound.lower};
}

// Addition is increasing in both operands, so matching endpoints pair up.
Bound operator+(const Bound& a, const Bound& b) {
	double lower = a.lower + b.lower;
	double upper = a.upper + b.upper;
	return {std::nextafter(lower, -INF), std::nextafter(upper, INF)};
}

// As with division, the signs decide which endpoint products are extreme, so try all four.
Bound operator*(const Bound& a, const Bound& b) {
	const auto [lower, upper] = std::minmax({
		a.lower * b.lower,
		a.lower * b.upper,
		a.upper * b.lower,
		a.upper * b.upper,
	});

	return {std::nextafter(lower, -INF), std::nextafter(upper, INF)};
}

// Encloses the logistic function p(x) = 1 / (1 + exp(-x)), the interval counterpart of
// LMSR::probability. It is increasing, so evaluating both ends of x is enough.
Bound p(const Bound& x_b) {
	// Encloses p at one point, choosing the form whose exponent is nonpositive.
	const auto at = [](double x) -> Bound {
		if (std::isless(x, 0.0)) {
			Bound e = Bound::exp(Bound(x));
			return e / (e + Bound(1.0));
		} else {
			Bound e = Bound::exp(Bound(-x));
			return Bound(1.0) / (Bound(1.0) + e);
		}
	};

	// Take the outermost values of both evaluations, since the ends of x may use different
	// forms with different rounding.
	return {std::min(at(x_b.lower).lower, at(x_b.upper).lower),
			std::max(at(x_b.lower).upper, at(x_b.upper).upper)};
}

// Encloses l(x) = log(1 + exp(-|x|)), the smooth correction in the identity
//     log(exp(a) + exp(c)) = max(a, c) + l(a - c).
// It peaks at log(2) when x = 0 and decays to 0 as |x| grows.
Bound l(const Bound& x_b) {
	return Bound::log1p(Bound::exp(-Bound::abs(x_b)));
}

// Purchase cost for small trades. Here t is the trade size and x the share gap, both
// divided by the liquidity b. The cost difference simplifies to
//     b * log((1 - p(x)) + p(x) * exp(t)) = b * log1p(p(x) * expm1(t)).
// log1p and expm1 keep precision when t is tiny, where 1 + t would round to 1.
// Not usable for large t, because expm1 overflows above roughly t = 709.
Bound f(const Bound& t_b, const Bound& x_b, const Bound& b_b) {
	return b_b * Bound::log1p(p(x_b) * Bound::expm1(t_b));
}

// Purchase cost for large trades. Applying the identity above l() to both cost terms gives
//     u + b * (l(x + t) - l(x)),  u = max(d + s, 0) - max(d, 0),
// where d is the share gap and s the trade size, both in whole shares. Nothing here grows
// exponentially, and the potentially huge part u is computed exactly in integers by h(),
// which avoids cancelling two large rounded doubles.
Bound g(const Bound& t_b, const Bound& x_b, const Bound& b_b, const Bound& u_b) {
	const Bound y_b = t_b + x_b;

	return u_b + b_b * (l(y_b) - l(x_b));
}

// Computes max(d + s, 0) - max(d, 0) exactly, without intermediate overflow.
std::int64_t h(const int64_t& d, const int64_t& s) {
	// The expression reduces to max(s, -d), and negating a nonnegative value is safe.
	if (d >= 0) return std::max(s, -d);

	// Now d < 0, so max(d, 0) is 0. Clamping s to be nonnegative does not change the result,
	// and adding numbers of opposite signs cannot overflow.
	return std::max(d + std::max(s, std::int64_t{0}), std::int64_t{0});
}

} // namespace

// Returns the upper end of an interval around the exact cost, choosing between f and g
// by trade size. Expects shares to be positive, which quote_buy checks.
double LMSR::cost_difference(const MarketState& state, Outcome outcome,
	std::int64_t shares) const {
	// Normalize the trade size by liquidity. The _b suffix marks values that are Bounds.
	const Bound b_b = Bound(liquidity_);
	const Bound t_b = Bound(shares) / b_b;

	// Compute the share gap in integers, as in LMSR::probability, so that only the final
	// conversion to Bound can round.
	const int64_t delta = state.quantity(outcome) - state.quantity(!outcome);
	const Bound x_b = Bound(delta) / b_b;

	// Encloses the cost at one normalized trade size t.
	const auto at = [&x_b, &b_b, &delta, &shares](double t) -> Bound {
		// Comfortably below the overflow point of expm1, yet large enough that the
		// precision f offers for small trades is no longer needed.
		constexpr double CROSSOVER_T = 100.0;

		if (std::isless(t, CROSSOVER_T))
			return f(Bound(t), x_b, b_b);
		else {
			const Bound u_b = Bound(h(delta, shares));
			return g(Bound(t), x_b, b_b, u_b);
		}
	};

	// The cost increases with t, but the t interval can straddle the cutoff and use a different
	// formula at each end, so take the larger of the two upper bounds.
	return std::max(at(t_b.lower).upper, at(t_b.upper).upper);
}

// Turns the upper bound on the cost into a whole number of credits.
std::int64_t LMSR::quote_buy(const MarketState& state, Outcome outcome,
	std::int64_t shares) const {
	if (shares <= 0)
		throw std::invalid_argument("The number of shares must be positive");

	// Round up so the market maker never undercharges. If the bound lands just above a whole
	// number, this can charge one credit more than the exact cost rounded up.
	const double cost = std::ceil(cost_difference(state, outcome, shares));

	assert(std::isfinite(cost));

	// Converting a double outside the std::int64_t range is undefined behaviour. This constant
	// is 2^63 - 1024, the largest double below 2^63. Anything above it falls back to the payout
	// cap, which is always at least the exact cost. The negated comparison also catches NaN.
	constexpr double MAX_INT64_D = 9'223'372'036'854'774'784.0;
	if (!std::islessequal(cost, MAX_INT64_D))
		return shares;

	// Each share pays at most one credit, so the exact cost never exceeds the number of shares.
	// The cap removes any excess added by widening and rounding up.
	return std::min(static_cast<std::int64_t>(cost), shares);
}

} // namespace market

