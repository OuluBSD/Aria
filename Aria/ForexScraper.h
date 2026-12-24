#ifndef _Aria_ForexScraper_h_
#define _Aria_ForexScraper_h_

#include "Aria.h"

class ForexScraper {
	AriaNavigator& navigator;
	SiteManager& sm;
	ForexManager fm;
	bool force = false;

public:
	ForexScraper(AriaNavigator& nav, SiteManager& sm) : navigator(nav), sm(sm) {}

	void SetForce(bool b = true) { force = b; }

	bool ScrapeAll();
	
	// ForexFactory
	bool ScrapeFFCalendar(int days_offset = 0); // 0 = today, -7 to +7 (single-day ?day= view)
	bool ScrapeFFCalendarWeek(Time week_start); // rolling 7-day ?week= view anchored at week_start
	bool BackfillFFCalendar(const Time& from, const Time& to, bool dry_run); // T9: historical ?week= walk, sidecar-resumable
	bool ScrapeFFTrades();
        bool ScrapeFFRates();
	bool ScrapeFFBrokerSpreads(const String& country); // D13: /brokers/<country>/spreads dataset
	bool ScrapeFFSoloDetail(const String& event_key);  // T4: one solo page -> fm.solos[event_key]
	bool ScrapeFFMarketInstruments();                  // T7: /market Vuex catalog -> fm.instruments

	// T4 high-impact detail polling. Polls every candidate (High impact, not
	// hidden, solo page present) whose dateline lies in [now - tol_after,
	// now + ahead_min] at cadence_sec intervals until the window closes,
	// overwriting fm.solos[event_id] each pass and printing deltas. Returns
	// the number of capture passes completed across all candidates.
	int  PollSoloDetails(int ahead_min, int tol_after_min = 60, int cadence_sec = 3);

	// Investing.com
	bool ScrapeInvestingCalendar();
	
	// Oanda
	bool ScrapeOandaRates();
	
	const ForexManager& GetManager() const { return fm; }
	ForexManager& GetManager() { return fm; }
	
	void Load() { fm.Load(); }
	void Store() { fm.Store(); }
};

#endif
