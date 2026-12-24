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

	void Serialize(Stream& s) {
		s % id % time % currency % impact % name % forecast % previous % actual
		  % description % source % speaker % usual_effect % ff_notes % why_traders_care
		  % revision;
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

class ForexManager {
public:
	VectorMap<String, ForexEvent> events;
	VectorMap<String, ForexTrade> trades;
	VectorMap<String, ForexRate>  rates;
	// D13 broker-spread rows keyed "<country>/<slug>"; appended last so
	// existing Serialize positions stay stable (same rule as revision/status).
	VectorMap<String, BrokerSpread> brokers;
	
	void Load() {
		// Pre-revision layouts fail to deserialize cleanly (the field list changed);
		// the data is regenerable by re-scraping, so start clean instead of
		// propagating a half-read state.
		if(!LoadFromFile(*this, ConfigFile("Forex.bin"))) {
			events.Clear();
			trades.Clear();
			rates.Clear();
			brokers.Clear();
		}
	}
	
	void Store() {
		StoreToFile(*this, ConfigFile("Forex.bin"));
	}
	
	void Serialize(Stream& s) {
		s % events % trades % rates % brokers;
	}
};

#endif