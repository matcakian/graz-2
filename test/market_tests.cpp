#include "market.hpp" // The library under test.

#include <catch2/catch_test_macros.hpp> // TEST_CASE, SECTION, CHECK and CAPTURE.
#include <catch2/matchers/catch_matchers_floating_point.hpp> // WithinAbs, for comparing doubles.

#include <algorithm> // std::max and std::min.
#include <cmath> // std::nextafter.
#include <cstdint> // std::int64_t.
#include <limits> // std::numeric_limits.
#include <stdexcept> // std::invalid_argument and std::overflow_error.
#include <vector> // std::vector, for the tables of cases.

using Catch::Matchers::WithinAbs; // Lets the checks say WithinAbs(...) directly.
using market::LMSR; // Lets the tests say LMSR instead of market::LMSR.
using market::MarketState; // Lets the tests say MarketState instead of market::MarketState.
using market::Outcome; // Lets the tests say Outcome instead of market::Outcome.

namespace { // Keeps the helpers below private to this file.

constexpr std::int64_t INT64_LARGEST = std::numeric_limits<std::int64_t>::max(); // Most shares a market can hold.
constexpr std::int64_t INT64_LOWEST = std::numeric_limits<std::int64_t>::min(); // Most negative share count.

constexpr double PROBABILITY_TOLERANCE = 1e-12; // Allowed absolute error of a probability.
constexpr std::int64_t QUOTE_TOLERANCE = 1; // Allowed overcharge of a quote, in credits.
constexpr std::int64_t QUOTE_TOLERANCE_DIVISOR = 1'000'000; // Allowed relative overcharge of 1e-6, as a divisor.

// The expected probabilities of one market.
struct ProbabilityCase {
	std::int64_t yes_shares; // Yes shares in the market.
	std::int64_t no_shares; // No shares in the market.
	double liquidity; // The LMSR liquidity parameter.
	double expected_yes; // Expected probability of Yes.
	double expected_no; // Expected probability of No.
};

// The cheapest acceptable quotes for buying the same number of shares of either outcome.
struct QuoteCase {
	std::int64_t yes_shares; // Yes shares in the market.
	std::int64_t no_shares; // No shares in the market.
	double liquidity; // The LMSR liquidity parameter.
	std::int64_t bought; // Number of shares to buy.
	std::int64_t minimum_yes; // Exact cost of buying Yes, rounded up to a whole credit.
	std::int64_t minimum_no; // Exact cost of buying No, rounded up to a whole credit.
};

// A market used to check rules that must hold everywhere.
struct Market {
	std::int64_t yes_shares; // Yes shares in the market.
	std::int64_t no_shares; // No shares in the market.
	double liquidity; // The LMSR liquidity parameter.
};

// Small markets, where the allowed overcharge is always one credit.
const std::vector<Market> SMALL_MARKETS = {
	{0, 0, 1.0}, // Empty, lowest liquidity.
	{0, 0, 100.0}, // Empty, default liquidity.
	{0, 40, 1.0}, // Yes is nearly impossible.
	{30, 10, 10.0}, // Yes is likely.
	{120, 150, 25.5}, // No is ahead, fractional liquidity.
	{500, 480, 1e6}, // Prices barely move.
};

// Checks the expected probability of both outcomes in every case.
void check_probabilities(const std::vector<ProbabilityCase>& cases) {
	for (const auto& [yes_shares, no_shares, liquidity, expected_yes, expected_no] : cases) { // Visits each case.
		CAPTURE(yes_shares, no_shares, liquidity); // Prints the case if a check fails.
		const LMSR lmsr(liquidity); // Creates the market maker.
		const MarketState state(yes_shares, no_shares); // Creates the market.

		CHECK_THAT(lmsr.probability(state, Outcome::Yes), WithinAbs(expected_yes, PROBABILITY_TOLERANCE)); // Checks Yes.
		CHECK_THAT(lmsr.probability(state, Outcome::No), WithinAbs(expected_no, PROBABILITY_TOLERANCE)); // Checks No.
	}
}

// Checks that a quote covers the cost, stays within the tolerance and never exceeds the payout.
void check_quote(std::int64_t quote, std::int64_t minimum, std::int64_t bought) {
	const auto tolerance = std::max(QUOTE_TOLERANCE, minimum / QUOTE_TOLERANCE_DIVISOR); // Uses the looser tolerance.
	const auto payout = bought; // Each share pays at most one credit.

	CHECK(quote >= minimum); // Never undercharges.
	CHECK(quote - minimum <= tolerance); // Never overcharges by more than the tolerance.
	CHECK(quote <= payout); // Never costs more than the shares can pay out.
}

// Checks the quotes for buying either outcome in every case.
void check_quotes(const std::vector<QuoteCase>& cases) {
	for (const auto& [yes_shares, no_shares, liquidity, bought, minimum_yes, minimum_no] : cases) { // Visits each case.
		CAPTURE(yes_shares, no_shares, liquidity, bought); // Prints the case if a check fails.
		const LMSR lmsr(liquidity); // Creates the market maker.
		const MarketState state(yes_shares, no_shares); // Creates the market.

		check_quote(lmsr.quote_buy(state, Outcome::Yes, bought), minimum_yes, bought); // Checks buying Yes.
		check_quote(lmsr.quote_buy(state, Outcome::No, bought), minimum_no, bought); // Checks buying No.
	}
}

} // namespace

// ---------------------------------------------------------------------------
// Outcome
// ---------------------------------------------------------------------------

TEST_CASE("Negating an outcome gives the opposite outcome", "[outcome]") { // Covers operator!.
	CHECK(!Outcome::Yes == Outcome::No); // Yes becomes No.
	CHECK(!Outcome::No == Outcome::Yes); // No becomes Yes.
}

// ---------------------------------------------------------------------------
// MarketState
// ---------------------------------------------------------------------------

TEST_CASE("MarketState construction", "[market]") { // Covers both constructors.
	SECTION("starts empty by default") { // Covers the default constructor.
		const MarketState state; // Creates a market without specifying quantities.

		CHECK(state.quantity(Outcome::Yes) == 0); // There are no Yes shares.
		CHECK(state.quantity(Outcome::No) == 0); // There are no No shares.
	}

	SECTION("stores the given quantities") { // Covers the main constructor.
		const MarketState state(10, 20); // Creates a market with different quantities.

		CHECK(state.quantity(Outcome::Yes) == 10); // The first argument is Yes.
		CHECK(state.quantity(Outcome::No) == 20); // The second argument is No.
	}

	SECTION("rejects negative quantities") { // Covers invalid quantities.
		CHECK_THROWS_AS(MarketState(-1, 0), std::invalid_argument); // Yes cannot be negative.
		CHECK_THROWS_AS(MarketState(0, -1), std::invalid_argument); // No cannot be negative.
	}
}

TEST_CASE("MarketState::add", "[market]") { // Covers adding shares.
	MarketState state(10, 20); // Gives every section a fresh market.

	SECTION("adds Yes shares only to Yes") { // Covers the Yes counter.
		state.add(Outcome::Yes, 5); // Adds five Yes shares.

		CHECK(state.quantity(Outcome::Yes) == 15); // Yes grows by five.
		CHECK(state.quantity(Outcome::No) == 20); // No is unchanged.
	}

	SECTION("adds No shares only to No") { // Covers the No counter.
		state.add(Outcome::No, 7); // Adds seven No shares.

		CHECK(state.quantity(Outcome::Yes) == 10); // Yes is unchanged.
		CHECK(state.quantity(Outcome::No) == 27); // No grows by seven.
	}

	SECTION("accepts zero shares") { // Covers the smallest valid amount.
		state.add(Outcome::Yes, 0); // Adds nothing.

		CHECK(state.quantity(Outcome::Yes) == 10); // Yes is unchanged.
		CHECK(state.quantity(Outcome::No) == 20); // No is unchanged.
	}

	SECTION("rejects negative shares and leaves the market unchanged") { // Covers invalid amounts.
		CHECK_THROWS_AS(state.add(Outcome::Yes, -1), std::invalid_argument); // Shares cannot be removed.
		CHECK_THROWS_AS(state.add(Outcome::No, INT64_LOWEST), std::invalid_argument); // The lowest value is rejected too.

		CHECK(state.quantity(Outcome::Yes) == 10); // Yes is unchanged.
		CHECK(state.quantity(Outcome::No) == 20); // No is unchanged.
	}

	SECTION("can fill an outcome up to the int64 limit") { // Covers the largest valid total.
		state.add(Outcome::No, INT64_LARGEST - 20); // Adds exactly the remaining room.

		CHECK(state.quantity(Outcome::No) == INT64_LARGEST); // No is now full.
	}

	SECTION("rejects overflow and leaves the market unchanged") { // Covers the first invalid total.
		CHECK_THROWS_AS(state.add(Outcome::No, INT64_LARGEST - 19), std::overflow_error); // One share too many.

		CHECK(state.quantity(Outcome::Yes) == 10); // Yes is unchanged.
		CHECK(state.quantity(Outcome::No) == 20); // No is unchanged.
	}
}

// ---------------------------------------------------------------------------
// LMSR construction
// ---------------------------------------------------------------------------

TEST_CASE("LMSR construction", "[lmsr]") { // Covers both constructors and liquidity().
	SECTION("uses a liquidity of 100 by default") { // Covers the default constructor.
		CHECK(LMSR().liquidity() == 100.0); // The default is stored exactly.
	}

	SECTION("stores the given liquidity") { // Covers the main constructor.
		CHECK(LMSR(25.5).liquidity() == 25.5); // The value is stored exactly.
	}

	SECTION("accepts the minimum liquidity but nothing below it") { // Covers the lower boundary.
		const double just_below_minimum = std::nextafter(1.0, 0.0); // The largest double below 1.

		CHECK(LMSR(1.0).liquidity() == 1.0); // The minimum itself is allowed.
		CHECK_THROWS_AS(LMSR(just_below_minimum), std::invalid_argument); // Slightly less is not.
		CHECK_THROWS_AS(LMSR(0.0), std::invalid_argument); // Zero is not.
		CHECK_THROWS_AS(LMSR(-1.0), std::invalid_argument); // Negative values are not.
	}

	SECTION("rejects non-finite liquidity") { // Covers infinities and NaN.
		constexpr double INFINITE = std::numeric_limits<double>::infinity(); // Positive infinity.
		constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN(); // Not a number.

		CHECK_THROWS_AS(LMSR(INFINITE), std::invalid_argument); // Positive infinity is rejected.
		CHECK_THROWS_AS(LMSR(-INFINITE), std::invalid_argument); // Negative infinity is rejected.
		CHECK_THROWS_AS(LMSR(NOT_A_NUMBER), std::invalid_argument); // NaN is rejected.
	}
}

// ---------------------------------------------------------------------------
// LMSR::probability
// ---------------------------------------------------------------------------

TEST_CASE("LMSR::probability matches known values", "[lmsr][probability]") { // Compares against precomputed values.
	SECTION("when the quantities are equal") { // Neither outcome leads.
		check_probabilities({ // Checks every row below.
			// Yes           No              liquidity  P(Yes)  P(No)
			{0,              0,              1.0,       0.5,    0.5},   // Empty market.
			{10,             10,             15.0,      0.5,    0.5},   // Small market.
			{INT64_LARGEST,  INT64_LARGEST,  100.0,     0.5,    0.5},   // Full market.
		});
	}

	SECTION("when No is ahead") { // Yes is the less likely outcome.
		check_probabilities({ // Checks every row below.
			// Yes  No    liquidity  P(Yes)                 P(No)
			{40,    50,   10.0,      0.2689414213699951,    0.7310585786300049}, // Behind by 1x the liquidity.
			{8,     28,   10.0,      0.1192029220221175,    0.8807970779778823}, // Behind by 2x the liquidity.
			{15,    20,   2.5,       0.1192029220221175,    0.8807970779778823}, // Same ratio, so same probabilities.
			{15,    65,   10.0,      0.0066928509242849,    0.9933071490757153}, // Behind by 5x the liquidity.
			{0,     100,  10.0,      0.0000453978687024,    0.9999546021312976}, // Behind by 10x the liquidity.
			{0,     20,   1.0,       2.061153618190204e-9,  0.9999999979388463}, // Behind by 20x the liquidity.
		});
	}

	SECTION("when Yes is ahead") { // Yes is the more likely outcome.
		check_probabilities({ // Checks every row below.
			// Yes       No   liquidity  P(Yes)               P(No)
			{43,         13,  10.0,      0.9525741268224334,  0.0474258731775668}, // Ahead by 3x the liquidity.
			{70,         0,   10.0,      0.9990889488055994,  0.0009110511944006}, // Ahead by 7x the liquidity.
			{101,        1,   10.0,      0.9999546021312976,  0.0000453978687024}, // Ahead by 10x the liquidity.
			{1'000'000,  0,   1e6,       0.7310585786300049,  0.2689414213699951}, // Large market, ahead by 1x the liquidity.
		});
	}

	SECTION("when only the liquidity changes") { // Shows how liquidity dampens a lead.
		check_probabilities({ // Checks every row below.
			// Yes  No    liquidity  P(Yes)               P(No)
			{20,    15,   1.0,       0.9933071490757153,  0.0066928509242849}, // Low liquidity gives extreme probabilities.
			{20,    15,   2.5,       0.8807970779778823,  0.1192029220221175}, // Higher liquidity moves them towards one half.
			{20,    15,   10.0,      0.6224593312018546,  0.3775406687981454}, // Closer still.
			{20,    15,   100.0,     0.5124973964842103,  0.4875026035157896}, // Default liquidity.
			{101,   1,    250.0,     0.5986876601124520,  0.4013123398875480}, // Wider gap, moderate liquidity.
			{20,    15,   1e6,       0.5000012500000000,  0.4999987500000000}, // High liquidity.
			{0,     100,  1e9,       0.4999999750000001,  0.5000000250000000}, // Very high liquidity.
			{101,   1,    1e12,      0.5000000000250000,  0.4999999999750000}, // Almost exactly one half.
		});
	}

	SECTION("when the inputs are extreme") { // Guards against overflow and lost precision.
		check_probabilities({ // Checks every row below.
			// Yes           No                  liquidity  P(Yes)               P(No)
			{INT64_LARGEST,  0,                  1.0,       1.0,                 0.0},                // Largest possible lead for Yes.
			{0,              INT64_LARGEST,      1.0,       0.0,                 1.0},                // Largest possible lead for No.
			{INT64_LARGEST,  INT64_LARGEST - 1,  1.0,       0.7310585786300049,  0.2689414213699951}, // Lead a double cannot see.
			{INT64_LARGEST,  0,                  1e300,     0.5,                 0.5},                // Liquidity that dwarfs any lead.
		});
	}
}

TEST_CASE("LMSR::probability follows the rules of probability", "[lmsr][probability]") { // Checks rules that need no precomputed values.
	for (const auto& [yes_shares, no_shares, liquidity] : SMALL_MARKETS) { // Visits each market.
		CAPTURE(yes_shares, no_shares, liquidity); // Prints the market if a check fails.
		const LMSR lmsr(liquidity); // Creates the market maker.
		const MarketState state(yes_shares, no_shares); // Creates the market.
		const MarketState swapped(no_shares, yes_shares); // Creates the same market with the outcomes swapped.
		const double yes = lmsr.probability(state, Outcome::Yes); // Reads the probability of Yes.
		const double no = lmsr.probability(state, Outcome::No); // Reads the probability of No.

		CHECK_THAT(yes + no, WithinAbs(1.0, PROBABILITY_TOLERANCE)); // One of the outcomes must happen.
		CHECK_THAT(lmsr.probability(swapped, Outcome::No), WithinAbs(yes, PROBABILITY_TOLERANCE)); // Neither side is favoured.
	}
}

// ---------------------------------------------------------------------------
// LMSR::quote_buy
// ---------------------------------------------------------------------------

TEST_CASE("LMSR::quote_buy rejects non-positive purchases", "[lmsr][quote]") { // Covers invalid purchase sizes.
	const LMSR lmsr; // Uses the default liquidity.
	const MarketState state(10, 20); // Creates an ordinary market.

	CHECK_THROWS_AS(lmsr.quote_buy(state, Outcome::Yes, 0), std::invalid_argument); // Buying nothing is invalid.
	CHECK_THROWS_AS(lmsr.quote_buy(state, Outcome::Yes, -1), std::invalid_argument); // Selling is not supported.
	CHECK_THROWS_AS(lmsr.quote_buy(state, Outcome::No, INT64_LOWEST), std::invalid_argument); // Nor is the lowest value.
}

TEST_CASE("LMSR::quote_buy matches known costs", "[lmsr][quote]") { // Compares against precomputed costs.
	SECTION("when the quantities are equal") { // Neither outcome leads.
		check_quotes({ // Checks every row below.
			// Yes       No          liquidity  bought      minimum Yes  minimum No
			{0,          0,          1.0,       1,          1,           1},          // One share.
			{0,          0,          1.0,       2,          2,           2},          // Two shares.
			{0,          0,          1.0,       3,          3,           3},          // Three shares.
			{0,          0,          100.0,     100,        63,          63},         // Default liquidity.
			{25,         25,         10.0,      15,         11,          11},         // Low liquidity.
			{250,        250,        100.0,     75,         45,          45},         // Medium market.
			{500'000,    500'000,    1e6,       100'000,    51'250,      51'250},     // Large market.
			{3'000'000,  3'000'000,  100.0,     2'000'000,  1'999'931,   1'999'931},  // Purchase far above the liquidity.
		});
	}

	SECTION("when the quantities are close") { // The lead is small.
		check_quotes({ // Checks every row below.
			// Yes     No        liquidity  bought  minimum Yes  minimum No
			{0,        1,        1.0,       1,      1,           1},          // Draws level.
			{0,        1,        1.0,       2,      1,           2},          // Overtakes by one.
			{0,        1,        1.0,       3,      2,           3},          // Overtakes by two.
			{1,        0,        1.25,      10,     10,          9},          // Yes leads by one.
			{1,        2,        2.5,       9,      7,           8},          // No leads by one.
			{15,       20,       2.5,       8,      4,           8},          // No leads by five.
			{255,      256,      1.25,      2,      1,           2},          // Low liquidity.
			{4'096,    4'095,    100.0,     150,    102,         101},        // Default liquidity.
			{800'000,  800'001,  100.0,     200,    143,         144},        // Large quantities.
		});
	}

	SECTION("when one outcome is clearly ahead") { // The lead is larger.
		check_quotes({ // Checks every row below.
			// Yes        No           liquidity  bought      minimum Yes  minimum No
			{2,           10,          2.5,       11,         4,           11},         // No leads a tiny market.
			{10,          2,           25.5,      49,         38,          32},         // Yes leads slightly.
			{10,          100,         25.5,      50,         5,           50},         // No leads by several times the liquidity.
			{100,         10,          25.5,      51,         51,          5},          // Yes leads by several times the liquidity.
			{10,          100,         1e3,       100,        50,          54},         // High liquidity softens the lead.
			{40,          75,          10.0,      20,         2,           20},         // No stays ahead.
			{75,          40,          10.0,      35,         35,          7},          // No draws level.
			{125,         175,         25.5,      100,        50,          97},         // The purchase mirrors the lead, so it costs exactly half.
			{320,         470,         50.0,      300,        150,         298},        // Another mirrored purchase.
			{900,         1'000,       100.0,     150,        67,          127},        // Yes overtakes slightly.
			{100,         1'000,       100.0,     1'000,      132,         1'000},      // Yes overtakes after a long climb.
			{1'250,       1'800,       250.0,     700,        234,         676},        // Medium market.
			{12'000,      18'500,      5e3,       4'000,      1'166,       3'373},      // Thousands of shares.
			{62'000,      58'000,      2.5e3,     9'000,      8'555,       4'858},      // Tens of thousands of shares.
			{125'000,     275'000,     1e5,       225'000,    93'546,      207'184},    // Hundreds of thousands of shares.
			{1'250'000,   1'700'000,   1e5,       500'000,    96'303,      498'903},    // Millions of shares.
			{45'000'000,  57'000'000,  1e7,       1'000'000,  240'529,     777'260},    // Tens of millions of shares.
		});
	}

	SECTION("when Yes is nearly worthless until it catches up") { // The lead dwarfs the liquidity.
		check_quotes({ // Checks every row below.
			// Yes  No      liquidity  bought  minimum Yes  minimum No
			{0,     100,    1.0,       99,     1,           99},         // Stops one share short.
			{0,     100,    1.0,       100,    1,           100},        // Draws level.
			{0,     100,    1.0,       101,    2,           101},        // Overtakes by one.
			{0,     1'000,  1.0,       999,    1,           999},        // Stops one share short of a wider gap.
			{0,     1'000,  1.0,       1'000,  1,           1'000},      // Closes the wider gap.
			{0,     1'000,  1.0,       1'001,  2,           1'001},      // Overtakes the wider gap by one.
			{0,     1'000,  10.0,      999,    7,           999},        // Stops one share short with more liquidity.
			{0,     1'000,  10.0,      1'000,  7,           1'000},      // Closes the gap with more liquidity.
			{0,     1'000,  10.0,      1'001,  8,           1'001},      // Overtakes by one with more liquidity.
		});
	}

	SECTION("when the cost is almost exactly a whole number") { // Guards against rounding down by mistake.
		check_quotes({ // Checks every row below.
			// Yes  No      liquidity  bought  minimum Yes  minimum No
			{0,     50,     1.0,       75,     26,          75},         // Yes costs 25 + 1.4e-11.
			{0,     100,    1.0,       150,    51,          150},        // Yes costs 50 + 1.9e-22.
			{0,     100,    1.0,       199,    100,         199},        // Yes costs 99 + 6.4e-44.
			{0,     100,    1.0,       200,    100,         200},        // Yes costs exactly 100.
			{0,     100,    1.0,       201,    101,         201},        // Yes costs 101 - 2.4e-44.
			{0,     1'000,  10.0,      1'500,  501,         1'500},      // Yes costs 500 + 1.9e-21.
		});
	}

	SECTION("when the liquidity is very high") { // Guards against losing tiny price changes.
		check_quotes({ // Checks every row below.
			// Yes       No    liquidity  bought      minimum Yes  minimum No
			{1'000,      100,  1e6,       100'000,    51'272,      51'227},     // Yes is slightly dearer.
			{1'000'000,  0,    1e6,       1'000'000,  813'667,     379'886},    // Lead and purchase equal the liquidity.
			{0,          0,    1e12,      2,          2,           2},          // Each costs 1 + 5e-13.
			{0,          0,    1e12,      1'000'000,  500'001,     500'001},    // Each share costs about half a credit.
			{0,          0,    1e300,     1'000'001,  500'001,     500'001},    // Every share costs half a credit.
		});
	}

	SECTION("when the quantities are too large for a double to hold exactly") { // Guards against converting to double too early.
		check_quotes({ // Checks every row below.
			// Yes                   No                      liquidity  bought      minimum Yes  minimum No
			{999'999'999,            1'000'000'000,          25.5,      50,         36,          37},         // Still exact, for comparison.
			{1'000'000'000'001,      1'000'000'000'000,      1e9,       100'000,    50'002,      50'002},     // Also still exact.
			{9'007'199'254'740'991,  9'007'199'254'740'992,  1.0,       2,          1,           2},          // At the limit of 2^53.
			{9'007'199'254'740'992,  9'007'199'254'740'993,  1.0,       2,          1,           2},          // Just past the limit.
			{9'007'199'254'740'993,  9'007'199'254'740'991,  2.5,       3,          3,           2},          // Straddles the limit.
			{9'007'199'254'740'993,  9'007'199'254'740'993,  1e12,      1'000'000,  500'001,     500'001},    // High liquidity.
			{INT64_LARGEST,          INT64_LARGEST,          100.0,     1'000'000,  999'931,     999'931},    // Full market.
		});
	}

	SECTION("when one outcome is practically certain") { // Prices are nearly 0 or 1 credit per share.
		check_quotes({ // Checks every row below.
			// Yes           No          liquidity  bought      minimum Yes  minimum No
			{1'000'000,      0,          1.0,       1,          1,           1},          // Even a worthless share costs one credit.
			{1'000'000,      0,          1.0,       1'000'000,  1'000'000,   1},          // Closing the gap costs only ln(2) credits.
			{INT64_LARGEST,  0,          1.0,       1,          1,           1},          // Largest possible lead.
			{INT64_LARGEST,  1'000'000,  100.0,     100'000,    100'000,     1},          // Large purchase at a huge lead.
		});
	}

	SECTION("when a purchase closes an enormous gap") { // Guards against cancellation between two huge terms.
		check_quotes({ // Checks every row below.
			// Yes  No                          liquidity  bought                      minimum Yes  minimum No
			{0,     10'000'000'000'000'000,     1.0,       10'000'000'000'000'000,     1,           10'000'000'000'000'000},    // Yes costs ln(2).
			{0,     1'000'000'000'000'000'000,  100.0,     1'000'000'000'000'000'000,  70,          1'000'000'000'000'000'000}, // Yes costs 100 * ln(2).
			{0,     INT64_LARGEST,              1.0,       INT64_LARGEST,              1,           INT64_LARGEST},             // Yes costs ln(2) at the largest gap.
		});
	}

	SECTION("when buying as many shares as possible") { // Guards against overflow in the result.
		check_quotes({ // Checks every row below.
			// Yes  No  liquidity  bought          minimum Yes             minimum No
			{0,     0,  100.0,     INT64_LARGEST,  INT64_LARGEST - 69,     INT64_LARGEST - 69},    // Costs the payout minus 100 * ln(2).
			{0,     0,  1e300,     INT64_LARGEST,  INT64_LARGEST / 2 + 1,  INT64_LARGEST / 2 + 1}, // Costs half the payout.
		});
	}
}

TEST_CASE("LMSR::quote_buy never allows a guaranteed profit", "[lmsr][quote]") { // Covers holding both outcomes at once.
	const std::vector<std::int64_t> amounts = {1, 2, 10, 75, 1'000}; // Position sizes to combine.

	for (const auto& [yes_shares, no_shares, liquidity] : SMALL_MARKETS) { // Visits each market.
		const LMSR lmsr(liquidity); // Creates the market maker.

		for (const Outcome first : {Outcome::Yes, Outcome::No}) { // Tries buying either outcome first.
			for (const std::int64_t first_bought : amounts) { // Visits each size of the first purchase.
				for (const std::int64_t second_bought : amounts) { // Visits each size of the second purchase.
					const bool yes_first = first == Outcome::Yes; // Makes the purchase order printable.
					CAPTURE(yes_shares, no_shares, liquidity, yes_first, first_bought, second_bought); // Prints the case if a check fails.
					MarketState state(yes_shares, no_shares); // Creates a fresh market.

					const auto first_cost = lmsr.quote_buy(state, first, first_bought); // Prices the first purchase.
					state.add(first, first_bought); // Applies it, which moves the prices.
					const auto second_cost = lmsr.quote_buy(state, !first, second_bought); // Prices the opposite purchase.
					const auto guaranteed_payout = std::min(first_bought, second_bought); // The payout in the worst outcome.

					CHECK(first_cost + second_cost >= guaranteed_payout); // The worst outcome never pays more than was spent.
				}
			}
		}
	}
}

TEST_CASE("LMSR::quote_buy never charges less for more shares", "[lmsr][quote]") { // Covers the order of the quotes.
	constexpr std::int64_t LARGEST_PURCHASE = 1'000; // Enough to overtake the leader in every small market.

	for (const auto& [yes_shares, no_shares, liquidity] : SMALL_MARKETS) { // Visits each market.
		const LMSR lmsr(liquidity); // Creates the market maker.
		const MarketState state(yes_shares, no_shares); // Creates the market.

		for (const Outcome outcome : {Outcome::Yes, Outcome::No}) { // Visits both outcomes.
			const bool buying_yes = outcome == Outcome::Yes; // Makes the outcome printable.
			auto previous_cost = lmsr.quote_buy(state, outcome, 1); // Starts from the smallest purchase.

			for (std::int64_t bought = 2; bought <= LARGEST_PURCHASE; ++bought) { // Grows the purchase one share at a time.
				CAPTURE(yes_shares, no_shares, liquidity, buying_yes, bought); // Prints the case if a check fails.
				const auto cost = lmsr.quote_buy(state, outcome, bought); // Prices the bigger purchase.

				CHECK(cost >= previous_cost); // One more share never lowers the cost.
				previous_cost = cost; // Becomes the baseline for the next size.
			}
		}
	}
}
