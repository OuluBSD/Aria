#include "Aria.h"

NAMESPACE_UPP

static String GetFFDateString(Time t) {
	const char *months[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
	return Format("%s%d.%d", months[t.month - 1], t.day, t.year);
}

static void BypassConsent(AriaNavigator& navigator) {
	navigator.Eval(R"(
		(function() {
			const buttons = [
				'button[class*="consent"]',
				'button[id*="consent"]',
				'.fc-cta-consent',
				'.accept-all',
				'#onetrust-accept-btn-handler'
			];
			for (const s of buttons) {
				const b = document.querySelector(s);
				if (b) { try { b.click(); return true; } catch(e) {} }
			}
			return false;
		})()
	)");
}

bool ForexScraper::ScrapeAll() {
	Cout() << "ForexScraper: Loading manager...\n";
	fm.Load();
	
	bool ok = true;
	ok &= ScrapeOandaRates();
	ok &= ScrapeFFTrades();
	
	// T3 fetch efficiency: a bare /calendar?week=<anchor> navigation returns one
	// rolling 7-day payload starting at the anchor (verified live 2026-12-24:
	// ?week=dec24.2026 carried Dec 24..Dec 30 with datelines exactly 86400 s
	// apart, and FF's own prev/next links step by whole weeks). The -7..+7 day
	// window is therefore three navigations instead of fifteen: chunks anchored
	// at win_from, win_from+7 and win_from+14 always cover through win_to no
	// matter which weekday phase the run starts on.
	const int64 DAY = 24LL * 3600;
	Time now = GetUtcTime();
	Time win_from = now + (int64)(-7) * DAY;
	Time win_to = now + (int64)7 * DAY;
	for(int c = 0; c < 3; c++) {
		Time chunk_start = win_from + (int64)c * 7 * DAY;
		if(!force) {
			// Keeps the old per-day rule's spirit at chunk granularity: skip only
			// when every day of the chunk's intersection with the window already
			// holds events. Days that are legitimately empty can never prove
			// coverage, so sparse weeks still refetch — same as the old per-day
			// loop did, just in one navigation.
			bool covered = true;
			for(int64 off = 0; off < 7 * DAY; off += DAY) {
				Time d = chunk_start + off;
				if(d < win_from || d > win_to)
					continue;
				bool found = false;
				for(int i = 0; i < fm.events.GetCount(); i++) {
					if(Date(fm.events[i].time) == Date(d) && fm.events[i].source != "Investing.com") {
						found = true;
						break;
					}
				}
				if(!found) {
					covered = false;
					break;
				}
			}
			if(covered) {
				Cout() << "ForexScraper: FF Calendar week " << GetFFDateString(chunk_start) << " already in DB, skipping.\n";
				continue;
			}
		}
		ok &= ScrapeFFCalendarWeek(chunk_start);
	}
	
	ok &= ScrapeInvestingCalendar();
	
	Cout() << "ForexScraper: Storing results...\n";
	fm.Store();
	return ok;
}

// Shared extraction for both calendar views (?day= single-day and ?week= rolling
// 7-day): pulls every event of the currently loaded page out of
// window.calendarComponentStates. Returns a ValueArray of raw maps, or Null when
// the page state is missing/unrecognizable (the caller warns with the URL).
static Value FFExtractCalendarEvents(AriaNavigator& navigator) {
	return navigator.Eval(R"(
		return (function() {
			// The component key under calendarComponentStates is an implementation
			// detail of the page (historically "1"); pick whichever entry actually
			// carries the days payload instead of hardcoding it.
			const ccs = window.calendarComponentStates;
			if(!ccs) return null;
			let data = null;
			for(const k in ccs) {
				if(ccs[k] && ccs[k].days) { data = ccs[k]; break; }
			}
			if(!data) return null;
			const result = [];
			if(data.days) {
				for(const day of data.days) {
					if(day.events) {
						for(const e of day.events) {
							result.push({
								id: e.id.toString(),
								name: e.name,
								currency: e.currency,
								impact: e.impactName,
								time_str: e.timeLabel,
								actual: e.actual,
								forecast: e.forecast,
								previous: e.previous,
								revision: e.revision,
								dateline: e.dateline
							});
						}
					}
				}
			}
			return result;
		})()
	)");
}

// Stores extracted events into the manager keyed by event id (idempotent across
// re-scrapes; adjacent week chunks do not overlap either). A Null result means
// the page state was missing or unrecognizable — not a legitimately empty
// weekend day (those still yield an array). Say so loudly and let the aggregate
// scrape result reflect the miss instead of silently reporting success.
static bool FFIngestCalendarEvents(ForexManager& fm, const Value& res, const String& url) {
	if(res.Is<ValueArray>()) {
		ValueArray va = res;
		Cout() << "ForexScraper: FF Calendar extracted " << va.GetCount() << " events from " << url << "\n";
		for(int i = 0; i < va.GetCount(); i++) {
			ValueMap m = va[i];
			String id = m["id"];
			ForexEvent& e = fm.events.GetAdd(id);
			e.id = id;
			e.source = "ForexFactory";
			e.currency = m["currency"];
			e.name = m["name"];
			e.actual = m["actual"];
			e.forecast = m["forecast"];
			e.previous = m["previous"];
			String impact_raw = m["impact"];
			e.impact = FFNormalizeImpactName(impact_raw);
			e.revision = m["revision"];
			int64 dl = m["dateline"];
			e.time = Time(1970, 1, 1, 0, 0, 0) + dl;
		}
		return true;
	}
	Cerr() << "ForexScraper: WARNING - no calendar state found on " << url
	       << " (calendarComponentStates missing or unrecognized); NOT scraped.\n";
	return false;
}

bool ForexScraper::ScrapeFFCalendar(int days_offset) {
	Time t = GetUtcTime() + (int64)days_offset * 24 * 3600;
	String date_str = GetFFDateString(t);
	
	if (!force) {
		// Check if we already have events for this day
		Date target_d = t;
		bool found = false;
		for(int i = 0; i < fm.events.GetCount(); i++) {
			if (Date(fm.events[i].time) == target_d && fm.events[i].source != "Investing.com") {
				found = true;
				break;
			}
		}
		if (found) {
			Cout() << "ForexScraper: FF Calendar for " << date_str << " already in DB, skipping.\n";
			return true;
		}
	}

	String url = "https://www.forexfactory.com/calendar?day=" + date_str;
	Cout() << "ForexScraper: FF Calendar Navigating to " << url << "...\n";
	navigator.Navigate(url);
	Sleep(3000);
	BypassConsent(navigator);
	Sleep(2000);
	
	return FFIngestCalendarEvents(fm, FFExtractCalendarEvents(navigator), url);
}

bool ForexScraper::ScrapeFFCalendarWeek(Time week_start) {
	String date_str = GetFFDateString(week_start);
	String url = "https://www.forexfactory.com/calendar?week=" + date_str;
	Cout() << "ForexScraper: FF Calendar Navigating to " << url << "...\n";
	navigator.Navigate(url);
	Sleep(3000);
	BypassConsent(navigator);
	Sleep(2000);
	
	return FFIngestCalendarEvents(fm, FFExtractCalendarEvents(navigator), url);
}

bool ForexScraper::ScrapeFFTrades() {
	if (!force && fm.trades.GetCount() > 0) {
		// Check freshness (last 15 mins). NOTE: times are event times (T6), so
		// this gate reflects feed activity rather than our last scrape run.
		Time last_t = Null;
		for(int i = 0; i < fm.trades.GetCount(); i++)
			if (fm.trades[i].time > last_t) last_t = fm.trades[i].time;

		if (GetUtcTime() - last_t < 15 * 60) {
			Cout() << "ForexScraper: FF Trades recently updated, skipping.\n";
			return true;
		}
	}

	Cout() << "ForexScraper: FF Trades Navigating to https://www.forexfactory.com/trades ...\n";
	navigator.Navigate("https://www.forexfactory.com/trades");
	Sleep(3000);
	BypassConsent(navigator);

	// Counted wait replaces the old fire-and-forget scroll setInterval Eval
	// (which returned nothing — geckodriver parsed it as null) plus a blind
	// Sleep(15000): poll for the first .trades_activity__row up to ~10 s.
	bool have_rows = false;
	for(int i = 0; i < 10; i++) {
		Value c = navigator.Eval("return document.querySelectorAll('.trades_activity__row').length > 0 ? 'yes' : 'no';");
		if(String(c) == "yes") {
			have_rows = true;
			break;
		}
		Sleep(1000);
	}

	Value res = navigator.Eval(R"(
		return (function() {
			const trades = [];
			const rows = document.querySelectorAll('.trades_activity__row');
			for(const row of rows) {
				const id = row.id;
				if(!id) continue;
				const cellText = (sel) => {
					const e = row.querySelector(sel);
					return e ? e.innerText.replace(/\s+/g, ' ').trim() : '';
				};
				const info = row.querySelector('.trades_activity__info');
				let status = '', time_ago = '';
				if(info) {
					const a = info.querySelector('a');
					const nw = info.querySelector('.nowrap');
					status = a ? a.innerText.trim() : '';
					time_ago = nw ? nw.innerText.replace(/\s+/g, ' ').trim() : '';
				}
				let mtm = '';
				for(const s of row.querySelectorAll('.trades_activity__cell--return span')) {
					if(s.innerText.indexOf('%') >= 0) { mtm = s.innerText.trim(); break; }
				}
				const pipsEl = row.querySelector('.trades_activity__cell--pips span');
				trades.push({
					id: id,
					user: cellText('.usernamedisplay__username'),
					type: cellText('.trades_activity__direction'),
					status: status,
					time_ago: time_ago,
					overview: cellText('.trades_activity__overview'),
					mtm: mtm,
					pips: pipsEl ? pipsEl.innerText.trim() : ''
				});
			}
			return trades;
		})()
	)");

	if(res.Is<ValueArray>()) {
		ValueArray va = res;
		Cout() << "ForexScraper: FF Trades extracted " << va.GetCount() << " trades.\n";
		for(int i = 0; i < va.GetCount(); i++) {
			ValueMap m = va[i];
			String id = m["id"];
			ForexTrade& t = fm.trades.GetAdd(id);
			t.id = id;
			t.user = m["user"];
			t.type = m["type"];
			t.status = m["status"];
			t.mtm = m["mtm"];
			t.pips = m["pips"];

			String symbol, price_str;
			if(FFSplitTradeOverview(m["overview"], symbol, price_str)) {
				t.symbol = symbol;
				t.price = FFScanCommaPrice(price_str);
			} else {
				// Shape unexpected: keep the raw overview text so nothing is
				// lost, and leave the price unset rather than guessing.
				t.symbol = m["overview"];
				t.price = 0.0;
			}
			int ago = FFParseTimeAgoMinutes(m["time_ago"]);
			t.time = ago >= 0 ? GetUtcTime() - (int64)ago * 60 : GetUtcTime();
		}
		if(va.GetCount() == 0 && !have_rows) {
			Cerr() << "ForexScraper: WARNING - no trades rows appeared within 10 s; page anomaly suspected.\n";
			return false;
		}
		return true;
	}

	Cerr() << "ForexScraper: WARNING - trades extraction returned a non-array result; trades NOT scraped.\n";
	return false;
}

bool ForexScraper::ScrapeInvestingCalendar() {
	if (!force) {
		Date today = GetUtcTime();
		bool found = false;
		for(int i = 0; i < fm.events.GetCount(); i++) {
			if (Date(fm.events[i].time) == today && fm.events[i].source == "Investing.com") {
				found = true;
				break;
			}
		}
		if (found) {
			Cout() << "ForexScraper: Investing Calendar recently updated, skipping.\n";
			return true;
		}
	}

	Cout() << "ForexScraper: Investing Calendar Navigating to https://www.investing.com/economic-calendar ...\n";
	navigator.Navigate("https://www.investing.com/economic-calendar");
	Sleep(3000);
	BypassConsent(navigator);
	Sleep(5000);
	
	Value res = navigator.Eval(R"(
		return (function() {
			if(!window.__NEXT_DATA__ || !window.__NEXT_DATA__.props || !window.__NEXT_DATA__.props.pageProps) return null;
			const state = window.__NEXT_DATA__.props.pageProps.state;
			if(!state || !state.economicCalendarStore || !state.economicCalendarStore.calendarEventsByDate) return null;
			const store = state.economicCalendarStore;
			
			const result = [];
			for(const date in store.calendarEventsByDate) {
				const events = store.calendarEventsByDate[date];
				for(const e of events) {
					result.push({
						id: "inv_" + e.occurrenceId,
						name: e.event,
						currency: e.currency,
						impact: e.importance === "3" ? "High" : (e.importance === "2" ? "Medium" : "Low"),
						time_iso: e.time,
						actual: e.actual,
						forecast: e.forecast,
						previous: e.previous,
						source: "Investing.com"
					});
				}
			}
			return result;
		})()
	)");
	
	if(res.Is<ValueArray>()) {
		ValueArray va = res;
		Cout() << "ForexScraper: Investing extracted " << va.GetCount() << " events.\n";
		for(int i = 0; i < va.GetCount(); i++) {
			ValueMap m = va[i];
			String id = m["id"];
			ForexEvent& e = fm.events.GetAdd(id);
			e.id = id;
			e.currency = m["currency"];
			e.name = m["name"];
			e.actual = m["actual"];
			e.forecast = m["forecast"];
			e.previous = m["previous"];
			e.impact = m["impact"];
			e.source = m["source"];
			e.time = GetUtcTime(); 
		}
	}
	
	return true;
}

bool ForexScraper::ScrapeOandaRates() {
	if (!force && fm.rates.GetCount() > 0) {
		Time last_t = Null;
		for(int i = 0; i < fm.rates.GetCount(); i++)
			if (fm.rates[i].updated > last_t) last_t = fm.rates[i].updated;
		
		if (GetUtcTime() - last_t < 5 * 60) { // 5 mins for rates
			Cout() << "ForexScraper: Oanda Rates recently updated, skipping.\n";
			return true;
		}
	}

	Cout() << "ForexScraper: Oanda Rates Navigating to https://www.oanda.com/currency-converter/live-exchange-rates/#Majors%20Pairs ...\n";
	navigator.Navigate("https://www.oanda.com/currency-converter/live-exchange-rates/#Majors%20Pairs");
	Sleep(10000);
	
	Value res = navigator.Eval(R"(
		return (function() {
			const rates = [];
			const rows = document.querySelectorAll('tr, div[class*="RateRow"]');
			
			for(const row of rows) {
				const text = row.innerText || "";
				if(text.includes('/') && (text.includes('.') || text.includes(','))) {
					const cells = row.querySelectorAll('td, div[class*="Cell"]');
					if(cells.length >= 3) {
						const symbol = (cells[0].innerText || "").trim();
						const bid = (cells[1].innerText || "").trim();
						const ask = (cells[2].innerText || "").trim();
						if(symbol.includes('/') && symbol.length < 10) {
							rates.push({ symbol: symbol, bid: bid, ask: ask });
						}
					}
				}
			}
			return rates;
		})()
	)");
	
	if(res.Is<ValueArray>()) {
		ValueArray va = res;
		Cout() << "ForexScraper: Oanda extracted " << va.GetCount() << " rates.\n";
		for(int i = 0; i < va.GetCount(); i++) {
			ValueMap m = va[i];
			String sym = m["symbol"];
			ForexRate& r = fm.rates.GetAdd(sym);
			r.symbol = sym;
			String bid_str = m["bid"].ToString();
			bid_str.Replace(",", "");
			r.bid = ScanDouble(bid_str);
			String ask_str = m["ask"].ToString();
			ask_str.Replace(",", "");
			r.ask = ScanDouble(ask_str);
			r.updated = GetUtcTime();
		}
	}
	
	return true;
}


bool ForexScraper::ScrapeFFRates() {
        String current_url;
        try {
                current_url = navigator.GetCurrentURL();
        } catch(...) {}

        if (current_url.Find("forexfactory.com") < 0) {
                Cout() << "ForexScraper: FF Rates Navigating to https://www.forexfactory.com/ ...\n";
                navigator.Navigate("https://www.forexfactory.com/");
                Sleep(3000);
                BypassConsent(navigator);
                Sleep(2000);
        } else {
                Cout() << "ForexScraper: FF Rates already on forexfactory.com, refreshing...\n";
                navigator.Eval("window.location.reload()");
                Sleep(3000);
        }

        Value res = navigator.Eval(R"(
                return (function() {
                        const result = [];
                        
                        // Try component states first (modern FF)
                        if(window.marketComponentStates && window.marketComponentStates[1]) {
                                const data = window.marketComponentStates[1];
                                if(data.instruments) {
                                        for(const inst of data.instruments) {
                                                result.push({
                                                        symbol: inst.symbol,
                                                        bid: inst.bid,
                                                        ask: inst.ask,
                                                        change: inst.change
                                                });
                                        }
                                        if(result.length > 0) return result;
                                }
                        }

                        // Fallback to DOM scraping
                        const rows = document.querySelectorAll('.market__row, .market-table tr');
                        for(const row of rows) {
                                const symbolEl = row.querySelector('.market__symbol, .symbol');
                                const bidEl = row.querySelector('.market__bid, .bid');
                                const askEl = row.querySelector('.market__ask, .ask');
                                
                                if(symbolEl && bidEl && askEl) {
                                        result.push({
                                                symbol: symbolEl.innerText.trim(),
                                                bid: bidEl.innerText.trim(),
                                                ask: askEl.innerText.trim()
                                        });
                                }
                        }
                        return result;
                })()
        )");

        if(res.Is<ValueArray>()) {
                ValueArray va = res;
                Cout() << "ForexScraper: FF extracted " << va.GetCount() << " rates.\n";
                for(int i = 0; i < va.GetCount(); i++) {
                        ValueMap m = va[i];
                        String sym = m["symbol"];
                        if(sym.IsEmpty()) continue;
                        
                        ForexRate& r = fm.rates.GetAdd(sym);
                        r.symbol = sym;
                        r.bid = ScanDouble(m["bid"].ToString());
                        r.ask = ScanDouble(m["ask"].ToString());
                        r.change = ScanDouble(m["change"].ToString());
                        r.updated = GetUtcTime();
                }
                return va.GetCount() > 0;
        }

        return false;
}

// D13 broker-spread dataset: /brokers/<country>/spreads carries several
// unnamed spread tables (header row detectable by the 'EUR/USD' column) plus
// a table.broker-logs freshness table. Header grids and data rows differ in
// cell counts (group-header colspans), so the extractor locates columns by
// label within the header row and applies the per-row count delta as an
// offset; identity comes from the /brokers/profile/<slug> link in each row.
bool ForexScraper::ScrapeFFBrokerSpreads(const String& country) {
	String slug_country = TrimBoth(country);
	if(slug_country.IsEmpty()) {
		Cerr() << "ForexScraper: ScrapeFFBrokerSpreads called with empty country.\n";
		return false;
	}
	// Case-fold through the WString round trip (repo convention); FF country
	// slugs are lowercase-full-name ('finland' verified live).
	slug_country = ToLower(slug_country.ToWString()).ToString();

	String url = "https://www.forexfactory.com/brokers/" + slug_country + "/spreads";
	Cout() << "ForexScraper: FF Broker Spreads Navigating to " << url << "...\n";
	navigator.Navigate(url);
	Sleep(3000);
	BypassConsent(navigator);

	// Counted wait on the page marker table instead of another fixed sleep.
	bool ready = false;
	for(int i = 0; i < 10; i++) {
		Value c = navigator.Eval("return document.querySelector('table.broker-logs') ? 'yes' : 'no';");
		if(String(c) == "yes") {
			ready = true;
			break;
		}
		Sleep(1000);
	}
	if(!ready) {
		Cerr() << "ForexScraper: WARNING - broker-logs table did not appear within 10 s on "
		       << url << "; spreads NOT scraped.\n";
		return false;
	}

	Value res = navigator.Eval(R"(
		return (function() {
			const brokers = [];
			const tables = Array.from(document.querySelectorAll('table'));
			for(const t of tables) {
				const rows = Array.from(t.querySelectorAll('tr'));
				let hdrIdx = -1, hdrCells = null;
				for(let r = 0; r < Math.min(4, rows.length); r++) {
					const cs = Array.from(rows[r].querySelectorAll('th,td'));
					if(cs.some(c => c.innerText.trim() === 'EUR/USD')) { hdrIdx = r; hdrCells = cs; break; }
				}
				if(hdrIdx < 0) continue;
				const colOf = {};
				hdrCells.forEach((c, i) => {
					const tx = c.innerText.trim();
					if(tx && !(tx in colOf)) colOf[tx] = i;
				});
				for(let r = hdrIdx + 1; r < rows.length; r++) {
					const cells = Array.from(rows[r].querySelectorAll('td'));
					if(!cells.length) continue;
					const name = cells[0].innerText.replace(/\s+/g, ' ').trim();
					const plink = rows[r].querySelector('a[href*="/brokers/profile/"]');
					let slug = '';
					if(plink) {
						const m = (plink.getAttribute('href') || '').match(/\/brokers\/profile\/([^\/?#]+)/);
						if(m) slug = m[1];
					}
					if(!name || !slug) continue;
					const off = cells.length - hdrCells.length;
					const b = { name: name, slug: slug };
					for(const key in colOf) {
						const idx = colOf[key] + off;
						b[key] = (idx >= 0 && idx < cells.length) ? cells[idx].innerText.replace(/\s+/g, ' ').trim() : '';
					}
					brokers.push(b);
				}
			}
			const logRows = [];
			document.querySelectorAll('table.broker-logs tr').forEach(tr => {
				logRows.push(Array.from(tr.querySelectorAll('th,td')).map(c => c.innerText.replace(/\s+/g, ' ').trim()));
			});
			return { brokers: brokers, logs: logRows };
		})()
	)");

	if(!res.Is<ValueMap>()) {
		Cerr() << "ForexScraper: WARNING - spreads extraction returned unexpected shape on "
		       << url << "; spreads NOT scraped.\n";
		return false;
	}
	ValueMap top = res;
	Value brokers_v = top["brokers"];
	Value logs_v = top["logs"];
	if(!brokers_v.Is<ValueArray>()) {
		Cerr() << "ForexScraper: WARNING - spreads extraction missing broker list on "
		       << url << "; spreads NOT scraped.\n";
		return false;
	}
	ValueArray ba = brokers_v;

	int ingested = 0;
	for(int i = 0; i < ba.GetCount(); i++) {
		ValueMap m = ba[i];
		String name = m["name"];
		String slug = m["slug"];
		if(name.IsEmpty() || slug.IsEmpty())
			continue;
		// Exact page labels (verified unsliced 2026-12-24): the site really
		// does abbreviate "Max Lev" and "Demo Exp"; profile labels arrive
		// whitespace-collapsed by the extractor.
		String key = slug_country + "/" + slug;
		BrokerSpread& b = fm.brokers.GetAdd(key);
		b.country = slug_country;
		b.slug = slug;
		b.name = name;
		b.founded = m["Founded"];
		b.domestic_license = m["Domestic License"];
		b.regulators = m["Regulators"];
		b.headquarters = m["Headquarters"];
		b.website = m["Website"];
		b.ceo = m["CEO"];
		b.employed = m["#Employed"];
		b.explorers = m["#Explorers"];
		b.awards = m["Awards"];
		b.social_media = m["Social Media"];
		b.max_leverage = m["Max Lev"];
		b.platforms = m["Platforms"];
		b.min_trade = m["Min Trade"];
		b.pairs_count = m["Pairs"];
		b.markets = m["Markets"];
		b.commission = m["Commission"];
		b.account_manager = m["Account Manager"];
		b.apps = m["Apps"];
		b.fifo = m["FIFO"];
		b.deposit_options = m["Deposit Options"];
		b.min_deposit = m["Min Deposit"];
		b.base_currency = m["Base Currency"];
		b.languages = m["Languages"];
		b.contact_options = m["Contact Options"];
		b.fees = m["Fees"];
		b.demo_exp = m["Demo Exp"];

		// Typed spread values; unparseable cells simply stay absent rather
		// than poisoning the dataset (FFParseSpreadCell validates first).
		for(const String& pair : FFSpreadPairNames()) {
			String raw = m[pair];
			double pips = 0, addon = 0;
			bool hasAddon = false;
			if(FFParseSpreadCell(raw, pips, addon, hasAddon)) {
				b.spreads.GetAdd(pair) = pips;
				if(hasAddon)
					b.addons.GetAdd(pair) = addon;
			}
		}
		b.updated = GetUtcTime();
		ingested++;
	}

	Cout() << "ForexScraper: FF Broker Spreads stored " << ingested << " rows for '"
	       << slug_country << "' (" << fm.brokers.GetCount() << " total in manager).\n";
	if(logs_v.Is<ValueArray>()) {
		ValueArray la = logs_v;
		// Log rows are arrays of cell texts; row 0 is the Broker|Updated|Field|
		// action header. Live-probed 2026-12-24: data-row cell 0 is a logo-only
		// link with NO innerText, and broker identity there is only a logo
		// filename (not the profile slug), so freshness reports cells 1-2
		// (date, field) and per-broker log mapping is deliberately skipped.
		if(la.GetCount() > 1 && la[1].Is<ValueArray>()) {
			ValueArray lrow = la[1];
			String when = lrow.GetCount() > 1 ? String(lrow[1]) : "";
			String what = lrow.GetCount() > 2 ? String(lrow[2]) : "";
			String desc = (when.IsEmpty() && what.IsEmpty()) ? String("(unnamed)") : when + " [" + what + "]";
			Cout() << "ForexScraper: broker-logs freshest entry: " << desc << "\n";
		}
	}
	if(ingested == 0) {
		Cerr() << "ForexScraper: WARNING - zero broker rows extracted from " << url
		       << " (layout change or unknown country slug?).\n";
		return false;
	}
	return true;
}

END_UPP_NAMESPACE
