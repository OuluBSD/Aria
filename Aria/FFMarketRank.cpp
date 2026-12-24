#include "Aria.h"

NAMESPACE_UPP

// ASCII-only upper-case in place: currency tokens and impact names are pure
// ASCII, and a character-wise loop sidesteps both locale surprises and this
// fork's WString case-conversion round trips (see repo history).
static String FFAsciiUpper(String s) {
	for(int i = 0; i < s.GetCount(); i++)
		if(s[i] >= 'a' && s[i] <= 'z')
			s[i] = char(s[i] - ('a' - 'A'));
	return s;
}

double FFImpactWeight(const String& impact) {
	String u = FFAsciiUpper(TrimBoth(impact));
	if(u == "HIGH")
		return 1.0;
	if(u == "MEDIUM")
		return 0.5;
	if(u == "LOW")
		return 0.25;
	return 0.1; // empty / unknown ("holiday", …): still ranks, just low
}

double FFRankWeight(int rank) {
	if(rank < 1)
		return 0;
	return 1.0 / rank;
}

bool FFCurrencyMatches(const String& symbol, const String& currency) {
	String cur = FFAsciiUpper(TrimBoth(currency));
	if(cur.IsEmpty())
		return false;
	String sym = FFAsciiUpper(symbol);
	int pos = 0;
	for(;;) {
		int slash = sym.Find("/", pos);
		String token = TrimBoth(slash < 0 ? sym.Mid(pos) : sym.Mid(pos, slash - pos));
		if(token == cur)
			return true;
		if(slash < 0)
			break;
		pos = slash + 1;
	}
	return false;
}

double FFProximityWeight(Time ev_time, Time now) {
	int64 delta = ev_time - now; // fork: operator-(Time, Time) -> int64 seconds
	if(delta < 0)
		delta = -delta;
	double hours = (double)delta / 3600.0;
	if(hours <= 6.0)
		return 1.0;
	if(hours >= 48.0)
		return 0.0;
	return (48.0 - hours) / 42.0;
}

double FFRelevanceScore(const String& impact, int rank, Time ev_time, Time now) {
	double prox = FFProximityWeight(ev_time, now);
	if(prox <= 0.0)
		return 0.0; // outside the ±48 h window: not relevant at all
	return 0.4 * FFImpactWeight(impact) + 0.3 * FFRankWeight(rank) + 0.3 * prox;
}

// True when event a should outrank event b at EQUAL composite score: earlier
// dateline first, then lexicographically smaller id. Keeps FFMarketRelevance
// deterministic no matter how VectorMap iteration order shifts between runs.
// Only Time ==/< are used: this fork declares exactly those two (no !=, >).
static bool FFEventBetter(const ForexEvent& a, const ForexEvent& b) {
	if(a.time == b.time)
		return a.id < b.id;
	return a.time < b.time;
}

Vector<ForexRelevanceRow> FFMarketRelevance(const ForexManager& fm, Time now, int limit) {
	Vector<ForexRelevanceRow> rows;
	if(fm.instruments.IsEmpty())
		return rows;

	for(int ii = 0; ii < fm.instruments.GetCount(); ii++) {
		const String& sym = fm.instruments.GetKey(ii);
		const ForexInstrument& inst = fm.instruments[ii];

		int    win_ei   = -1; // index of the winning event within fm.events
		double best     = 0.0; // strictly-positive scores only
		int    in_window = 0;  // currency-matching events inside the window

		for(int ei = 0; ei < fm.events.GetCount(); ei++) {
			const ForexEvent& e = fm.events[ei];
			if(!FFCurrencyMatches(sym, e.currency))
				continue;
			double sc = FFRelevanceScore(e.impact, inst.rank, e.time, now);
			if(sc <= 0.0)
				continue;
			in_window++;
			if(win_ei < 0 || sc > best ||
			   (sc == best && FFEventBetter(e, fm.events[win_ei]))) {
				best   = sc;
				win_ei = ei;
			}
		}

		if(win_ei >= 0) {
			// Elements are built IN PLACE via Add() — fork containers are
			// move-only with no exported Move() helper (CI-caught family).
			ForexRelevanceRow& r = rows.Add();
			const ForexEvent& w = fm.events[win_ei];
			r.symbol     = sym;
			r.klass      = inst.klass;
			r.rank       = inst.rank;
			r.score      = best;
			r.in_window  = in_window;
			r.event_id   = w.id;
			r.event_name = w.name;
			r.impact     = w.impact;
			r.event_time = w.time;
		}
	}

	// Selection into output order WITHOUT moving rows (struct copy paths stay
	// deleted like every Moveable sibling): sort instrument-map INDICES with
	// a plain comparator on row fields, then rebuild field-by-field. Score
	// desc, rank asc, symbol asc — total order because symbol keys are unique.
	int n = rows.GetCount();
	Vector<int> order(n);
	for(int i = 0; i < n; i++)
		order[i] = i;
	for(int i = 1; i < n; i++) {
		int key = order[i];
		int j = i - 1;
		while(j >= 0 &&
		      (rows[order[j]].score < rows[key].score ||
		       (rows[order[j]].score == rows[key].score &&
		        (rows[key].rank < rows[order[j]].rank ||
		         (rows[order[j]].rank == rows[key].rank &&
		          rows[key].symbol < rows[order[j]].symbol))))) {
			order[j + 1] = order[j];
			j--;
		}
		order[j + 1] = key;
	}

	Vector<ForexRelevanceRow> out;
	for(int k = 0; k < order.GetCount(); k++) {
		if(limit > 0 && out.GetCount() >= limit)
			break;
		const ForexRelevanceRow& src = rows[order[k]];
		ForexRelevanceRow& r = out.Add();
		r.symbol     = src.symbol;
		r.klass      = src.klass;
		r.rank       = src.rank;
		r.score      = src.score;
		r.in_window  = src.in_window;
		r.event_id   = src.event_id;
		r.event_name = src.event_name;
		r.impact     = src.impact;
		r.event_time = src.event_time;
	}
	return out;
}

END_UPP_NAMESPACE