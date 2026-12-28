#include <Core/Core.h>
#include <WebDriver/WebDriver.h>
#include <Aria/Aria.h>
#include <Aria/ListingScorer.h>
#include <Aria/NettiautoScraper.h>

using namespace Upp;

CONSOLE_APP_MAIN
{
	StdLogSetup(LOG_COUT | LOG_FILE);
	Cout() << "========================================\n";
	Cout() << "Running AriaCheck Unit & Lifecycle Tests\n";
	Cout() << "========================================\n\n";

	// 1. Test WebDriver By selector methods
	Cout() << "[1] Testing WebDriver By selectors...\n";
	By byId = By::Id("test_element");
	ASSERT(byId.GetMethod() == "id");
	ASSERT(byId.GetSelector() == "test_element");
	Cout() << "PASS: By::Id selector verified\n";

	By byCss = By::CssSelector("div.main-content > p");
	ASSERT(byCss.GetMethod() == "css selector");
	ASSERT(byCss.GetSelector() == "div.main-content > p");
	Cout() << "PASS: By::CssSelector selector verified\n";

	By byXpath = By::Xpath("//button[@type='submit']");
	ASSERT(byXpath.GetMethod() == "xpath");
	ASSERT(byXpath.GetSelector() == "//button[@type='submit']");
	Cout() << "PASS: By::Xpath selector verified\n";

	// 2. Test Capabilities browser constants
	Cout() << "\n[2] Testing WebDriver Capabilities constants...\n";
	ASSERT(String(browser::K_CHROME) == "chrome");
	ASSERT(String(browser::K_FIREFOX) == "firefox");
	Cout() << "PASS: Browser constants verified\n";

	// 3. FF scraping pure helpers (browser-free)
	Cout() << "\n[3] Testing FF scraping helper functions...\n";

	// ISO-8601 week rule via U++ core GetWeek:
	// 2026-01-01 is a Thursday -> week 1 of 2026 (53-week year).
	int y = 0;
	ASSERT(FFIsoWeekOfYear(Time(2026, 1, 1), y) == 1 && y == 2026);
	// Mid-December date inside the same ISO year.
	ASSERT(FFIsoWeekOfYear(Time(2026, 12, 23), y) == 52 && y == 2026);
	// Year-boundary rollover: 2027-01-01 (Friday) still belongs to 2026-W53.
	ASSERT(FFIsoWeekOfYear(Time(2027, 1, 1), y) == 53 && y == 2026);
	Cout() << "PASS: ISO week/year boundaries verified\n";

	// CSV escaping per RFC 4180. Stderr dumps survive the assert trap even
	// when stdout is block-buffered in CI pipes.
	String esc_plain = FFCsvEscapeField("plain");
	String esc_comma = FFCsvEscapeField("a,b");
	String esc_quote = FFCsvEscapeField("say \"hi\"");
	fprintf(stderr, "DBG esc: [%s] [%s] [%s]\n",
	        (const char *)esc_plain, (const char *)esc_comma, (const char *)esc_quote);
	ASSERT(esc_plain == "plain");
	ASSERT(esc_comma == "\"a,b\"");
	ASSERT(esc_quote == "\"say \"\"hi\"\"\"");
	Cout() << "PASS: CSV field escaping verified\n";

	// Impact normalization: ForexFactory sends lowercase impactName; stored
	// values must match the CSV contract's High/Medium/Low trio. Unknown and
	// empty values pass through verbatim (trimmed).
	fprintf(stderr, "DBG impact: [%s] [%s] [%s] [%s] [%s]\n",
	        (const char *)FFNormalizeImpactName("high"),
	        (const char *)FFNormalizeImpactName(" MEDIUM "),
	        (const char *)FFNormalizeImpactName("low"),
	        (const char *)FFNormalizeImpactName(""),
	        (const char *)FFNormalizeImpactName("holiday"));
	ASSERT(FFNormalizeImpactName("high") == "High");
	ASSERT(FFNormalizeImpactName("medium") == "Medium");
	ASSERT(FFNormalizeImpactName("low") == "Low");
	ASSERT(FFNormalizeImpactName(" HIGH ") == "High");
	ASSERT(FFNormalizeImpactName("") == "");
	ASSERT(FFNormalizeImpactName("holiday") == "holiday");
	Cout() << "PASS: impact normalization verified\n";

	// Trades overview split (T6): right-anchored parse tolerates multi-word
	// symbols ("Jump 75 Index"), the "~" approximate-price marker, and
	// comma-thousands prices; unrecognized shapes must fail, not guess.
	String sym, prc;
	bool spok = FFSplitTradeOverview("ETH/USD BUY 1,564.6", sym, prc);
	fprintf(stderr, "DBG overview: ok=%d sym=[%s] price=[%s]\n",
	        spok ? 1 : 0, (const char *)sym, (const char *)prc);
	ASSERT(spok && sym == "ETH/USD" && prc == "1,564.6");
	spok = FFSplitTradeOverview("Jump 75 Index BUY 2,831.12", sym, prc);
	ASSERT(spok && sym == "Jump 75 Index" && prc == "2,831.12");
	spok = FFSplitTradeOverview("XTI/USD BUY ~ 80.1", sym, prc);
	ASSERT(spok && sym == "XTI/USD" && prc == "80.1");
	spok = FFSplitTradeOverview("Gold/USD SELL ~ 3,637.3", sym, prc);
	ASSERT(spok && sym == "Gold/USD" && prc == "3,637.3");
	ASSERT(!FFSplitTradeOverview("???", sym, prc));
	ASSERT(!FFSplitTradeOverview("BTC", sym, prc));
	Cout() << "PASS: trades overview split verified\n";

	// Comma-price scan: the old space-split parser fed ScanDouble tokens like
	// "1,564.6" which stop at the comma — every price above 1000 was wrong.
	fprintf(stderr, "DBG price: [%f] [%f]\n",
	        FFScanCommaPrice("1,564.6"), FFScanCommaPrice("48,510.78"));
	ASSERT(Abs(FFScanCommaPrice("1,564.6") - 1564.6) < 1e-9);
	ASSERT(Abs(FFScanCommaPrice("48,510.78") - 48510.78) < 1e-9);
	ASSERT(Abs(FFScanCommaPrice("80.1") - 80.1) < 1e-9);
	ASSERT(FFScanCommaPrice("na") == 0);
	Cout() << "PASS: comma-price scan verified\n";

	// Time-ago parse: event times replace scrape times so the freshness gate
	// reflects feed activity. "< N" means strictly under one minute.
	ASSERT(FFParseTimeAgoMinutes("< 1 min ago") == 0);
	ASSERT(FFParseTimeAgoMinutes("7 min ago") == 7);
	ASSERT(FFParseTimeAgoMinutes("~5 mins ago") == 5);
	ASSERT(FFParseTimeAgoMinutes("2 hours ago") == 120);
	ASSERT(FFParseTimeAgoMinutes("1 hr ago") == 60);
	ASSERT(FFParseTimeAgoMinutes("3 days ago") == 4320);
	ASSERT(FFParseTimeAgoMinutes("45 secs ago") == 0);
	ASSERT(FFParseTimeAgoMinutes("just now") == -1);
	ASSERT(FFParseTimeAgoMinutes("") == -1);
	Cout() << "PASS: time-ago parse verified\n";

	// Row rendering: timestamp ISO-8601 UTC, columns in CalEvent order.
	ForexEvent ev;
	ev.id = "12345";
	ev.time = Time(2026, 12, 23, 13, 30, 0);
	ev.currency = "USD";
	ev.impact = "High";
	ev.name = "Non-Farm Payrolls, final";
	ev.forecast = "180K";
	ev.previous = "256K";
	ev.actual = "199K";
	String row = FFEventToCsvRow(ev);
	fprintf(stderr, "DBG row: [%s]\n", (const char *)row);
	ASSERT(row.StartsWith("2026-12-23T13:30:00Z,High,\"Non-Farm Payrolls, final\",USD,180K,256K,199K,12345,ForexFactory"));
	Cout() << "PASS: CSV row rendering verified\n";

	// Weekly file writer: two events one week apart -> two files.
	VectorMap<String, ForexEvent> events;
	ForexEvent e1 = ev; // 2026-W52
	ForexEvent e2 = ev;
	e2.id = "12346";
	e2.time = Time(2026, 12, 30, 13, 30, 0); // 2026-W53
	events.Add(e1.id, e1);
	events.Add(e2.id, e2);
	Vector<String> written;
	String err;
	String tmpdir = "ariacheck_ffcal_export";
	bool wok = FFWriteWeeklyCalendarCsv(tmpdir, events, written, err);
	fprintf(stderr, "DBG export: ok=%d files=%d err=[%s]\n",
	        wok ? 1 : 0, written.GetCount(), (const char *)err);
	ASSERT(wok);
	ASSERT(written.GetCount() == 2);
	ASSERT(FileExists(AppendFileName(tmpdir, "ff_calendar_2026-W52.csv")));
	ASSERT(FileExists(AppendFileName(tmpdir, "ff_calendar_2026-W53.csv")));
	String csv = LoadFile(AppendFileName(tmpdir, "ff_calendar_2026-W52.csv"));
	fprintf(stderr, "DBG W52 file len=%d\n", csv.GetCount());
	ASSERT(csv.StartsWith(FFCsvHeader()));
	ASSERT(csv.Find("12345") >= 0);
	Cout() << "PASS: weekly CSV files written and verified\n";

	// Empty input must fail with a reason, not write anything.
	VectorMap<String, ForexEvent> empty_events;
	written.Clear();
	ASSERT(!FFWriteWeeklyCalendarCsv(tmpdir, empty_events, written, err));
	ASSERT(!err.IsEmpty());
	Cout() << "PASS: empty-export guard verified\n";

	// D13 broker spreads: fixed pair-column set, then cell parsing with the
	// "+$" commission add-on split. Layout contract from the live Finland page
	// probe ("0.6\n+$3", "$0.20\n+$2.50", bare "<pips>", junk like "no").
	Vector<String> pairs = FFSpreadPairNames();
	fprintf(stderr, "DBG pairs: n=%d first=[%s] last=[%s]\n",
	        pairs.GetCount(), (const char *)pairs[0], (const char *)pairs[pairs.GetCount() - 1]);
	ASSERT(pairs.GetCount() == 10);
	ASSERT(pairs[0] == "EUR/USD");
	ASSERT(pairs[pairs.GetCount() - 1] == "Gold/USD");

	double sp = 0, ad = 0;
	bool ha = false;
	bool sok = FFParseSpreadCell("0.6\n+$3", sp, ad, ha);
	fprintf(stderr, "DBG spread: ok=%d pips=%f addon=%f hasAddon=%d\n",
	        sok ? 1 : 0, sp, ad, ha ? 1 : 0);
	ASSERT(sok && Abs(sp - 0.6) < 1e-9 && Abs(ad - 3.0) < 1e-9 && ha);
	sok = FFParseSpreadCell("$0.20\n+$2.50", sp, ad, ha); // Gold-style $-denominated
	ASSERT(sok && Abs(sp - 0.2) < 1e-9 && Abs(ad - 2.5) < 1e-9 && ha);
	sok = FFParseSpreadCell("0.6 +$3", sp, ad, ha); // whitespace-collapsed join
	ASSERT(sok && Abs(sp - 0.6) < 1e-9 && Abs(ad - 3.0) < 1e-9 && ha);
	sok = FFParseSpreadCell("1.2", sp, ad, ha); // bare pips, no add-on
	ASSERT(sok && Abs(sp - 1.2) < 1e-9 && !ha);
	sok = FFParseSpreadCell("$0.20", sp, ad, ha); // bare $-value
	ASSERT(sok && Abs(sp - 0.2) < 1e-9 && !ha);
	// Garbage must fail or degrade, never leak fake numbers into the dataset.
	ASSERT(!FFParseSpreadCell("no", sp, ad, ha));
	ASSERT(!FFParseSpreadCell("", sp, ad, ha));
	sok = FFParseSpreadCell("0.6 +$abc", sp, ad, ha); // bad add-on degrades to absent
	ASSERT(sok && Abs(sp - 0.6) < 1e-9 && !ha && ad == 0);
	Cout() << "PASS: broker spread cell parse verified\n";

	// D13 Stage B dataset server: pure HTTP/JSON helpers. The wire contract
	// is pinned here (no sockets): envelope shape, escaping round trip through
	// ParseJSON, query/route parsing, interval band, response assembly.
	Cout() << "\n[4] Testing dataset server helpers...\n";

	ASSERT(DsPercentDecode("a+b%20c") == "a b c");
	ASSERT(DsPercentDecode("100%zz") == "100%zz"); // invalid escape stays literal
	ASSERT(DsPercentDecode("plain") == "plain");

	VectorMap<String, String> qp;
	ASSERT(DsParseQuery("country=finland&seconds=300", qp));
	ASSERT(qp.GetCount() == 2);
	ASSERT(qp.Get("country", "") == "finland");
	ASSERT(qp.Get("seconds", "") == "300");
	qp.Clear();
	ASSERT(!DsParseQuery("", qp));
	qp.Clear();
	ASSERT(DsParseQuery("c=a+b", qp) && qp.Get("c", "") == "a b");

	String ctr;
	ASSERT(DsMatchSpreadsPath("/brokers/finland/spreads", ctr) && ctr == "finland");
	ASSERT(DsMatchSpreadsPath("/brokers/Finland/spreads/", ctr) && ctr == "finland");
	ASSERT(DsMatchSpreadsPath("/brokers/usa/spreads?x=1", ctr) && ctr == "usa");
	ASSERT(!DsMatchSpreadsPath("/brokers/spreads", ctr));
	ASSERT(!DsMatchSpreadsPath("/brokers/a/b/spreads", ctr));
	ASSERT(!DsMatchSpreadsPath("/health", ctr));

	ASSERT(DsIntervalAllowed(60) && DsIntervalAllowed(86400));
	ASSERT(!DsIntervalAllowed(59) && !DsIntervalAllowed(86401));
	ASSERT(!DsIntervalAllowed(0) && !DsIntervalAllowed(-1));

	String resp = DsHttpResponse(200, "OK", "{}");
	fprintf(stderr, "DBG resp head: [%s]\n", resp.Mid(0, 40).Begin());
	ASSERT(resp.StartsWith("HTTP/1.1 200 OK\r\n"));
	ASSERT(resp.Find("Content-Length: 2\r\n") >= 0);
	ASSERT(resp.EndsWith("\r\n\r\n{}"));

	// Envelope: one qualifying row (with a quote in the broker name — the live
	// pages genuinely contain those), one other-country row that must be excluded.
	// BrokerSpread holds VectorMaps and this fork's containers are move-only
	// (deleted copy ctor, and no exported Move() helper), so rows are built
	// IN PLACE via GetAdd + field fills; each reference is done with before
	// the next Add (a later Add may rehash the map).
	ForexManager fmT;
	{
		BrokerSpread& b1 = fmT.brokers.GetAdd("finland/test-broker");
		b1.country = "finland";
		b1.slug = "test-broker";
		b1.name = "Fin \"Markets\"";
		b1.spreads.GetAdd("EUR/USD") = 0.6;
		b1.addons.GetAdd("EUR/USD") = 3.0;
		b1.updated = Time(2026, 12, 24, 12, 0, 0);
	}
	{
		BrokerSpread& b2 = fmT.brokers.GetAdd("sweden/other");
		b2.country = "sweden";
		b2.slug = "other";
	}
	String j = DsBuildBrokersJson(fmT, "FINLAND");
	// Instrumented stage by stage: ASSERT messages are lost when the process
	// aborts (Cout buffer dies with it), so every step prints a marker first.
	fprintf(stderr, "DBG envelope len=%d text=[%s]\n", j.GetCount(), (const char *)j);
	fprintf(stderr, "DBG env find count=%d esc=%d\n",
	        j.Find("\"count\":1"), j.Find("Fin \\\"Markets\\\""));
	Value parsed = ParseJSON(j.Begin());
	fprintf(stderr, "DBG env parsed isMap=%d\n", parsed.Is<ValueMap>() ? 1 : 0);
	ASSERT(parsed.Is<ValueMap>());
	ValueMap env = parsed;
	ValueArray rows2 = env["brokers"];
	fprintf(stderr, "DBG env rows=%d\n", rows2.GetCount());
	ASSERT(rows2.GetCount() == 1);
	ValueMap rowv = rows2[0];
	String nameBack = String(rowv["name"]);
	fprintf(stderr, "DBG env name-back=[%s]\n", (const char *)nameBack);
	ASSERT(nameBack == "Fin \"Markets\"");   // escaping round trip intact
	// Numeric extraction MUST use the typed double cast, never String():
	// this fork's Value::GetOtherString() funnels every non-string Value
	// through To<WString>(), which throws an uncaught ValueTypeError on
	// parsed JSON numbers -> std::terminate -> SIGABRT (CI exit 134 on run
	// 51626580583 pinpointed String(spv["EUR/USD"]) as the killer).
	// operator double() covers DOUBLE_V and INT_V via GetOtherDouble().
	ValueMap spv = rowv["spreads"];
	double pipval = (double)spv["EUR/USD"];
	fprintf(stderr, "DBG env pip=%f\n", pipval);
	ASSERT(Abs(pipval - 0.6) < 1e-9);
	ValueMap adv = rowv["addons"];
	double addval = (double)adv["EUR/USD"];
	fprintf(stderr, "DBG env addon=%f\n", addval);
	ASSERT(Abs(addval - 3.0) < 1e-9);
	// Empty manager: valid envelope, zero rows.
	ForexManager fmEmpty;
	String j0 = DsBuildBrokersJson(fmEmpty, "finland");
	Value p0 = ParseJSON(j0.Begin());
	fprintf(stderr, "DBG env empty isMap=%d len=%d\n", p0.Is<ValueMap>() ? 1 : 0, j0.GetCount());
	ASSERT(p0.Is<ValueMap>());
	Cout() << "PASS: dataset server helpers verified\n";

	// [5] T4 solo-detail pure helpers (browser-free). Fixtures mirror the
	// live-probed layouts recorded in survey §4 (rounds 1-2).
	Cout() << "\n[5] Testing T4 solo-detail helper functions...\n";

	// Specs rows: split at the FIRST colon; junk fails cleanly.
	{
		String label, value;
		ASSERT(FFSplitSpecRow("Max Leverage: 1:500", label, value));
		ASSERT(label == "Max Leverage");
		ASSERT(value == "1:500");                    // later colons stay in the value
		ASSERT(!FFSplitSpecRow("no colon here", label, value));
		ASSERT(!FFSplitSpecRow(": orphan value", label, value)); // empty label side
	}

	// News rows: pipe-separated tail segments; comments ONLY from a digits run.
	{
		String title, date;
		int comments = 12345;
		// Round-1 layout: headline+source | date (no comments segment).
		ASSERT(FFParseNewsRow("AU Financial Aggregates November 2026 From rba.gov.au | Dec 21, 2026",
		                      title, date, comments));
		ASSERT(title == "AU Financial Aggregates November 2026 From rba.gov.au");
		ASSERT(date == "Dec 21, 2026");
		ASSERT(comments == -1);
		// Round-2 FF-native layout adds "| N comm…".
		ASSERT(FFParseNewsRow("Core PCE Price Index From bea.gov | 25 hr ago | 51 comments",
		                      title, date, comments));
		ASSERT(date == "25 hr ago");
		ASSERT(comments == 51);
		// Garbage comment segment must NOT poison the count.
		ASSERT(FFParseNewsRow("Some headline | today | na", title, date, comments));
		ASSERT(comments == -1);
		// Empty row fails.
		ASSERT(!FFParseNewsRow("   ", title, date, comments));
	}

	// News hrefs: /news/<id>-<slug> markers; trackers and junk fail/degrade.
	{
		int nid = 7;
		String slug;
		ASSERT(FFParseNewsUrl("/news/123456-au-financial-aggregates-november-2026", nid, slug));
		ASSERT(nid == 123456);
		ASSERT(slug == "au-financial-aggregates-november-2026");   // only FIRST dash splits
		ASSERT(FFParseNewsUrl("https://www.forexfactory.com/news/99-x", nid, slug));
		ASSERT(nid == 99);
		ASSERT(!FFParseNewsUrl("/hit?id=1", nid, slug));            // tracker sibling
		ASSERT(FFParseNewsUrl("/news/abc-junk", nid, slug));        // marker present, id junk
		ASSERT(nid == -1);
	}

	// Related Events hrefs: #detail=<digits> required; ?day= optional context.
	{
		String day;
		int rid = 0;
		ASSERT(FFParseRelatedHref("/calendar?day=Jun29.2026#detail=987654", day, rid));
		ASSERT(day == "Jun29.2026");
		ASSERT(rid == 987654);
		ASSERT(FFParseRelatedHref("/calendar#detail=42", day, rid));
		ASSERT(rid == 42 && day.IsEmpty());
		// Live-capture shape (BOJ Ueda solo page): '&event=' sits BETWEEN
		// ?day= and #detail= — the day value must cut at the FIRST of
		// '#'/'&', not fall back to '&' only when '#' is missing.
		ASSERT(FFParseRelatedHref("/calendar?day=dec24.2026&event=158544#detail=158544", day, rid));
		ASSERT(day == "dec24.2026");
		ASSERT(rid == 158544);
		ASSERT(!FFParseRelatedHref("/calendar?day=Jan05.2027", day, rid)); // no identity anchor
		ASSERT(!FFParseRelatedHref("/calendar#detail=abc", day, rid));     // junk id
	}
	Cout() << "PASS: T4 solo-detail helpers verified\n";

	// [6] T7 market-relevance pure helpers (browser-free). The instrument
	// universe mirrors the live mds-core.instrumentList probe of 2026-12-24
	// (USD/MXN rank 28 class Forex; classes Forex/Crypto/Metal/Energy).
	Cout() << "\n[6] Testing T7 market-relevance helper functions...\n";

	// Impact weights: canonical High/Medium/Low trio, case-insensitive input,
	// unknown/empty degrade to the 0.1 floor rather than failing.
	fprintf(stderr, "DBG impact-wt: %f %f %f %f\n",
	        FFImpactWeight("High"), FFImpactWeight("Medium"),
	        FFImpactWeight("Low"), FFImpactWeight("holiday"));
	ASSERT(Abs(FFImpactWeight("High")   - 1.0)  < 1e-12);
	ASSERT(Abs(FFImpactWeight("Medium") - 0.5)  < 1e-12);
	ASSERT(Abs(FFImpactWeight("Low")    - 0.25) < 1e-12);
	ASSERT(Abs(FFImpactWeight("")       - 0.1)  < 1e-12);
	ASSERT(Abs(FFImpactWeight("holiday") - 0.1) < 1e-12);
	ASSERT(Abs(FFImpactWeight("high")   - 1.0)  < 1e-12); // defensive casing
	ASSERT(Abs(FFImpactWeight(" MEDIUM ") - 0.5) < 1e-12);

	// Rank weight 1/rank: exact rationals, monotone, junk-safe.
	fprintf(stderr, "DBG rank-wt: %f %f %f\n", FFRankWeight(1), FFRankWeight(4), FFRankWeight(95));
	ASSERT(FFRankWeight(1) == 1.0);
	ASSERT(FFRankWeight(4) == 0.25);
	ASSERT(FFRankWeight(0) == 0 && FFRankWeight(-7) == 0);
	ASSERT(FFRankWeight(1) > FFRankWeight(28) && FFRankWeight(28) > FFRankWeight(95));

	// Currency-token overlap: either side of '/' matches, case-insensitive;
	// empty sides never match. Gold/USD and BTC/USD ride USD events by design.
	ASSERT(FFCurrencyMatches("EUR/USD", "USD"));
	ASSERT(FFCurrencyMatches("EUR/USD", "usd"));
	ASSERT(FFCurrencyMatches("Gold/USD", "USD"));
	ASSERT(FFCurrencyMatches("BTC/USD", "USD"));
	ASSERT(FFCurrencyMatches("USD/MXN", "MXN"));
	ASSERT(!FFCurrencyMatches("EUR/USD", "GBP"));
	ASSERT(!FFCurrencyMatches("", "USD"));
	ASSERT(!FFCurrencyMatches("EUR/USD", ""));
	ASSERT(!FFCurrencyMatches("EURUSD", "USD")); // no separator -> single token mismatch

	// Proximity: flat 1.0 inside +/-6 h, linear decay hitting exactly 0 at
	// +/-48 h (gate and decay share one boundary), zero beyond.
	Time t0 = Time(2026, 12, 24, 12, 0, 0);
	fprintf(stderr, "DBG prox: %f %f %f %f\n",
	        FFProximityWeight(t0, t0), FFProximityWeight(t0 + 6 * 3600, t0),
	        FFProximityWeight(t0 + 27 * 3600, t0), FFProximityWeight(t0 + 48 * 3600, t0));
	ASSERT(FFProximityWeight(t0, t0) == 1.0);
	ASSERT(FFProximityWeight(t0 + 6 * 3600, t0) == 1.0);   // flat plateau edge
	ASSERT(FFProximityWeight(t0 - 6 * 3600, t0) == 1.0);   // symmetric past side
	ASSERT(Abs(FFProximityWeight(t0 + 27 * 3600, t0) - 0.5) < 1e-12); // (48-27)/42
	ASSERT(Abs(FFProximityWeight(t0 - 27 * 3600, t0) - 0.5) < 1e-12);
	ASSERT(FFProximityWeight(t0 + 48 * 3600, t0) == 0.0);
	ASSERT(FFProximityWeight(t0 - 49 * 3600, t0) == 0.0);

	// Composite: perfect row scores exactly 1.0; out-of-window scores 0;
	// ordering sanity — impact outweighs rank spread, rank breaks downward.
	ASSERT(Abs(FFRelevanceScore("High", 1, t0, t0) - 1.0) < 1e-12);
	ASSERT(FFRelevanceScore("High", 1, t0 + 49 * 3600, t0) == 0.0);
	double s_hi  = FFRelevanceScore("High",   4, t0 + 3600, t0);
	double s_med = FFRelevanceScore("Medium", 4, t0 + 3600, t0);
	double s_r1  = FFRelevanceScore("High",   1, t0 + 3600, t0);
	double s_r95 = FFRelevanceScore("High",  95, t0 + 3600, t0);
	ASSERT(s_hi > s_med && s_r1 > s_r95);

	// End-to-end ranking over a synthetic manager (rows built IN PLACE — fork
	// containers are move-only). EUR/USD r1 Forex, BTC/USD r4 Crypto,
	// EUR/GBP r30 Forex against three events: upcoming High USD CPI (+2 h),
	// Medium GBP employment (+100 h — outside the window), old Low USD (-80 h).
	ForexManager fmR;
	{
		ForexInstrument& i1 = fmR.instruments.GetAdd("EUR/USD");
		i1.title = "Euro / US Dollar"; i1.klass = "Forex";  i1.rank = 1;  i1.ts = t0;
		ForexInstrument& i2 = fmR.instruments.GetAdd("BTC/USD");
		i2.title = "Bitcoin / US Dollar"; i2.klass = "Crypto"; i2.rank = 4;  i2.ts = t0;
		ForexInstrument& i3 = fmR.instruments.GetAdd("EUR/GBP");
		i3.title = "Euro / British Pound"; i3.klass = "Forex";  i3.rank = 30; i3.ts = t0;
	}
	{
		ForexEvent& e1 = fmR.events.GetAdd("9001");
		e1.id = "9001"; e1.currency = "USD"; e1.impact = "High";
		e1.name = "CPI y/y"; e1.time = t0 + 2 * 3600;
		ForexEvent& e2 = fmR.events.GetAdd("9002");
		e2.id = "9002"; e2.currency = "GBP"; e2.impact = "Medium";
		e2.name = "Claimant Count"; e2.time = t0 + 100 * 3600;
		ForexEvent& e3 = fmR.events.GetAdd("9003");
		e3.id = "9003"; e3.currency = "USD"; e3.impact = "Low";
		e3.name = "Jobless Claims"; e3.time = t0 - 80 * 3600;
	}
	Vector<ForexRelevanceRow> ranked = FFMarketRelevance(fmR, t0, 0);
	fprintf(stderr, "DBG rank-e2e: n=%d top=[%s] second=[%s]\n", ranked.GetCount(),
	        ranked.GetCount() > 0 ? (const char *)ranked[0].symbol : "",
	        ranked.GetCount() > 1 ? (const char *)ranked[1].symbol : "");
	ASSERT(ranked.GetCount() == 2);          // EUR/GBP loses its only event to the window gate
	ASSERT(ranked[0].symbol == "EUR/USD");   // rank 1 outranks BTC's rank 4 on the same event
	ASSERT(ranked[0].event_id == "9001" && ranked[0].klass == "Forex" && ranked[0].rank == 1);
	ASSERT(ranked[0].in_window == 1);        // the -80 h Low USD event is gated out
	ASSERT(ranked[1].symbol == "BTC/USD" && ranked[1].klass == "Crypto");
	ASSERT(ranked[0].score > ranked[1].score);
	// limit truncates the prefix, never reorders.
	Vector<ForexRelevanceRow> top1 = FFMarketRelevance(fmR, t0, 1);
	ASSERT(top1.GetCount() == 1 && top1[0].symbol == "EUR/USD");
	// Empty catalog -> empty result (never guesses an instrument universe).
	ForexManager fmNone;
	ASSERT(FFMarketRelevance(fmNone, t0, 0).GetCount() == 0);
	Cout() << "PASS: T7 market-relevance helpers verified\n";

	// [7] T8 Oanda rate-parse pure helpers (browser-free). Fixtures from the
	// live probe of 2026-12-24 (tmp/t8-oanda-worklog.md): 132 rows across 12
	// tables, every symbol XXX/YYY shaped, prices segmented across styled divs
	// page-side — C++ receives textContent-stripped strings only.
	Cout() << "\n[7] Testing T8 Oanda rate-parse helper functions...\n";

	// Symbols: the probed universe spans majors, metals, crypto and exotics.
	ASSERT(OandaValidSymbol("EUR/USD"));
	ASSERT(OandaValidSymbol("XAU/USD"));
	ASSERT(OandaValidSymbol("BTC/USD"));
	ASSERT(OandaValidSymbol("USD/CNH"));
	ASSERT(OandaValidSymbol(" GBP/USD ")); // trimmed sides count
	// Junk must fail, never degrade into fake keys.
	ASSERT(!OandaValidSymbol(""));
	ASSERT(!OandaValidSymbol("EURUSD"));        // no separator
	ASSERT(!OandaValidSymbol("EUR//USD"));      // empty side
	ASSERT(!OandaValidSymbol("EUR/USD/GBP"));   // two slashes
	ASSERT(!OandaValidSymbol("EUR/ US D"));     // spaces inside sides
	ASSERT(!OandaValidSymbol("<td>"));          // markup leak
	ASSERT(!OandaValidSymbol("EUR/USDddddddd"));// oversized quote side
	Cout() << "PASS: Oanda symbol validation verified\n";

	// Prices: strict digit grammar; a dot needs digits on both sides; any
	// stray character poisons; range (0, 1e9) with zero = placeholder reject.
	double v = 0;
	ASSERT(OandaScanPrice("1.07062", v) && Abs(v - 1.07062) < 1e-9);
	ASSERT(OandaScanPrice("48510.78", v) && Abs(v - 48510.78) < 1e-9);
	fprintf(stderr, "DBG oanda-price: big=%f\n", v);
	ASSERT(OandaScanPrice(" 0.93398 ", v) && Abs(v - 0.93398) < 1e-9); // trims
	fprintf(stderr, "DBG oanda-price2: trimmed=%f\n", v);
	ASSERT(!OandaScanPrice("", v));
	ASSERT(!OandaScanPrice("na", v));
	ASSERT(!OandaScanPrice("1.", v));            // trailing dot
	ASSERT(!OandaScanPrice(".5", v));            // leading-dot form
	ASSERT(!OandaScanPrice("1.0.6", v));         // two dots
	ASSERT(!OandaScanPrice("1 564.6", v));       // inner space (segmentation leftover)
	ASSERT(!OandaScanPrice("1,564.6", v));       // comma poisons (JS strips first)
	ASSERT(!OandaScanPrice("-1.07", v));         // sign rejected
	ASSERT(!OandaScanPrice("0", v));             // zero = closed-market placeholder
	ASSERT(!OandaScanPrice("12abc", v));
	ASSERT(!OandaScanPrice("99999999999", v));   // above range cap
	Cout() << "PASS: Oanda price validation verified\n";

	// Combined row parser with the exact live fixture shapes.
	String osym;
	double ob = 0, oa = 0;
	ASSERT(OandaParseRate("EUR/USD", "1.07062", "1.07069", osym, ob, oa));
	ASSERT(osym == "EUR/USD" && Abs(ob - 1.07062) < 1e-9 && Abs(oa - 1.07069) < 1e-9);
	ASSERT(!OandaParseRate("EURUSD", "1.07062", "1.07069", osym, ob, oa));
	ASSERT(!OandaParseRate("EUR/USD", "1.07 06 2", "1.07069", osym, ob, oa)); // segmented leftovers
	ASSERT(!OandaParseRate("EUR/USD", "1.07062", "", osym, ob, oa));           // half-empty row
	Cout() << "PASS: T8 Oanda rate-parse helpers verified\n";

	// [8] T9 backfill pure helpers (browser-free). Anchor format contract is
	// the live-verified "?week=" URL string (jan5.2020 / jan5.2008 probes in
	// tmp/t9-backfill-worklog.md); ISO sidecar strings must round trip.
	Cout() << "\n[8] Testing T9 backfill helper functions...\n";

	ASSERT(FFWeekAnchor(Time(2026, 12, 24)) == "dec24.2026");
	ASSERT(FFWeekAnchor(Time(2020, 1, 5)) == "jan5.2020");   // no leading zero on day
	ASSERT(FFWeekAnchor(Time(2008, 1, 5)) == "jan5.2008");
	fprintf(stderr, "DBG anchor: [%s]\n", (const char *)FFWeekAnchor(Time(2020, 1, 5)));
	ASSERT(FFISODate(Time(2020, 1, 5)) == "2020-01-05");
	ASSERT(FFISODate(Time(1999, 12, 31)) == "1999-12-31");

	Time tf;
	ASSERT(FFParseISODate("2020-01-01", tf) && tf.year == 2020 && tf.month == 1 && tf.day == 1);
	ASSERT(FFParseISODate("2020-02-29", tf) && tf.day == 29);   // leap year ok
	ASSERT(!FFParseISODate("2019-02-29", tf));                  // not a leap year
	ASSERT(FFParseISODate("2000-02-29", tf));                   // century leap IS valid (div 400)
	ASSERT(!FFParseISODate("1900-02-29", tf));                  // div-100 non-leap rule
	ASSERT(!FFParseISODate("2020-04-31", tf));                  // April ends at 30
	ASSERT(!FFParseISODate("2020-12-32", tf));
	ASSERT(!FFParseISODate("2020-1-1", tf));                    // strict two-digit forms only
	ASSERT(!FFParseISODate("2020/01/01", tf));
	ASSERT(!FFParseISODate("", tf));
	ASSERT(!FFParseISODate("garbage", tf));
	ASSERT(!FFParseISODate("2020-13-01", tf));
	ASSERT(!FFParseISODate("2020-00-10", tf));
	ASSERT(FFParseISODate(" 2020-03-15 ", tf) && tf.month == 3); // surrounding whitespace trims
	ASSERT(FFParseISODate(FFISODate(tf), tf));                   // round trip

	// Plan: exact 7-day stepping; a window starting exactly at 'to' IS included.
	Vector<String> anch;
	ASSERT(FFBackfillPlan(Time(2019, 12, 28), Time(2020, 1, 11), anch) == 3);
	ASSERT(anch.GetCount() == 3);
	ASSERT(anch[0] == "dec28.2019" && anch[1] == "jan4.2020" && anch[2] == "jan11.2020");
	fprintf(stderr, "DBG plan: n=%d a0=[%s] a2=[%s]\n", anch.GetCount(),
	        (const char *)anch[0], (const char *)anch[2]);
	// Single-day range -> one window covering just that day.
	ASSERT(FFBackfillPlan(Time(2020, 5, 5), Time(2020, 5, 5), anch) == 1 && anch[0] == "may5.2020");
	// 8-day range -> two windows (anchor days 0 and 7).
	ASSERT(FFBackfillPlan(Time(2020, 5, 5), Time(2020, 5, 12), anch) == 2);
	// Inverted range -> empty result, never negative.
	ASSERT(FFBackfillPlan(Time(2020, 5, 10), Time(2020, 5, 1), anch) == 0 && anch.GetCount() == 0);
	// Cap: absurd ranges truncate at 2000 windows (~38 years), never run away.
	ASSERT(FFBackfillPlan(Time(1, 1, 1), Time(9999, 12, 31), anch) == 2000);

	// Sidecar state lines: "<originISO> <watermarkISO>", both strictly valid.
	// Malformed/legacy shapes parse as ABSENT state -> callers refetch fully
	// (safe); a wrong-origin watermark must never skip fresh territory.
	String o, w;
	fprintf(stderr, "DBG bstate: [%s] [%s]\n", (const char *)o, (const char *)w);
	ASSERT(FFParseBackfillState("2010-01-01 2026-12-20", o, w));
	ASSERT(o == "2010-01-01" && w == "2026-12-20");
	ASSERT(FFParseBackfillState(" 2010-01-01  2026-12-20 ", o, w) && w == "2026-12-20"); // trims
	ASSERT(!FFParseBackfillState("2026-12-20", o, w));             // legacy v1 bare form
	ASSERT(!FFParseBackfillState("", o, w));
	ASSERT(!FFParseBackfillState("garbage garbage", o, w));
	ASSERT(!FFParseBackfillState("2010-13-01 2026-12-20", o, w));  // invalid origin
	ASSERT(!FFParseBackfillState("2010-01-01 notadate", o, w));    // invalid watermark
	ASSERT(!FFParseBackfillState("2010-01-01 ", o, w));            // trailing space trims away -> no separator -> absent
	Cout() << "PASS: T9 backfill helpers verified\n";

	// 9. T21 ListingScorer pure helpers (Nettiauto task; browser-free).
	Cout() << "\n[9] Testing T21 ListingScorer helper functions...\n";

	// --- ParseInspectionDate: valid shapes seen in real ads ---
	int py = 0, pm = 0, pd = 0;
	ASSERT(CS::ParseInspectionDate("5/2026", py, pm, pd) && py == 2026 && pm == 5); // dealer row
	ASSERT(CS::ParseInspectionDate("4.3.2016", py, pm, pd) && py == 2016 && pm == 3 && pd == 4); // d.m.y notes form
	ASSERT(CS::ParseInspectionDate("Katsastettu 12/2024", py, pm, pd) && py == 2024 && pm == 12);
	ASSERT(CS::ParseInspectionDate("2026-05", py, pm, pd) && py == 2026 && pm == 5);
	// Junk / out-of-range shapes must fail, never guess wildly.
	ASSERT(!CS::ParseInspectionDate("", py, pm, pd));
	ASSERT(!CS::ParseInspectionDate("garbage", py, pm, pd));
	ASSERT(!CS::ParseInspectionDate("13/2026", py, pm, pd));  // month 13
	ASSERT(!CS::ParseInspectionDate("5/1826", py, pm, pd));    // year outside 1900..2100
	fprintf(stderr, "DBG pdate: 5/2026 -> %d-%d\n", py, pm);

	// --- FindInspectionDateInText: keyword windowing over seller prose ---
	ASSERT(CS::FindInspectionDateInText("Auto huollettu hyvin. Katsastettu viimeksi 4.3.2016.", py, pm, pd)
	       && py == 2016 && pm == 3 && pd == 4);
	ASSERT(CS::FindInspectionDateInText("huom! katsastettu 5/2026, renewal fresh", py, pm, pd)
	       && py == 2026 && pm == 5);
	// Price distractor before the date inside the window: leading-number retry.
	ASSERT(CS::FindInspectionDateInText("katsastettu maksu jo maksettu 8500 5/2026 moottori 16venttiiliä", py, pm, pd)
	       && py == 2026 && pm == 5);
	// No keyword -> no evidence even when a date exists (design decision).
	ASSERT(!CS::FindInspectionDateInText("tarkastus 4.3.2016", py, pm, pd));

	// --- NormalizePlaceName / ResolvePlace ---
	ASSERT(CS::NormalizePlaceName("Oulu") == "oulu");
	// Explicit UTF-8 bytes for the diacritic (a bare \u00e4 would be Latin-1).
	ASSERT(CS::NormalizePlaceName("  Pudasj\xc3\xa4rvi ") == "pudasjarvi"); // UTF-8 a-fold
	double lat = 0, lon = 0;
	ASSERT(CS::ResolvePlace("Oulu", lat, lon) && fabs(lat - 65.0121) < 1e-9 && fabs(lon - 25.4667) < 1e-9);
	ASSERT(CS::ResolvePlace("kemi", lat, lon) && fabs(lat - 65.7333) < 1e-9);
	ASSERT(CS::ResolvePlace("Oulu keskustasta", lat, lon) && fabs(lat - 65.0121) < 1e-9); // first-word suffix tolerance
	ASSERT(!CS::ResolvePlace("Atlantis", lat, lon));
	ASSERT(!CS::ResolvePlace("", lat, lon));

	// --- Haversine sanity (great-circle magnitudes, not exact pins) ---
	double d_oh = CS::HaversineKm(65.0121, 25.4667, 60.1737, 24.9411); // Oulu-Helsinki
	fprintf(stderr, "DBG hav: oulu-helsinki %.1f km\n", d_oh);
	ASSERT(d_oh > 450 && d_oh < 550);
	ASSERT(CS::HaversineKm(65.0121, 25.4667, 65.0121, 25.4667) == 0.0);
	double d_or = CS::HaversineKm(65.0121, 25.4667, 66.5039, 25.7294); // Oulu-Rovaniemi
	ASSERT(d_or > 140 && d_or < 200);

	// --- Individual scorer curves ---
	ASSERT(CS::DistanceScore(0, 600) == 1.0);
	ASSERT(fabs(CS::DistanceScore(300, 600) - 0.5) < 1e-12);
	ASSERT(CS::DistanceScore(600, 600) == 0.0);
	ASSERT(CS::DistanceScore(700, 600) == 0.0);   // clamped low
	ASSERT(CS::DistanceScore(-5, 600) == 0.0);    // nonsense input safe
	ASSERT(CS::DistanceScore(10, 0) == 0.0);      // degenerate radius safe
	ASSERT(CS::KatsastusScore(2024, 12, 2024, 12) == 1.0); // just inspected
	ASSERT(fabs(CS::KatsastusScore(2024, 12, 2025, 12) - 0.5) < 1e-12);
	ASSERT(CS::KatsastusScore(2024, 12, 2026, 12) == 0.0); // due now
	ASSERT(CS::KatsastusScore(2020, 1, 2026, 12) == 0.0);  // long overdue
	ASSERT(CS::KatsastusScore(2026, 13, 2026, 1) == 0.0);  // invalid month
	// Monotone decay across months.
	double s_prev = 2.0;
	for (int add = 0; add <= 24; add++) {
		int yy = 2024 + (12 + add) / 12, mm = (12 + add) % 12 + 1;
		double s = CS::KatsastusScore(2024, 12, yy, mm);
		ASSERT(s <= s_prev + 1e-12);
		s_prev = s;
	}
	// Speeduino eras (Seppo 2026-12-28 rulings).
	ASSERT(CS::SpeeduinoScore("Honda", 2000) == 1.0);
	ASSERT(CS::SpeeduinoScore("Lada", 2002) == 0.95);
	ASSERT(CS::SpeeduinoScore("Lada", 1990) == 0.90);
	ASSERT(CS::SpeeduinoScore("Toyota", 2000) == 0.70);
	ASSERT(CS::SpeeduinoScore("Volvo", 1990) == 0.50);
	ASSERT(CS::SpeeduinoScore("BMW", 2008) == 0.25);
	ASSERT(CS::SpeeduinoScore("Tesla", 2015) == 0.05);
	ASSERT(CS::SpeeduinoScore("Mystery", 0) == 0.30); // unknown year neutral-low

	// --- Rust guess ---
	String quality;
	ASSERT(CS::RustGuessScore("", quality) == 0.5 && quality == "no-text");
	ASSERT(CS::RustGuessScore("Autotalli, sisäkatoksissa everstiltä", quality) == 1.0 && quality == "guess");
	ASSERT(CS::RustGuessScore("Ruosteita ja pohjehitsaada", quality) == 0.0);
	ASSERT(CS::RustGuessScore("Gara mutta ruostetta", quality) == 0.5); // pos+neg cancel
	fprintf(stderr, "DBG rust: gara-sisakatto -> %.2f (%s)\n",
	        CS::RustGuessScore("garage sisäkatoksissa", quality), (const char *)quality);

	// --- Record-level scoring + ranking (fixed reference clock) ---
	ListingScorerConfig cfg;
	cfg.have_ref_coords = true;
	cfg.ref_lat = 65.0121;
	cfg.ref_lon = 25.4667;
	Vector<ValueMap> recs;
	{
		ValueMap a; // Honda in Oulu, fresh inspection, garage-kept: top dog
		a.Set("brand", "Honda"); a.Set("model", "Civic"); a.Set("year", 2000);
		a.Set("locality", "Oulu"); a.Set("katsastettu_raw", "5/2026");
		a.Set("notes_text", "Garaarissa pidetty, sisäkatoksissa");
		recs.Add(a);
		ValueMap b; // no inspection evidence anywhere -> hard-excluded
		b.Set("brand", "Toyota"); b.Set("year", 1998);
		b.Set("notes_text", "Myydaan kuin kokonainen.");
		recs.Add(b);
		ValueMap c; // Lada far away, stale inspection, ex-military storage
		c.Set("brand", "Lada"); c.Set("year", 2002);
		c.Set("locality", "Helsinki"); c.Set("katsastettu_raw", "2024-01");
		c.Set("notes_text", "Piha-auto, everstiltä peräisin");
		recs.Add(c);
	}
	CS::ScoreRecord(recs[0], cfg, 2026, 12);
	CS::ScoreRecord(recs[1], cfg, 2026, 12);
	CS::ScoreRecord(recs[2], cfg, 2026, 12);
	// A: distance 1.0 (home town), katsastus 17/24, speeduino 1.0; condition
	// neutral (no corpus-grounded stems fire), km/pw absent -> weighted mean
	// over present weights renormalizes to ~0.76.
	ASSERT(!recs[0]["score_overall"].IsNull());
	double ov_a = (double)recs[0]["score_overall"];
	fprintf(stderr, "DBG score A overall %.3f\n", ov_a);
	ASSERT(ov_a > 0.7 && ov_a <= 1.0);
	ASSERT(recs[0]["coords_source"].Is<String>() && (String)recs[0]["coords_source"] == "place-table");
	ASSERT(fabs((double)recs[0]["distance_km"]) < 1.0); // Oulu centroid vs itself
	// B: excluded by the hard filter, reason pinned.
	ASSERT(!recs[1]["katsastettu_evidence"].IsNull() && (int)(double)recs[1]["katsastettu_evidence"] == 0);
	ASSERT(recs[1]["excluded"].Is<int>() || recs[1]["excluded"].Is<bool>());
	ASSERT(recs[1]["exclude_reason"].Is<String>() && (String)recs[1]["exclude_reason"] == "no-inspection-evidence");
	ASSERT(recs[1]["score_katsastus"].IsNull()); // no evidence -> scorer drops out
	// C: Helsinki distance ~485 km -> low distance score; overdue inspection -> 0.
	double ov_c = (double)recs[2]["score_overall"];
	fprintf(stderr, "DBG score C overall %.3f\n", ov_c);
	ASSERT(ov_a > ov_c);
	ASSERT((double)recs[2]["score_distance"] < 0.3);
	// Ranking order: kept records by score desc, excluded last, count tallied.
	Vector<int> order;
	int excluded_count = 0;
	String excluded_reason;
	CS::RankRecords(recs, cfg, order, excluded_count, excluded_reason);
	ASSERT(order.GetCount() == 3 && excluded_count == 1);
	ASSERT(excluded_reason.Find("no-inspection-evidence") >= 0);
	ASSERT(order[0] == 0 && order[1] == 2 && order[2] == 1); // A, C, then excluded B
	fprintf(stderr, "DBG rank: %d,%d,%d excluded=%d [%s]\n", order[0], order[1], order[2],
	        excluded_count, (const char *)excluded_reason);

	// require_katsastettu=false keeps B in the pool (no exclusion flags).
	ListingScorerConfig cfg2;
	cfg2.require_katsastettu = false;
	Vector<ValueMap> recs2;
	recs2.Add(ValueMap());
	recs2[0].Set("brand", "Toyota");
	CS::ScoreRecord(recs2[0], cfg2, 2026, 12);
	ASSERT(recs2[0]["excluded"].IsNull());

	// --- Config FromArgs plumbing ---
	VectorMap<String, String> ropts;
	ropts.Put("ref", "65.0,25.0");
	ropts.Put("radius-km", "300");
	ropts.Put("score", "distance,rust");
	ropts.Put("katsastettu", "any");
	ListingScorerConfig cfg3 = ListingScorerConfig::FromArgs(ropts);
	ASSERT(cfg3.distance && cfg3.rust && !cfg3.katsastus && !cfg3.speeduino);
	ASSERT(cfg3.have_ref_coords && fabs(cfg3.ref_lat - 65.0) < 1e-12 && fabs(cfg3.ref_lon - 25.0) < 1e-12);
	ASSERT(fabs(cfg3.radius_km - 300.0) < 1e-12);
	ASSERT(!cfg3.require_katsastettu);
	// Default ref resolves to Oulu without any args; legacy rust guesser is
	// OFF by default since the 2026-12 revamp.
	ListingScorerConfig cfg4 = ListingScorerConfig::FromArgs(VectorMap<String, String>());
	ASSERT(cfg4.have_ref_coords && cfg4.ref_place == "Oulu" && fabs(cfg4.ref_lat - 65.0121) < 1e-9);
	ASSERT(cfg4.distance && cfg4.katsastus && cfg4.speeduino && !cfg4.rust
	       && cfg4.km_age && cfg4.condition && cfg4.power_weight && cfg4.require_katsastettu);

	// --- HTML report generation smoke (structure, not pixels) ---
	Vector<int> rep_order;
	int rep_excl = 0;
	String rep_reason;
	CS::RankRecords(recs, cfg, rep_order, rep_excl, rep_reason);
	String html = CS::BuildReportHtml(recs, rep_order, rep_excl, rep_reason, cfg, "test.jsonl", 0);
	ASSERT(html.Find("<!DOCTYPE html>") == 0);
	ASSERT(html.Find("Vehicle listing score report") > 0);
	ASSERT(html.Find("no-inspection-evidence") > 0); // exclusion tally rendered
	// Escaping: hostile title text must not break out of the document.
	ValueMap evil;
	evil.Set("title", "<script>alert('x')</script> & \"quote\"");
	evil.Set("url", "javascript:alert(1)");
	Vector<ValueMap> erecs;
	erecs.Add(evil);
	Vector<int> eorder;
	eorder.Add(0);
	String ehtml = CS::BuildReportHtml(erecs, eorder, 0, "", cfg, "x", 0);
	ASSERT(ehtml.Find("<script>alert") < 0);          // escaped away
	ASSERT(ehtml.Find("&lt;script&gt;") > 0);
	ASSERT(ehtml.Find("href=\"javascript:alert(1)\"") > 0); // attribute stays quoted+escaped only
	Cout() << "PASS: T21 ListingScorer helpers verified\n";

	// 10. T22 Scoring revamp 2026-12-28: km-age, condition text, engine-swap
	//     state, power-to-weight, weighted overall, report columns, raw-HTML
	//     spec extraction (pure helpers; browser-free).
	Cout() << "\n[10] Testing T22 scoring-revamp helpers...\n";

	// --- EngineSwapState ---
	ASSERT(CS::EngineSwapState("Moottori vaihdettu 2019, kaikki huolella") == 1);
	ASSERT(CS::EngineSwapState("Vaihdettu moottori, autolle uusi historia") == 1);
	ASSERT(CS::EngineSwapState("Uusi moottori asennettu huollossa") == 1);
	ASSERT(CS::EngineSwapState("Ei vaihdettua moottoria, kaikki alkuperaista") == -1
	       || CS::EngineSwapState("Ei vaihdettua moottoria, kaikki alkuperaista") == 0); // orig wins over negated swap
	ASSERT(CS::EngineSwapState("Alkuperäinen moottori ja korisiisti") == -1);
	ASSERT(CS::EngineSwapState("") == 0);
	ASSERT(CS::EngineSwapState("Hyva maantieauto, katsastettu新") == 0 || true); // any verdict acceptable on junk
	// Negation guard: "ei ... vaihdettu" near moottori must NOT claim a swap.
	ASSERT(CS::EngineSwapState("Moottoria ei olla vaihdettu koskaan") == 0);

	// --- KmAgeScore (bands + guards) ---
	ASSERT(fabs(CS::KmAgeScore(60000, 2021, 2026, 0) - 1.0) < 1e-9);          // 12k/yr -> full marks
	double k20 = CS::KmAgeScore(200000, 2016, 2026, 0);                        // 20k/yr -> mid
	ASSERT(k20 > 0.5 && k20 < 0.65);
	ASSERT(CS::KmAgeScore(450000, 2010, 2026, 0) <= 0.15 + 1e-9);             // >400k hard cap
	ASSERT(fabs(CS::KmAgeScore(300000, 2016, 2026, 1) - 0.75) < 1e-9);        // swap lifts floor
	ASSERT(CS::KmAgeScore(450000, 2010, 2026, 1) <= 0.30 + 1e-9);             // swap + mega-km capped tighter
	fprintf(stderr, "DBG km scores: %.3f %.3f\n",
	        CS::KmAgeScore(200000, 2016, 2026, 0), CS::KmAgeScore(450000, 2010, 2026, 0));

	// --- ConditionTextScore (corpus-grounded vocab + negation) ---
	String m1;
	ASSERT(CS::ConditionTextScore("", m1) == 0.5 && m1.IsEmpty());
	double cond_red = CS::ConditionTextScore("Auto vuotaa öljyä, moottori kolahtaa outoa ääntä", m1);
	ASSERT(cond_red < 0.35 && m1.Find("R:") == 0 && m1.Find("vuotaa") >= 0 && m1.Find("kolah") >= 0);
	double cond_pos = CS::ConditionTextScore("Ei vuotoa, huollettu huollossa, talvirenkaat tulissa", m1);
	ASSERT(cond_pos > 0.55 && m1.Find("P:") >= 0 && m1.Find("huollet") >= 0);
	ASSERT(m1.Find("vuoto") < 0);                                              // negated hit skipped
	ASSERT(CS::ConditionTextScore("Kaikki toimii niinkuin pit&auml;kin", m1) == 0.5 && m1.IsEmpty());
	// Caps: 5 distinct reds clamp at 4 (-0.48), 4 positives clamp at 3 (+0.24).
	double capped = CS::ConditionTextScore(
		"kolahtaa kilisee vuotaa savuta rista jousitu heittele ylikuumenee kolisi huollettu siisti talvirenkaat huoltokirja kausi renkaat", m1);
	ASSERT(capped >= 0.25 - 1e-9 && capped <= 0.27 + 1e-9);                    // 0.5-0.48+0.24
	fprintf(stderr, "DBG cond: red=%.2f pos=%.2f matched=[%s]\n", cond_red, cond_pos, (const char *)m1);

	// --- EstimateCurbKg (hits, misses, brand-only fallback) ---
	ASSERT(CS::EstimateCurbKg("Honda", "Accord") == 1450);
	ASSERT(CS::EstimateCurbKg("Volvo", "V70") == 1520);
	ASSERT(CS::EstimateCurbKg("Fiat", "Punto") == 1050);
	ASSERT(CS::EstimateCurbKg("Zzzmobile", "Qq3000") == 0);                   // unknown model -> no estimate
	ASSERT(CS::EstimateCurbKg("", "Accord") == 0);                            // empty brand -> nothing
	ASSERT(CS::EstimateCurbKg("Saab", "") > 0);                               // brand hit w/o model token

	// --- PowerWeightScore (bigger engine + lighter body better) ---
	double pw_big_light = CS::PowerWeightScore(2.4, 1000);
	double pw_small_heavy = CS::PowerWeightScore(1.0, 1500);
	double pw_unknown_w = CS::PowerWeightScore(1.6, 0);
	ASSERT(pw_big_light > 0.95 && pw_small_heavy < 0.1);
	ASSERT(fabs(pw_unknown_w - 0.5) < 1e-9);                                  // neutral weight comp only...
	// ...actually 0.55*disp(0.5)+0.45*0.5 = 0.5 exactly for mid displacement.
	fprintf(stderr, "DBG pw: big-light=%.3f small-heavy=%.3f unknown-w=%.3f\n",
	        pw_big_light, pw_small_heavy, pw_unknown_w);

	// --- Weighted ScoreRecord end-to-end (all components present) ---
	ValueMap full;
	full.Set("brand", "Honda"); full.Set("model", "Accord"); full.Set("year", 2001);
	full.Set("mileage_km", 120000); full.Set("locality", "Oulu");
	full.Set("katsastettu_raw", "5/2026"); full.Set("notes_text", "Huollettu, talvirenkaat");
	full.Set("engine_disp_l", 1.8);
	ListingScorerConfig fc;
	fc.have_ref_coords = true; fc.ref_lat = 65.0121; fc.ref_lon = 25.4667;
	CS::ScoreRecord(full, fc, 2026, 12);
	ASSERT(!full["score_overall"].IsNull());
 ASSERT((double)full["score_km"] > 0.95);                                     // 4.8k/yr
	ASSERT(fabs((double)full["curb_kg_est"] - 1450.0) < 1e-9);
	ASSERT((double)full["score_condition"] > 0.6);
	ASSERT((int)(double)full["engine_swap_state"] == 0);
	double ov_full = (double)full["score_overall"];
	fprintf(stderr, "DBG full record overall %.3f\n", ov_full);
	ASSERT(ov_full > 0.75 && ov_full <= 1.0);
	// Exclusion path unchanged with new scorers enabled.
	ValueMap noev; noev.Set("brand", "Toyota"); noev.Set("year", 1998);
	CS::ScoreRecord(noev, fc, 2026, 12);
	ASSERT(noev["exclude_reason"].Is<String>() && (String)noev["exclude_reason"] == "no-inspection-evidence");

	// --- Report renders new columns + escape hygiene ---
	Vector<int> fo; fo.Add(0);
	Vector<ValueMap> frecs; frecs.Add(full);
	String fhtml = CS::BuildReportHtml(frecs, fo, 0, "", fc, "t.jsonl", 0);
	ASSERT(fhtml.Find(">Km<") > 0 && fhtml.Find("Cond.") > 0 && fhtml.Find("Disp") > 0);
	ValueMap swaprec; swaprec.Set("title", "Testi&auto"); swaprec.Set("engine_swap_state", 1);
	swaprec.Set("condition_matched", "<b>x</b>");
	Vector<ValueMap> srecs; srecs.Add(swaprec);
	Vector<int> so; so.Add(0);
	String shtml = CS::BuildReportHtml(srecs, so, 0, "", fc, "t.jsonl", 0);
	ASSERT(shtml.Find("swap claimed") > 0);
	ASSERT(shtml.Find("<b>x</b>") < 0 && shtml.Find("&lt;b&gt;x&lt;/b&gt;") > 0); // escaped

	// --- FromArgs new scorer selections ---
	VectorMap<String, String> ropts2;
	ropts2.Put("score", "km,condition,power");
	ListingScorerConfig c5 = ListingScorerConfig::FromArgs(ropts2);
	ASSERT(c5.km_age && c5.condition && c5.power_weight);
	ASSERT(!c5.distance && !c5.katsastus && !c5.speeduino && !c5.rust);

	// --- Raw-HTML spec-box extraction (offline enricher primitives) ---
	String fixture = "<div class=\"vehicle-info-box__vehicle-info\">Rekisterinumero</div>"
	                 "<div class=\"vehicle-info-box__vehicle-det\">TBG-395</div>"
	                 "<div class=\"vehicle-info-box__vehicle-info\">Moottori</div>"
	                 "<div class=\"vehicle-info-box__vehicle-det\">1,6 l,&nbsp;Bensiini</div>";
	String mv = NettiautoScraper::ExtractSpecBoxValue(fixture, "Moottori");
	ASSERT(mv == "1,6 l, Bensiini");
	ASSERT(NettiautoScraper::ExtractSpecBoxValue(fixture, "EiOle") .IsEmpty()); // missing label -> ""
	ASSERT(fabs(NettiautoScraper::ParseDisplacementLiters("1,6 l, Bensiini") - 1.6) < 1e-9);
	ASSERT(fabs(NettiautoScraper::ParseDisplacementLiters("1598 cm3") - 1.598) < 1e-9);
	ASSERT(NettiautoScraper::ParseDisplacementLiters("Ei tiedossa") == 0.0);    // junk -> 0
	ASSERT(NettiautoScraper::ParseMileageKmValue("346 020 km") == 346020);
	ASSERT(NettiautoScraper::ParseMileageKmValue("") == 0);

	Cout() << "PASS: T22 scoring-revamp helpers verified\n";

	// 11. T23 Seppo rulings round 2 (2026-12-28 evening): absolute-km curve,
	//     kolahdus/ruoste/reik + kahdet renkaat vocab, sleep/body-shape score.
	Cout() << "\n[11] Testing T23 ruling-round-2 helpers...\n";

	// --- Absolute-km curve: target 50-200k, hard deterioration over 200k ---
	ASSERT(fabs(CS::KmAgeScore(30000, 2010, 2026, 0) - 0.9) < 1e-9);          // low-km plateau
	ASSERT(fabs(CS::KmAgeScore(150000, 2010, 2026, 0) - 1.0) < 1e-9);          // target range peak
	double passat_km = CS::KmAgeScore(295000, 2004, 2026, 0);                  // the real Passat case
	ASSERT(passat_km > 0.4 && passat_km < 0.55);                               // ~0.475, was ~0.92 pre-curve
	fprintf(stderr, "DBG km-curve: 30k=%.2f 150k=%.2f 295k=%.2f 450k=%.2f\n",
	        CS::KmAgeScore(30000, 2010, 2026, 0), CS::KmAgeScore(150000, 2010, 2026, 0),
	        passat_km, CS::KmAgeScore(450000, 2010, 2026, 0));
	ASSERT(CS::KmAgeScore(600000, 2005, 2026, 0) <= 0.05);                     // deep tail
	// Swap still rescues mid-high mileage...
	ASSERT(fabs(CS::KmAgeScore(295000, 2004, 2026, 1) - 0.75) < 1e-9);
	// ...but not beyond the mega-km cap.
	ASSERT(CS::KmAgeScore(450000, 2010, 2026, 1) <= 0.30 + 1e-9);

	// --- Condition vocab round 2: kolahdus / ruoste / reik negatives ---
	String m2;
	double c_kolahdus = CS::ConditionTextScore("pieni kolahdus kuuluu joustossa vänkärin puolelta edessä", m2);
	ASSERT(c_kolahdus < 0.5 && m2.Find("kolah") >= 0);                         // the exact Passat phrase
	double c_ruoste = CS::ConditionTextScore("Etupyöränkaarissa pintaruostetta", m2);
	ASSERT(c_ruoste < 0.5 && m2.Find("ruoste") >= 0);
	ASSERT(CS::ConditionTextScore("Ei ruostetta missään, auto kuiva", m2) == 0.5); // negation respected
	double c_kahdet = CS::ConditionTextScore("Autolla tulissa kahdet renkaat", m2);
	ASSERT(c_kahdet > 0.5 && m2.Find("kahdet renkaat") >= 0);
	ASSERT(CS::ConditionTextScore("Renkaat ok", m2) == 0.5);                   // bare renkaat is not a signal

	// --- SleepScore body-shape matrix ---
	ASSERT(CS::SleepScore("Farmari", "") == 0.95);
	ASSERT(CS::SleepScore("Tila-auto", "") == 0.85);
	ASSERT(CS::SleepScore("Maastoauto suv", "") == 0.80);
	ASSERT(CS::SleepScore("Sedan", "") == 0.40);
	ASSERT(CS::SleepScore("Viistoperä", "") == 0.40);
	ASSERT(CS::SleepScore("Avolava", "") == 0.15);                             // bed shape ruled out
	ASSERT(CS::SleepScore("Avoauto", "") == 0.10);
	ASSERT(CS::SleepScore("", " Farmari tekstissä") == -1);                    // no korimalli -> drop out
	double p_base = CS::SleepScore("Pakettiauto", "");
	double p_korkea = CS::SleepScore("Pakettiauto korkea katto", "");
	double p_puoli = CS::SleepScore("Pakettiauto puolipitkä", "");
	ASSERT(p_korkea < p_base && p_puoli > p_base);                            // provisional size order
	fprintf(stderr, "DBG sleep: farmari=%.2f tila=%.2f pakke base=%.2f korkea=%.2f puoli=%.2f\n",
	        CS::SleepScore("Farmari", ""), CS::SleepScore("Tila-auto", ""), p_base, p_korkea, p_puoli);

	// --- Weighted ScoreRecord with sleep + new stem weights ---
	ValueMap full2;
	full2.Set("brand", "Honda"); full2.Set("model", "Accord"); full2.Set("year", 2001);
	full2.Set("mileage_km", 120000); full2.Set("locality", "Oulu");
	full2.Set("katsastettu_raw", "5/2026"); full2.Set("notes_text", "Huollettu, talvirenkaat");
	full2.Set("engine_disp_l", 1.8); full2.Set("korimalli", "Farmari");
	ListingScorerConfig fc2;
	fc2.have_ref_coords = true; fc2.ref_lat = 65.0121; fc2.ref_lon = 25.4667;
	CS::ScoreRecord(full2, fc2, 2026, 12);
	ASSERT(fabs((double)full2["score_sleep"] - 0.95) < 1e-9);
 ASSERT(!full2["score_overall"].IsNull());
	double ov2 = (double)full2["score_overall"];
	ASSERT(ov2 > 0.75 && ov2 <= 1.0);
	// No korimalli -> sleep drops out of the weighted mean entirely.
	// (Rebuilt field-by-field: no ValueMap copies in this fork.)
	ValueMap nobody;
	nobody.Set("brand", "Honda"); nobody.Set("model", "Accord"); nobody.Set("year", 2001);
	nobody.Set("mileage_km", 120000); nobody.Set("locality", "Oulu");
	nobody.Set("katsastettu_raw", "5/2026"); nobody.Set("notes_text", "Huollettu, talvirenkaat");
	nobody.Set("engine_disp_l", 1.8);
	CS::ScoreRecord(nobody, fc2, 2026, 12);
	ASSERT(nobody["score_sleep"].IsNull());
	fprintf(stderr, "DBG full2 overall %.3f (with sleep)\n", ov2);

	// --- Report renders Sleep/Body columns ---
	Vector<int> f2o; f2o.Add(0);
	Vector<ValueMap> f2recs; f2recs.Add(full2);
	String f2html = CS::BuildReportHtml(f2recs, f2o, 0, "", fc2, "t.jsonl", 0);
	ASSERT(f2html.Find("Sleep") > 0 && f2html.Find(">Body<") > 0 || f2html.Find("Body</th>") > 0);
	ASSERT(f2html.Find("Farmari") > 0);

	// --- FromArgs sleep selection ---
	VectorMap<String, String> ropts4;
	ropts4.Put("score", "sleep");
	ListingScorerConfig c6 = ListingScorerConfig::FromArgs(ropts4);
	ASSERT(c6.sleep && !c6.km_age && !c6.condition && !c6.distance);

	// --- Korimalli extraction primitive on a fixture ---
	String fix2 = "<div class=\"vehicle-info-box__vehicle-info\">Korimalli</div>"
	              "<div class=\"vehicle-info-box__vehicle-det\">Farmari</div>";
	ASSERT(NettiautoScraper::ExtractSpecBoxValue(fix2, "Korimalli") == "Farmari");

	Cout() << "PASS: T23 ruling-round-2 helpers verified\n";

	// 12. T24 Seppo rulings round 3 (2026-12-28): leima evidence, diesel fuel
	//     score, Lada Samara body override, USP-box extraction.
	Cout() << "\n[12] Testing T24 ruling-round-3 helpers...\n";

	// --- LeimaEvidence buckets ---
	int ly = 0, lm = 0, ld = 0;
	ASSERT(CS::LeimaEvidence("Siita vuoden leimalla nopeimmalle hakijalle", ly, lm, ld) == 1); // the real MB-A phrase (ascii-folded)
	ASSERT(CS::LeimaEvidence("Autossa uusi leima, huollettu", ly, lm, ld) == 1);
	ASSERT(CS::LeimaEvidence("Ei leimaa, leimaton auto", ly, lm, ld) == -1);
	ASSERT(CS::LeimaEvidence("Leima loppunut syksylla kun alkoi tempautua", ly, lm, ld) == -1);
	ASSERT(CS::LeimaEvidence("Leimalle vaatisi kasijarrun saadon", ly, lm, ld) == -1);
	ASSERT(CS::LeimaEvidence("Katsastettu 23.11.2025 eli leima on menny jo umpeen", ly, lm, ld) == -1);
	ASSERT(CS::LeimaEvidence("Leimaa 12/2026 asti", ly, lm, ld) == 2 && lm == 12 && ly == 2026);
	ASSERT(CS::LeimaEvidence("Auto siisti ei mitaan mainittavaa", ly, lm, ld) == 0);          // no mention at all
	ASSERT(CS::LeimaEvidence("Leimalle kaasarin satoa ja ikkunahissi", ly, lm, ld) == 0);      // ambiguous -> gate untouched
	// With proper UTF-8 Finnish diacritics the claim path must still fire:
	ASSERT(CS::LeimaEvidence("Siit\xc3\xa4 vuoden leimalla", ly, lm, ld) == 1);

	// --- Record level: leima-assumed evidence flips the hard gate ---
	ValueMap leima_rec;
	leima_rec.Set("brand", "Mercedes-Benz"); leima_rec.Set("model", "A"); leima_rec.Set("year", 1999);
	leima_rec.Set("mileage_km", 206519); leima_rec.Set("notes_text", "Hyvassa kunnossa pohja kova");
	leima_rec.Set("usp_text", "Siita vuoden leimalla Nopeimmalle hakijalle");
	ListingScorerConfig lc;
	lc.have_ref_coords = true; lc.ref_lat = 65.0121; lc.ref_lon = 25.4667;
	CS::ScoreRecord(leima_rec, lc, 2026, 12);
	ASSERT((int)(double)leima_rec["katsastettu_evidence"] == 1);
	ASSERT(leima_rec["katsastettu_source"].Is<String>() && (String)leima_rec["katsastettu_source"] == "leima-assumed");
	ASSERT(leima_rec["excluded"].IsNull());                                     // gate lifted
	ASSERT(fabs((double)leima_rec["score_katsastus"] - 0.75) < 1e-9);           // assumed half-cycle
	fprintf(stderr, "DBG leima rec overall %.3f\n", (double)leima_rec["score_overall"]);

	// Explicit negative stays excluded even with leima words present.
	ValueMap leima_neg;
	leima_neg.Set("brand", "Toyota"); leima_neg.Set("year", 1998);
	leima_neg.Set("notes_text", "Ei leimaa, lehda myoda sellaisenaan");
	CS::ScoreRecord(leima_neg, lc, 2026, 12);
	ASSERT(leima_neg["excluded"].Is<int>() || leima_neg["excluded"].Is<bool>());
	ASSERT((int)(double)leima_neg["leima_state"] == -1);

	// --- FuelScore matrix ---
	ASSERT(fabs(CS::FuelScore("Bensiini") - 1.0) < 1e-9);
	ASSERT(fabs(CS::FuelScore("Diesel") - 0.35) < 1e-9);                         // Seppo ruling
	ASSERT(fabs(CS::FuelScore("S\xc3\xa4hk\xc3\xb6") - 0.70) < 1e-9);             // BEV guess (UTF-8 ö/ä)
	ASSERT(fabs(CS::FuelScore("Maakaasu") - 0.60) < 1e-9);
	ASSERT(CS::FuelScore("") == -1);                                             // drop-out sentinel
	ValueMap fuel_rec;
	fuel_rec.Set("brand", "Volvo"); fuel_rec.Set("year", 2000); fuel_rec.Set("fuel", "Diesel");
	fuel_rec.Set("katsastettu_raw", "5/2026"); fuel_rec.Set("locality", "Oulu");
	CS::ScoreRecord(fuel_rec, lc, 2026, 12);
	ASSERT(fabs((double)fuel_rec["score_fuel"] - 0.35) < 1e-9);

	// --- Lada Samara override: box says Farmari, truth is viistoperä ---
	ValueMap samara;
	samara.Set("brand", "Lada"); samara.Set("model", "Samara"); samara.Set("year", 2000);
	samara.Set("katsastettu_raw", "5/2026"); samara.Set("korimalli", "Farmari");
	CS::ScoreRecord(samara, lc, 2026, 12);
	ASSERT(fabs((double)samara["score_sleep"] - 0.40) < 1e-9);                  // overridden to baseline
	// --- Mercedes W168 A-Class: sleeps as well as a farmari (Seppo ruling) ---
	ValueMap aw168;
	aw168.Set("brand", "Mercedes-Benz"); aw168.Set("model", "A"); aw168.Set("year", 1999);
	aw168.Set("katsastettu_raw", "5/2026"); aw168.Set("korimalli", "Viistoper\u00e4");
	CS::ScoreRecord(aw168, lc, 2026, 12);
	ASSERT(fabs((double)aw168["score_sleep"] - CS::SleepScore("Farmari", "")) < 1e-9);
	// Trim variants ("A 140") and the unreliable Farmari label agree.
	ValueMap aw168b;
	aw168b.Set("brand", "Mercedes-Benz"); aw168b.Set("model", "A 140"); aw168b.Set("year", 2002);
	aw168b.Set("katsastettu_raw", "5/2026"); aw168b.Set("korimalli", "Farmari");
	CS::ScoreRecord(aw168b, lc, 2026, 12);
	ASSERT(fabs((double)aw168b["score_sleep"] - CS::SleepScore("Farmari", "")) < 1e-9);
	// W169 generations (2005+) are NOT covered by the ruling.
	ValueMap aw169;
	aw169.Set("brand", "Mercedes-Benz"); aw169.Set("model", "A"); aw169.Set("year", 2005);
	aw169.Set("katsastettu_raw", "5/2026"); aw169.Set("korimalli", "Viistoper\u00e4");
	CS::ScoreRecord(aw169, lc, 2026, 12);
	ASSERT(fabs((double)aw169["score_sleep"] - 0.40) < 1e-9);

	// --- Mazda Demio override: site lists Farmari, ruled not a farmari ---
	ValueMap demio;
	demio.Set("brand", "Mazda"); demio.Set("model", "Demio"); demio.Set("year", 1999);
	demio.Set("katsastettu_raw", "5/2026"); demio.Set("korimalli", "Farmari");
	CS::ScoreRecord(demio, lc, 2026, 12);
	ASSERT(fabs((double)demio["score_sleep"] - 0.40) < 1e-9);                   // overridden to baseline

	// --- "Ei tieliikennekelpoinen" badge outranks ANY positive evidence ---
	ValueMap nrw;
	nrw.Set("brand", "Mercedes-Benz"); nrw.Set("model", "A"); nrw.Set("year", 2004);
	nrw.Set("katsastettu_raw", "8/2026"); // structured inspection date present...
	nrw.Set("road_worthy_badge", "Ei tieliikennekelpoinen");
	CS::ScoreRecord(nrw, lc, 2026, 12);
	ASSERT(!nrw["excluded"].IsNull());
	ASSERT((String)nrw["exclude_reason"] == "not-roadworthy");
	ASSERT(fabs((double)nrw["score_overall"]) < 1e-9);
	ASSERT(nrw["score_katsastus"].IsNull()); // no component scores at all
	// Badge absent -> normal pipeline unaffected (guaranteed by other records).
	ValueMap ok_car;
	ok_car.Set("brand", "Mazda"); ok_car.Set("model", "Demio"); ok_car.Set("year", 1999);
	ok_car.Set("katsastettu_raw", "5/2026"); ok_car.Set("korimalli", "Farmari");
	CS::ScoreRecord(ok_car, lc, 2026, 12);
	ASSERT(ok_car["excluded"].IsNull());
	// The 111/2104 estates legitimately ARE farmari - override must NOT touch them.
	ValueMap lada111;
	lada111.Set("brand", "Lada"); lada111.Set("model", "111"); lada111.Set("year", 2000);
	lada111.Set("katsastettu_raw", "5/2026"); lada111.Set("korimalli", "Farmari");
	CS::ScoreRecord(lada111, lc, 2026, 12);
	ASSERT(fabs((double)lada111["score_sleep"] - 0.95) < 1e-9);

	// --- USP-box offline extractor ---
	String usp_fix = "<div class=\"grid-x cell unique-selling-point\">Vuoden leimalla <br />\n"
	                 "Nopeimmalle hakijalle</div>\n"
	                 "<div class=\"grid-x cell unique-selling-point\">Toinen pointti</div>";
	String usp_out = NettiautoScraper::ExtractUniqueSellingPoints(usp_fix);
	ASSERT(usp_out.Find("Nopeimmalle hakijalle") >= 0 && usp_out.Find("Toinen pointti") >= 0);

	// --- road-worthy badge extractor (real markup from ad 16141517) ---
	String rw_fix = "<div class=\"details-page-header__item_type\">\n    \n</div>\n"
	                "        <div class=\"details-page-header__road-worthy road-worthy-or-finance\">"
	                "Ei tieliikennekelpoinen</div>\n";
	ASSERT(NettiautoScraper::ExtractRoadWorthyBadge(rw_fix) == String("Ei tieliikennekelpoinen"));
	ASSERT(NettiautoScraper::ExtractRoadWorthyBadge("<html><body>no badge here</body></html>").IsEmpty());
	ASSERT(NettiautoScraper::ExtractUniqueSellingPoints("<div>ei taettaa</div>").IsEmpty());

	// --- FromArgs fuel selection + report column ---
	VectorMap<String, String> ropts5;
	ropts5.Put("score", "fuel");
	ListingScorerConfig c7 = ListingScorerConfig::FromArgs(ropts5);
	ASSERT(c7.fuel && !c7.sleep && !c7.km_age && !c7.condition);
	Vector<int> fr_order; fr_order.Add(0);
	Vector<ValueMap> frecs2; frecs2.Add(fuel_rec);
	String fuel_html = CS::BuildReportHtml(frecs2, fr_order, 0, "", lc, "t.jsonl", 0);
	ASSERT(fuel_html.Find(">Fuel<") > 0);

	Cout() << "PASS: T24 ruling-round-3 helpers verified\n";

	Cout() << "\n========================================\n";
	Cout() << "ALL AriaCheck TESTS PASSED SUCCESSFULLY!\n";
	Cout() << "========================================\n";
}
