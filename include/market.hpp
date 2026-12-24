#pragma once // Includes this header at most once per source file.

#include <cstdint> // std::int64_t.

// A prediction market with two outcomes, priced by the logarithmic market scoring rule (LMSR).
// Every share of the winning outcome pays one credit. Every other share pays nothing.
namespace market { // Groups everything in this library.

// The two possible results of a market.
enum class Outcome {
	Yes, // The event happens.
	No, // The event does not happen.
};

// Returns the opposite outcome.
constexpr Outcome operator!(Outcome outcome) {
	return outcome == Outcome::Yes ? Outcome::No : Outcome::Yes; // Swaps Yes and No.
}

// The number of shares of each outcome in a market.
class MarketState {
public: // The interface for users of the class.
	// Creates a market with no shares.
	MarketState();

	// Creates a market with the given shares.
	// Throws std::invalid_argument if either number is negative.
	explicit MarketState(std::int64_t y_shares, std::int64_t n_shares);

	// Returns the number of shares of the given outcome.
	[[nodiscard]] std::int64_t quantity(Outcome outcome) const;

	// Adds shares to the given outcome. If it throws, the market is unchanged.
	// Throws std::invalid_argument if shares is negative.
	// Throws std::overflow_error if the new total does not fit in std::int64_t.
	void add(Outcome outcome, std::int64_t shares);

private: // The internal data.
	std::int64_t y_shares_; // Yes shares in the market.
	std::int64_t n_shares_; // No shares in the market.
};

// The market maker, which turns the state of a market into probabilities and prices.
class LMSR {
public: // The interface for users of the class.
	// Creates a market maker with the default liquidity.
	LMSR();

	// Creates a market maker with the given liquidity. Higher liquidity makes prices move less per share.
	// Throws std::invalid_argument if liquidity is not finite or is below the minimum.
	explicit LMSR(double liquidity);

	// Returns the liquidity.
	[[nodiscard]] double liquidity() const;

	// Returns the probability of the given outcome, from 0 to 1.
	[[nodiscard]] double probability(const MarketState& state, Outcome outcome) const;

	// Returns the price, in whole credits, of buying shares of the given outcome.
	// The price is rounded up and never exceeds the number of shares, which is their largest payout.
	// Only quotes the price: call MarketState::add to record the purchase.
	// Throws std::invalid_argument if shares is not positive.
	[[nodiscard]] std::int64_t quote_buy(const MarketState& state, Outcome outcome, std::int64_t shares) const;

private: // The internal data and helpers.
	static constexpr double DEFAULT_LIQUIDITY = 100.0; // Used when no liquidity is given.
	static constexpr double MIN_LIQUIDITY = 1.0; // The lowest liquidity allowed.

	// Returns an upper bound on the exact price of a purchase, before rounding to whole credits.
	[[nodiscard]] double cost_difference(const MarketState& state, Outcome outcome, std::int64_t shares) const;

	double liquidity_; // The liquidity of this market maker.
};

} // namespace market
