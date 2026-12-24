#ifndef _Aria_FFMarketRank_h_
#define _Aria_FFMarketRank_h_

// Pure helpers for the T7 market relevance ranking. No browser involvement:
// input is the ForexManager state (events from any source + the instrument
// catalog scraped from FF /market), output is a deterministically sorted
// relevance list for the CLI.
//
// Instrument universe source (probed live 2026-12-24): the /market hub page
// carries FF's full catalog in its Vuex store at
//   window.dataStore._modules.root._children['mds-core'].state.instrumentList
// — an array of ~95 objects with id/name ("USD/MXN")/title/class/rank, where
// rank is FF's own site-wide popularity ordering (1 = EUR/USD, 2 = Gold, …).
// Classes observed: Forex, Crypto, Metal, Energy.
//
// Scoring model (all components in [0, 1], weights summing to 1):
//   score = 0.4 * impact_weight + 0.3 * rank_weight + 0.3 * proximity_weight
// Events outside the ±48 h relevance window score exactly 0 and never make a
// row; an instrument only appears when at least one of its currency-matching
// events is inside the window.

struct ForexRelevanceRow : Moveable<ForexRelevanceRow> {
	String symbol;      // instrument name, e.g. "EUR/USD" (map key in .instruments)
	int    rank;        // FF market rank (1 = most traded); 0 when absent/junk
	String klass;       // instrument class name ("Forex", "Crypto", "Metal", …)
	double score;       // composite relevance, see formula above
	int    in_window;   // how many currency-matching events lie inside the window
	String event_id;    // best-scoring matching event (tie-breaks below)
	String event_name;
	String impact;
	Time   event_time;
};

// Impact weight: High 1.0, Medium 0.5, Low 0.25, anything else (including
// empty/unknown like "holiday") 0.1. Case-insensitive via ASCII upper-casing.
double FFImpactWeight(const String& impact);

// Rank weight 1/rank for rank >= 1, else 0 (missing/junk rank data
// contributes nothing but does not erase the other components). Plain
// reciprocal keeps every fixture an exact rational — no libm dependency.
double FFRankWeight(int rank);

// True when either '/'-delimited token of symbol equals currency
// (case-insensitive, whitespace-trimmed). "Gold/USD" matches USD, so
// dollar-denominated commodities and crypto ride USD events by design.
bool FFCurrencyMatches(const String& symbol, const String& currency);

// Proximity weight from |event_time - now|: flat 1.0 within ±6 h, then linear
// decay reaching exactly 0 at ±48 h (so the gate and the decay share one
// boundary). Beyond ±48 h returns 0 — the event is NOT relevant at all.
double FFProximityWeight(Time ev_time, Time now);

// Composite relevance for one (instrument, event) pair: the weighted sum
// above, or exactly 0 when the event is outside the ±48 h window.
double FFRelevanceScore(const String& impact, int rank, Time ev_time, Time now);

// Ranks every stored instrument against the stored events as of 'now'.
// Per instrument the best matching in-window event wins (score desc, then
// earlier dateline, then lexicographically smaller event id — deterministic
// under ties); rows sort by score desc, then rank asc, then symbol asc.
// 'limit' <= 0 keeps everything, otherwise truncates to the top N. Empty
// catalog -> empty result (never guesses an instrument universe).
Vector<ForexRelevanceRow> FFMarketRelevance(const ForexManager& fm, Time now, int limit = 0);

#endif