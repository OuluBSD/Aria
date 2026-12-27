#include "Aria.h"

NAMESPACE_UPP

// Delegates to the shared T9 anchor helper so URL building and backfill
// planning can never drift apart (single source of truth in FFBackfill.cpp).
static String GetFFDateString(Time t) {
	return FFWeekAnchor(t);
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

	// T7 instrument catalog: FF ranks drift slowly, so refresh only when the
	// catalog is missing entirely or an explicit --force asks for it — keeps
	// routine aggregate scrapes at one extra navigation at most.
	if(force || fm.instruments.IsEmpty())
		ok &= ScrapeFFMarketInstruments();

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
								dateline: e.dateline,
								// T4 solo-page pointers. Booleans ship as 0/1
								// ints so the C++ side reads plain INT values
								// (never String() on a bool Value — fork trap).
								ebaseId: e.ebaseId != null ? e.ebaseId.toString() : '',
								soloUrl: e.soloUrl || '',
								hasLinkedThreads: e.hasLinkedThreads ? 1 : 0,
								hideSoloPage: e.hideSoloPage ? 1 : 0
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
			// T4 solo-page pointers (extractor ships the flags as 0/1 ints).
			e.ebase_id = m["ebaseId"];
			e.solo_url = m["soloUrl"];
			e.has_linked_threads = ((int)m["hasLinkedThreads"]) != 0;
			e.hide_solo_page = ((int)m["hideSoloPage"]) != 0;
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

// T9 historical backfill. Walks ?week= windows in exact 7-day steps from
// 'from' through 'to' — recon-proven era-invariant rolling-window semantics
// (tmp/t9-backfill-worklog.md: jan5.2008 through jan5.2020 all return the
// seven day-buckets starting at the anchor). Resumability lives in a SIDECAR
// file rather than a new Serialize field: appending one would trip the
// clean-start Load path and wipe every stored bin (T4/T7 precedent showed how
// costly that is). Watermark = ISO date of the last CONSECUTIVELY completed
// window start; a failed window pins it so the next run refetches from the
// gap — already-good windows then refetch too, which is harmless (idempotent
// GetAdd-by-id ingest) and keeps correctness ahead of speed. The sidecar line
// is "<originISO> <watermarkISO>" (parser: FFParseBackfillState): the mark
// only applies to runs sharing this range's tiling origin.
bool ForexScraper::BackfillFFCalendar(const Time& from, const Time& to, bool dry_run) {
	Vector<String> anchors;
	int planned = FFBackfillPlan(from, to, anchors);
	if(planned == 0) {
		Cerr() << "ForexScraper: backfill range is empty (from after to?) — nothing to do.\n";
		return false;
	}
	Cout() << "ForexScraper: backfill plan = " << planned << " week window(s), "
	       << anchors[0] << " .. " << anchors[planned - 1] << "\n";
	if(dry_run) {
		for(int i = 0; i < planned; i++)
			Cout() << "  window " << (i + 1) << "/" << planned << "  ?week=" << anchors[i] << "\n";
		return true;
	}

	// Origin-scoped watermark: the sidecar records "<originISO> <watermarkISO>".
	// A watermark from a DIFFERENT tiling origin must never skip this run's
	// windows — extending history backwards (e.g. 2007-anchored after a
	// 2010-anchored run reached the present) would otherwise be silently
	// skipped as "chronologically below" the old mark. Malformed/legacy state
	// parses as absent -> safe full refetch.
	String state_origin, watermark;
	bool have_state = FFParseBackfillState(TrimBoth(LoadFile(ConfigFile("Backfill.state"))),
	                                       state_origin, watermark);
	const String origin_iso = FFISODate(from);
	if(have_state && state_origin != origin_iso) {
		Cout() << "ForexScraper: existing backfill state belongs to range origin "
		       << state_origin << ", this run starts " << origin_iso
		       << "; watermark ignored (full refetch of this range).\n";
		have_state = false;
	}
	if(!have_state)
		watermark.Clear();
	static const int64 DAY = 24LL * 3600;
	int done = 0, skipped = 0, failed = 0;
	bool streak = true; // consecutive-success run intact -> watermark may advance
	// Session-level recovery for transport failures (browser crash, dead or
	// expired session, connection reset): reattach to the stored session, or
	// start a fresh one honoring IsHeadlessMode() exactly like main.cpp's EnsureSession does.
	// Without this, ONE crashed browser kills the whole multi-hour run: the
	// bool channel only covers page-level failures, while a WebDriver
	// transport exception flies straight through the loop and takes the CLI
	// down. Observed live 2026-12-26 (patched headless Firefox died
	// mid-scrape during a Cloudflare challenge; exit code 3, run lost).
	auto recover_session = [&]() {
		try {
			if(!navigator.ConnectToSession("firefox"))
				navigator.StartSession("firefox", IsHeadlessMode(), true, GetAutomationProfilePath());
		}
		catch(...) {} // recovery is best-effort; the window still counts as failed
	};
	for(int i = 0; i < planned; i++) {
		Time win_start = from + (int64)i * 7 * DAY;
		String iso = FFISODate(win_start);
		if(!watermark.IsEmpty() && iso <= watermark) {
			skipped++; // ISO strings compare lexicographically = chronologically
			continue;
		}
		bool ok = false;
		try {
			ok = ScrapeFFCalendarWeek(win_start);
			if(!ok) {
				Sleep(5000);
				ok = ScrapeFFCalendarWeek(win_start); // one retry, then pin the watermark
			}
		}
		catch(const std::exception& e) {
			Cerr() << "ForexScraper: WARNING - backfill window " << anchors[i]
			       << " threw: " << String(e.what()) << "; recovering session.\n";
			recover_session();
		}
		catch(...) {
			Cerr() << "ForexScraper: WARNING - backfill window " << anchors[i]
			       << " threw a non-standard exception; recovering session.\n";
			recover_session();
		}
		if(ok) {
			done++;
			if(streak)
				watermark = iso;
			if(done % 25 == 0)
				fm.Store(); // bounded crash-loss checkpoint
		}
		else {
			failed++;
			streak = false;
			Cerr() << "ForexScraper: WARNING - backfill window " << anchors[i]
			       << " failed twice; watermark pinned, resume will refetch from here.\n";
		}
	}
	String state_out = origin_iso;
	state_out << " " << watermark; // empty watermark -> unparseable next run -> refetch (safe)
	SaveFile(ConfigFile("Backfill.state"), state_out);
	fm.Store();
	Cout() << "ForexScraper: backfill finished — done=" << done << " skipped=" << skipped
	       << " failed=" << failed << "; watermark=" << (watermark.IsEmpty() ? "(none)" : watermark)
	       << "; total events=" << fm.events.GetCount() << "\n";
	return failed == 0;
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

// T8-hardened Oanda rates scrape. The old version was a silence machine:
// innerText extraction truncated segmented prices ("1.07 06 2" -> 1.07),
// a fixed 10 s sleep gated readiness, and ANY failure shape still returned
// true. Full defect list and the live-probed page contract (12 tables x 3-td
// rows, 132 instruments, textContent-clean numbers, rejected labs-api
// alternative) live in tmp/t8-oanda-worklog.md. Ingest is now atomic: nothing
// is written unless every row passes OandaParseRate validation and the pass
// clears an acceptance threshold; a successful pass REPLACES the rate map
// (snapshot semantics — vanished symbols die instead of accumulating).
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

	const String url = "https://www.oanda.com/currency-converter/live-exchange-rates/#Majors%20Pairs";
	Cout() << "ForexScraper: Oanda Rates Navigating to " << url << "...\n";
	navigator.Navigate(url);
	BypassConsent(navigator); // Oanda runs OneTrust (cdn.cookielaw.org seen in probes)

	// Counted wait on the real readiness marker — a table whose second row
	// already carries >=3 cells — instead of the old fixed Sleep(10000).
	bool ready = false;
	for(int i = 0; i < 15; i++) {
		Value c = navigator.Eval("var ok = 'no'; var ts = document.querySelectorAll('table');"
		                         "for(var k = 0; k < ts.length; k++){"
		                         "var rs = ts[k].querySelectorAll('tr');"
		                         "if(rs.length > 1){ var cs = rs[1].querySelectorAll('td');"
		                         "if(cs.length >= 3){ ok = 'yes'; break; } } } return ok;");
		if(String(c) == "yes") {
			ready = true;
			break;
		}
		Sleep(1000);
	}
	if(!ready) {
		Cerr() << "ForexScraper: WARNING - no populated rate table within 15 s on Oanda;"
		       << " rates NOT scraped (layout change or block page?).\n";
		return false;
	}

	// Extraction ships RAW textContent strings; validation is entirely C++-side.
	// textContent NEVER innerText: price cells render as three stacked styled
	// divs and innerText's layout spaces truncate naive scans to wrong values.
	Value res = navigator.Eval(R"(
		return (function() {
			const rates = [];
			const tables = document.querySelectorAll('table');
			for(const t of tables) {
				const rs = t.querySelectorAll('tr');
				for(let j = 1; j < rs.length; j++) {   // row 0 is the 'Bid Ask' header
					const tds = rs[j].querySelectorAll('td');
					if(tds.length < 3) continue;
					rates.push({
						symbol: tds[0].textContent.replace(/\s+/g, ''),
						bid:    tds[1].textContent.replace(/[\s,]/g, ''),
						ask:    tds[2].textContent.replace(/[\s,]/g, '')
					});
				}
			}
			return rates;
		})()
	)");

	if(!res.Is<ValueArray>()) {
		Cerr() << "ForexScraper: WARNING - Oanda extraction returned unexpected shape;"
		       << " rates NOT scraped.\n";
		return false;
	}
	ValueArray va = res;

	// Phase 1 — validate everything into parallel buffers; the stored map is
	// untouched until the whole pass proves itself (atomic-ish snapshot swap).
	Vector<String> ok_syms;
	Vector<double> ok_bids, ok_asks;
	int rejected = 0;
	for(int i = 0; i < va.GetCount(); i++) {
		ValueMap m = va[i];
		String s_sym = m["symbol"];
		String s_bid = m["bid"];
		String s_ask = m["ask"];
		String sym;
		double b = 0, a = 0;
		if(OandaParseRate(s_sym, s_bid, s_ask, sym, b, a)) {
			ok_syms.Add() = sym;
			ok_bids.Add() = b;
			ok_asks.Add() = a;
		}
		else {
			rejected++;
		}
	}

	// Acceptance threshold: the probed page yields 132 rows; anything under 10
	// valid means the layout moved or a wall page answered — keep the previous
	// dataset and say so loudly instead of reporting fake success.
	const int MIN_VALID_RATES = 10;
	if(ok_syms.GetCount() < MIN_VALID_RATES) {
		Cerr() << "ForexScraper: WARNING - only " << ok_syms.GetCount() << " valid Oanda rate rows"
		       << " (< " << MIN_VALID_RATES << "; " << rejected << " rejected);"
		       << " rates NOT scraped, previous data kept.\n";
		return false;
	}

	// Layout-change detection: compare against the previously stored count and
	// warn (but proceed) when the yield drifts by more than 2x either way.
	int prev_count = fm.rates.GetCount();
	if(prev_count > 0 && (ok_syms.GetCount() < prev_count / 2 || ok_syms.GetCount() > prev_count * 2))
		Cerr() << "ForexScraper: WARNING - Oanda rate count drifted " << prev_count << " -> "
		       << ok_syms.GetCount() << "; possible page structure change.\n";

	// Phase 2 — commit: replace the snapshot wholesale.
	fm.rates.Clear();
	Time now = GetUtcTime();
	for(int i = 0; i < ok_syms.GetCount(); i++) {
		ForexRate& r = fm.rates.GetAdd(ok_syms[i]);
		r.symbol = ok_syms[i];
		r.bid = ok_bids[i];
		r.ask = ok_asks[i];
		r.updated = now;
	}
	Cout() << "ForexScraper: Oanda extracted " << ok_syms.GetCount() << " rates ("
	       << rejected << " row(s) rejected by validation).\n";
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

// T4 solo-event detail capture (/calendar/<ebaseId>-<slug>). Reads
// window.calendarSoloState.latest/upcoming plus the DOM News / Specs / Related
// Events sections (survey §4 probe rounds 1-2 ground truth) and stores the
// result as fm.solos[<event id>], overwriting any prior snapshot and printing
// deltas against it. event_key is either a key of fm.events (solo_url looked
// up there) or a full https URL for ad-hoc probing.
bool ForexScraper::ScrapeFFSoloDetail(const String& event_key) {
	String key_in = TrimBoth(event_key);
	if(key_in.IsEmpty()) {
		Cerr() << "ForexScraper: ScrapeFFSoloDetail called with empty event key.\n";
		return false;
	}

	String url;
	const ForexEvent *ce = fm.events.FindPtr(key_in);
	if(ce) {
		if(ce->solo_url.IsEmpty()) {
			Cerr() << "ForexScraper: event '" << key_in << "' has no solo page (hide_solo_page"
			       << (ce->hide_solo_page ? " set" : " unset") << "); NOT scraped.\n";
			return false;
		}
		url = "https://www.forexfactory.com" + ce->solo_url;
	}
	else if(key_in.Find("http") == 0) {
		url = key_in;
	}
	else {
		Cerr() << "ForexScraper: '" << key_in << "' is neither a known event key nor an http URL.\n";
		return false;
	}

	Cout() << "ForexScraper: FF Solo Detail Navigating to " << url << "...\n";
	navigator.Navigate(url);
	Sleep(3000);
	BypassConsent(navigator);

	// Counted wait on the state object instead of another fixed sleep — the
	// solo page streams its news block in over subsequent seconds, but the
	// state itself is the readiness marker.
	bool ready = false;
	for(int i = 0; i < 10; i++) {
		Value c = navigator.Eval("return window.calendarSoloState ? 'yes' : 'no';");
		if(String(c) == "yes") {
			ready = true;
			break;
		}
		Sleep(1000);
	}
	if(!ready) {
		Cerr() << "ForexScraper: WARNING - calendarSoloState did not appear within 10 s on "
		       << url << "; solo detail NOT scraped.\n";
		return false;
	}

	Value res = navigator.Eval(R"(
		return (function() {
			const st = window.calendarSoloState;
			if(!st) return null;
			const str = v => (v == null) ? '' : String(v);
			const num = v => (typeof v === 'number' && isFinite(v)) ? Math.round(v) : 0;
			const pickE = e => {
				if(!e) return null;
				return {
					id: str(e.id), ebaseId: str(e.ebaseId), dateline: num(e.dateline),
					impactName: str(e.impactName), timeLabel: str(e.timeLabel),
					actual: str(e.actual), forecast: str(e.forecast), previous: str(e.previous),
					revision: str(e.revision), releaser: str(e.releaser), checker: str(e.checker),
					hasLinkedThreads: e.hasLinkedThreads ? 1 : 0,
					hasNotice: e.hasNotice ? 1 : 0,
					notice: str(e.notice)
				};
			};
			// News rows: whitespace-collapsed row text + the primary /news/ href.
			// Base class selector covers both plain and --stories variants.
			const news = [];
			document.querySelectorAll('.news-block__item').forEach(it => {
				const tx = it.innerText.replace(/\s+/g, ' ').trim();
				if(!tx) return;
				let href = '';
				const a = it.querySelector('a[href*="/news/"]');
				if(a) href = a.getAttribute('href') || '';
				news.push({text: tx, href: href});
			});
			// Specs: .broker-profile__row entries that follow the 'Specs'
			// category divider in document order, cut off at the next divider.
			const divs = Array.from(document.querySelectorAll('.category-divider'));
			let specsDiv = null;
			for(const d of divs) {
				if((d.innerText || '').replace(/\s+/g, ' ').trim() === 'Specs') { specsDiv = d; break; }
			}
			const specs = [];
			if(specsDiv) {
				document.querySelectorAll('.broker-profile__row').forEach(r => {
					if(!(specsDiv.compareDocumentPosition(r) & Node.DOCUMENT_POSITION_FOLLOWING)) return;
					for(const d2 of divs) {
						if(d2 === specsDiv) continue;
						if((specsDiv.compareDocumentPosition(d2) & Node.DOCUMENT_POSITION_FOLLOWING) &&
						   (d2.compareDocumentPosition(r) & Node.DOCUMENT_POSITION_FOLLOWING))
							return; // another divider lies between -> outside the Specs section
					}
					specs.push({text: r.innerText.replace(/\s+/g, ' ').trim()});
				});
			}
			// Related Events: every #detail= anchor on the page, deduped, page
			// order (they also appear inside the news list; both are kept).
			const related = [];
			const seenRel = {};
			document.querySelectorAll('a[href*="#detail="]').forEach(a => {
				const h = a.getAttribute('href') || '';
				if(h && !(h in seenRel)) { seenRel[h] = 1; related.push(h); }
			});
			return {
				isDataRelease: st.isDataRelease ? 1 : 0,
				description: str(st.description),
				care: str(st.care),
				notice: str(st.notice),
				latest: pickE(st.latest),
				upcoming: pickE(st.upcoming),
				news: news,
				specs: specs,
				related: related
			};
		})()
	)");

	if(!res.Is<ValueMap>()) {
		Cerr() << "ForexScraper: WARNING - solo extraction returned unexpected shape on "
		       << url << "; solo detail NOT scraped.\n";
		return false;
	}
	ValueMap top = res;
	bool have_latest = top["latest"].Is<ValueMap>();
	bool have_upcoming = top["upcoming"].Is<ValueMap>();
	if(!have_latest && !have_upcoming) {
		Cerr() << "ForexScraper: WARNING - calendarSoloState present but carries neither latest nor upcoming on "
		       << url << "; solo detail NOT scraped.\n";
		return false;
	}

	// The primary occurrence drives the typed fields; 'latest' wins when both
	// exist (that is the occurrence this page is about). Selected as a plain
	// Value first, then converted by assignment — the proven repo pattern —
	// because this fork's container types are move-only.
	Value Pv = have_latest ? top["latest"] : top["upcoming"];
	ValueMap P = Pv;

	String store_key = P["id"];
	if(store_key.IsEmpty())
		store_key = key_in;

	// Fork rule (BrokerSpread precedent): move-only container values live in
	// the map only via GetAdd + IN-PLACE field fills — this fork exports no
	// Move() helper and deletes container copy/move paths that would let a
	// local snapshot be transferred wholesale. Baseline deltas are read off
	// dst BEFORE it is mutated; poll passes rely on these to spot the release
	// landing between captures.
	ForexSoloSnapshot& dst = fm.solos.GetAdd(store_key);
	String old_actual = dst.actual;
	String old_revision = dst.revision;
	int old_news_count = dst.news.GetCount();
	Vector<String> old_spec_keys;
	for(int i = 0; i < dst.specs.GetCount(); i++)
		old_spec_keys.Add(dst.specs.GetKey(i));

	dst.event_id   = P["id"];
	dst.ebase_id   = P["ebaseId"];
	int64 dl = P["dateline"];
	dst.dateline   = Time(1970, 1, 1, 0, 0, 0) + dl;
	dst.impact     = FFNormalizeImpactName(P["impactName"]);
	dst.time_label = P["timeLabel"];
	dst.actual     = P["actual"];
	dst.forecast   = P["forecast"];
	dst.previous   = P["previous"];
	dst.revision   = P["revision"];
	dst.releaser   = P["releaser"];
	dst.checker    = P["checker"];
	dst.has_linked_threads = ((int)P["hasLinkedThreads"]) != 0;
	dst.has_notice         = ((int)P["hasNotice"]) != 0;
	dst.notice     = P["notice"];
	dst.description = top["description"];
	dst.is_data_release = ((int)top["isDataRelease"]) != 0;
	dst.ts = GetUtcTime();
	if(have_upcoming) {
		ValueMap U = top["upcoming"];
		int64 udl = U["dateline"];
		dst.upcoming_time = Time(1970, 1, 1, 0, 0, 0) + udl;
		dst.upcoming_label = U["timeLabel"];
	}
	else {
		dst.upcoming_time = Null;
		dst.upcoming_label = "";
	}

	dst.news.Clear();
	if(top["news"].Is<ValueArray>()) {
		ValueArray na = top["news"];
		for(int i = 0; i < na.GetCount(); i++) {
			ValueMap m = na[i];
			// In-place fill via the no-arg Add(): ForexSoloNews is Moveable
			// (fork relocation requires it), so copy-based pushes are out.
			ForexSoloNews& n = dst.news.Add();
			FFParseNewsRow(m["text"], n.title_source, n.date_text, n.comments);
			n.url = m["href"];
		}
	}
	dst.specs.Clear();
	if(top["specs"].Is<ValueArray>()) {
		ValueArray sa = top["specs"];
		for(int i = 0; i < sa.GetCount(); i++) {
			Value sv = sa[i];             // named Value first — repo pattern avoids temp chains
			String label, value;
			if(FFSplitSpecRow(sv["text"], label, value))
				dst.specs.GetAdd(label) = value; // GetAdd fill: proven move-safe map pattern
		}
	}
	dst.related_hrefs.Clear();
	if(top["related"].Is<ValueArray>()) {
		ValueArray ra = top["related"];
		for(int i = 0; i < ra.GetCount(); i++) {
			String h = ra[i];
			if(!h.IsEmpty())
				dst.related_hrefs.Add(h);
		}
	}

	if(!old_actual.IsEmpty() || old_news_count > 0) {
		if(old_actual != dst.actual)
			Cout() << "ForexScraper: solo delta [" << store_key << "] actual '" << old_actual
			       << "' -> '" << dst.actual << "'\n";
		if(old_revision != dst.revision)
			Cout() << "ForexScraper: solo delta [" << store_key << "] revision '" << old_revision
			       << "' -> '" << dst.revision << "'\n";
		int new_news = dst.news.GetCount() - old_news_count;
		if(new_news > 0)
			Cout() << "ForexScraper: solo delta [" << store_key << "] +" << new_news << " news item(s)\n";
		int new_specs = 0;
		for(int i = 0; i < dst.specs.GetCount(); i++) {
			// Explicit scan: this fork's Vector has no Find() member (CI-caught
			// run 51630671238, all platforms at once).
			String k = dst.specs.GetKey(i);
			bool known = false;
			for(int j = 0; j < old_spec_keys.GetCount(); j++)
				if(old_spec_keys[j] == k) { known = true; break; }
			if(!known)
				new_specs++;
		}
		if(new_specs > 0)
			Cout() << "ForexScraper: solo delta [" << store_key << "] +" << new_specs << " spec row(s)\n";
	}

	Cout() << "ForexScraper: solo snapshot [" << store_key << "] captured: impact=" << dst.impact
	       << " dateline=" << dst.dateline << " actual='" << dst.actual << "'"
	       << " news=" << dst.news.GetCount() << " specs=" << dst.specs.GetCount()
	       << " related=" << dst.related_hrefs.GetCount() << "\n";
	return true;
}

// T4 poll loop: walks every candidate (High impact, solo page present, not
// hidden) whose dateline sits in [now - tol_after_min, now + ahead_min],
// scraping each solo page once per cadence slot until the window closes.
// Returns the number of completed passes (0 when nothing was pollable).
int ForexScraper::PollSoloDetails(int ahead_min, int tol_after_min, int cadence_sec) {
	if(ahead_min < 0)
		ahead_min = 0;
	if(tol_after_min < 0)
		tol_after_min = 0;
	if(cadence_sec < 1)
		cadence_sec = 1; // spec floor is 1-5 s

	Time now = GetUtcTime();
	Time win_start = now + (int64)(-tol_after_min) * 60;
	Time win_end   = now + (int64)ahead_min * 60;

	Vector<String> cand;
	int thread_flagged = 0;
	for(int i = 0; i < fm.events.GetCount(); i++) {
		const ForexEvent& e = fm.events[i];
		if(e.source != "ForexFactory") continue;      // solo pages are FF-native
		if(e.impact != "High") continue;              // normalized casing since T1
		if(e.hide_solo_page || e.solo_url.IsEmpty()) continue;
		if(e.time < win_start || e.time > win_end) continue;
		if(e.has_linked_threads) thread_flagged++;
		cand.Add(e.id);
	}
	if(cand.IsEmpty()) {
		Cout() << "ForexScraper: no pollable High-impact candidates in [" << win_start << ", "
		       << win_end << "] — nothing to do.\n";
		return 0;
	}
	// has_linked_threads is recorded but deliberately NOT gated on: survey §4
	// round 2 proved forum threads are not anchor-reachable even when flagged,
	// so headline-level polling IS the whole surface (logged for observability).
	Cout() << "ForexScraper: polling " << cand.GetCount() << " solo page(s) (" << thread_flagged
	       << " carry hasLinkedThreads) at " << cadence_sec << " s cadence until " << win_end << ".\n";
	for(int i = 0; i < cand.GetCount(); i++)
		Cout() << "  candidate: " << cand[i] << " (" << fm.events.FindPtr(cand[i])->name << ")\n";

	int passes = 0;
	Time first_pass = GetUtcTime();
	for(int idx = 0;; idx++) {
		Time target = first_pass + (int64)idx * cadence_sec;
		if(idx > 0) {
			if(target > win_end)
				break;
			// Sleep in half-second polls until the slot arrives: keeps average
			// cadence accurate without leaning on sub-second clock APIs, and a
			// slow pass simply makes the next slots run back-to-back (never
			// falls behind schedule).
			while(GetUtcTime() < target)
				Sleep(500);
		}
		// idx 0 always captures once even if the wall clock ticked past
		// win_end between window computation and here.
		Cout() << "ForexScraper: solo poll pass " << (passes + 1) << " at " << GetUtcTime() << "\n";
		for(int c = 0; c < cand.GetCount(); c++)
			ScrapeFFSoloDetail(cand[c]);
		passes++;
	}
	return passes;
}

// T7 market instrument catalog. The /market hub page carries FF's full
// instrument universe in its Vuex store (probed live 2026-12-24):
//   window.dataStore._modules.root._children['mds-core'].state.instrumentList
// — ~95 objects with name ("USD/MXN"), title, instrument_class_name
// (Forex/Crypto/Metal/Energy) and rank (FF's own site-wide popularity
// ordering: 1 = EUR/USD, 2 = Gold, …). Only ranking-relevant fields are
// extracted; the store is rebuilt by Clear+GetAdd so removed instruments do
// not linger across fetches.
bool ForexScraper::ScrapeFFMarketInstruments() {
	const String url = "https://www.forexfactory.com/market";
	Cout() << "ForexScraper: FF Market Instruments Navigating to " << url << "...\n";
	navigator.Navigate(url);
	Sleep(3000);
	BypassConsent(navigator);

	// Counted wait on the Vuex module instead of another fixed sleep — same
	// readiness-marker pattern as the solo-page scrape above.
	bool ready = false;
	for(int i = 0; i < 10; i++) {
		Value c = navigator.Eval("return (window.dataStore && window.dataStore._modules"
		                         " && window.dataStore._modules.root"
		                         " && window.dataStore._modules.root._children"
		                         " && window.dataStore._modules.root._children['mds-core']) ? 'yes' : 'no';");
		if(String(c) == "yes") {
			ready = true;
			break;
		}
		Sleep(1000);
	}
	if(!ready) {
		Cerr() << "ForexScraper: WARNING - mds-core Vuex module did not appear within 10 s on "
		       << url << "; instrument catalog NOT scraped.\n";
		return false;
	}

	Value res = navigator.Eval(R"(
		return (function() {
			const core = window.dataStore._modules.root._children['mds-core'];
			if(!core || !core.state) return null;
			const list = core.state.instrumentList;
			if(!Array.isArray(list)) return null;
			const out = [];
			for(const i of list) {
				out.push({
					name:  String(i.name || ''),
					title: String(i.title || ''),
					klass: String(i.instrument_class_name || ''),
					rank:  (typeof i.rank === 'number' && isFinite(i.rank)) ? Math.round(i.rank) : 0
				});
			}
			return out;
		})()
	)");

	if(!res.Is<ValueArray>()) {
		Cerr() << "ForexScraper: WARNING - instrument extraction returned unexpected shape on "
		       << url << "; catalog NOT scraped.\n";
		return false;
	}
	ValueArray va = res;
	fm.instruments.Clear();
	for(int i = 0; i < va.GetCount(); i++) {
		ValueMap m = va[i];
		String name = TrimBoth(m["name"]);
		if(name.IsEmpty())
			continue;
		ForexInstrument& ins = fm.instruments.GetAdd(name);
		ins.title = m["title"];
		ins.klass = m["klass"];
		// Numeric Value -> int cast only: never String() on parsed JSON
		// numbers (fork ValueTypeError trap, see AriaCheck §4 notes).
		ins.rank = (int)m["rank"];
		ins.ts   = GetUtcTime();
	}
	Cout() << "ForexScraper: stored " << fm.instruments.GetCount() << " market instruments from "
	       << url << "\n";
	return true;
}

END_UPP_NAMESPACE
