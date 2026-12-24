#ifndef _Aria_Forex_h_
#define _Aria_Forex_h_

struct ForexEvent : Moveable<ForexEvent> {
	String id;
	Time   time;
	String currency;
	String impact; // Low, Medium, High
	String name;
	String forecast;
	String previous;
	String actual;
	
	// Extended details
	String description;
	String source;
	String speaker;
	String usual_effect;
	String ff_notes;
	String why_traders_care;
	String revision; // appended last so existing Serialize positions stay stable
	// T4 additions — appended last under the same rule as revision above.
	// Sourced from calendarComponentStates event objects (probed live
	// 2026-12-24); they point at the per-event solo page that T4 polls.
	String ebase_id;            // event-series base id; solo-page slug prefix ("/calendar/<ebaseId>-<slug>")
	String solo_url;            // relative solo-page path, e.g. "/calendar/892-jn-boj-gov-ueda-speaks"
	bool   has_linked_threads;  // legacy forum flag; NOT anchor-reachable from solo pages (survey §4 round 2)
	bool   hide_solo_page;      // page hides its own solo link — such events are not pollable

	void Serialize(Stream& s) {
		s % id % time % currency % impact % name % forecast % previous % actual
		  % description % source % speaker % usual_effect % ff_notes % why_traders_care
		  % revision % ebase_id % solo_url % has_linked_threads % hide_solo_page;
	}
};

struct ForexTrade : Moveable<ForexTrade> {
	String id;
	Time   time;
	String user;
	String symbol;
	String type; // Buy/Sell
	double price;
	String lot_size;
	String stop_loss;
	String take_profit;
	// T6 additions — appended last so existing Serialize positions stay stable
	// (same rule as ForexEvent.revision):
	String status; // "Opened Long/Short", "Closed Long/Short", "Scaled In/Out"
	String mtm;    // mark-to-market percent, raw ("0.0%", "-0.3%")
	String pips;   // result column, raw ("na" or a number)

	void Serialize(Stream& s) {
		s % id % time % user % symbol % type % price % lot_size % stop_loss % take_profit
		  % status % mtm % pips;
	}
};

struct ForexRate : Moveable<ForexRate> {
	String symbol;
	double bid;
	double ask;
	double change;
	Time   updated;

	void Serialize(Stream& s) {
		s % symbol % bid % ask % change % updated;
	}
};

// One instrument row from FF /market's Vuex catalog (T7): mds-core state's
// instrumentList (~95 entries, probed live 2026-12-24) with id/name/title/
// class/rank. Keyed by name ("EUR/USD", "Gold/USD", "BTC/USD") in
// ForexManager.instruments; rank is FF's own site-wide popularity ordering.
// Moveable lineage REQUIRED (VectorMap relocation static_assert family, see
// ForexSoloNews below). Fields not needed for ranking (ids, decimals, holiday
// timestamps) are deliberately NOT persisted.
struct ForexInstrument : Moveable<ForexInstrument> {
	String title;  // human-readable pair name ("US Dollar / Mexican Peso")
	String klass;  // instrument_class_name: Forex / Crypto / Metal / Energy / …
	int    rank;   // FF market rank (1-based); 0 when absent or junk
	Time   ts;     // fetch instant (UTC)

	void Serialize(Stream& s) {
		s % title % klass % rank % ts;
	}
};

// One broker row from /brokers/<country>/spreads (D13 dataset). Profile
// fields keep the page's raw trimmed text — consumers parse details as their
// need dictates; only the spread values are typed (FFSpreadsParse helpers).
struct BrokerSpread : Moveable<BrokerSpread> {
	String country;            // country slug this row was scraped from
	String slug;               // identity from /brokers/profile/<slug> links
	String name;               // display name
	
	// Profile fields (raw page text, whitespace-collapsed):
	String founded, domestic_license, regulators, headquarters, website, ceo;
	String employed, explorers, awards, social_media;
	String max_leverage, platforms, min_trade, pairs_count, markets;
	String commission, account_manager, apps, fifo;
	String deposit_options, min_deposit, base_currency, languages;
	String contact_options, fees, demo_exp;
	
	// Live spreads for the fixed pair set (order per FFSpreadPairNames()):
	VectorMap<String, double> spreads; // pair -> pip value (Gold/USD is $-denominated)
	VectorMap<String, double> addons;  // pair -> commission add-on $ (present iff offered)
	Time updated;                      // scrape instant (UTC)
	
	void Serialize(Stream& s) {
		s % country % slug % name % founded % domestic_license % regulators % headquarters
		  % website % ceo % employed % explorers % awards % social_media % max_leverage
		  % platforms % min_trade % pairs_count % markets % commission % account_manager
		  % apps % fifo % deposit_options % min_deposit % base_currency % languages
		  % contact_options % fees % demo_exp % spreads % addons % updated;
	}
};

// One rendered News row from a solo page's .news-block__item list. The row
// text carries pipe-separated tail segments ("Title From src | Dec 21, 2026 |
// 51 comm…"); FFParseNewsRow splits them, the href yields news_id/slug via
// FFParseNewsUrl. Raw segments are kept so no information is lost when a
// layout surprise defeats the parse.
// Moveable lineage is REQUIRED here, not stylistic: this fork's container
// relocation path carries static_assert(is_upp_guest<T>) (Topt.h), so any
// struct stored in a growing Vector must derive Moveable<> or fail to
// compile (CI-caught run 51633230982 on the first plain-struct attempt).
// Elements are built IN PLACE via Vector::Add() no-arg + field fills —
// copy paths stay deleted like every other Moveable sibling.
struct ForexSoloNews : Moveable<ForexSoloNews> {
	String title_source; // first segment: headline (+ "From <source>" suffix)
	String date_text;    // second segment raw ("Dec 21, 2026", "25 hr ago")
	int    comments;     // parsed count from third segment; -1 when absent/garbage
	String url;          // raw href ("/news/<id>-<slug>" or absolute)
	void Serialize(Stream& s) {
		s % title_source % date_text % comments % url;
	}
};

// T4 solo-detail snapshot for one event (/calendar/<ebaseId>-<slug>), keyed by
// event id in ForexManager.solos. Fields mirror calendarSoloState.latest plus
// the DOM-collected News / Specs / Related Events sections (survey §4 spec).
// A poll pass overwrites the entry and reports deltas against it; only the
// freshest snapshot per event is persisted.
struct ForexSoloSnapshot : Moveable<ForexSoloSnapshot> {
	String event_id;      // calendarSoloState.latest.id (falls back to requested key)
	String ebase_id;
	Time   dateline;      // latest.dateline epoch seconds -> UTC Time
	String impact;        // normalized (FFNormalizeImpactName)
	String time_label;    // page's own rendering, e.g. "Today 13:30"
	String actual, forecast, previous, revision;
	String releaser, checker;
	bool   has_linked_threads;
	bool   has_notice;
	String notice;
	String description;   // top-level calendarSoloState fields
	bool   is_data_release;
	Time   ts;            // capture instant (UTC)
	// Upcoming occurrence (next in the series); Null-ish times stay Null.
	Time upcoming_time;
	String upcoming_label;

	Vector<ForexSoloNews>       news;      // parsed rows, page order (raw text reconstructable: join fields with " | ")
	VectorMap<String, String>   specs;     // label -> value (FFSplitSpecRow of profile rows)
	Vector<String>              related_hrefs; // raw a[href*="#detail="] hrefs, deduped, page order

	void Serialize(Stream& s) {
		s % event_id % ebase_id % dateline % impact % time_label
		  % actual % forecast % previous % revision % releaser % checker
		  % has_linked_threads % has_notice % notice % description % is_data_release % ts
		  % upcoming_time % upcoming_label % news % specs % related_hrefs;
	}
};

class ForexManager {
public:
	VectorMap<String, ForexEvent> events;
	VectorMap<String, ForexTrade> trades;
	VectorMap<String, ForexRate>  rates;
	// D13 broker-spread rows keyed "<country>/<slug>"; appended last so
	// existing Serialize positions stay stable (same rule as revision/status).
	VectorMap<String, BrokerSpread> brokers;
	// T4 solo-detail snapshots keyed by event id; appended last under the same rule.
	VectorMap<String, ForexSoloSnapshot> solos;
	// T7 instrument catalog from FF /market keyed by symbol ("EUR/USD");
	// appended last under the same rule. Pre-T7 layouts fail LoadFromFile and
	// fall into the clean-start path below (catalog regenerates by scraping).
	VectorMap<String, ForexInstrument> instruments;

	void Load() {
		// Pre-revision layouts fail to deserialize cleanly (the field list changed);
		// the data is regenerable by re-scraping, so start clean instead of
		// propagating a half-read state.
		if(!LoadFromFile(*this, ConfigFile("Forex.bin"))) {
			events.Clear();
			trades.Clear();
			rates.Clear();
			brokers.Clear();
			solos.Clear();
			instruments.Clear();
		}
	}

	void Store() {
		StoreToFile(*this, ConfigFile("Forex.bin"));
	}

	void Serialize(Stream& s) {
		s % events % trades % rates % brokers % solos % instruments;
	}
};

#endif