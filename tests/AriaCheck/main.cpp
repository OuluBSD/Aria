#include <Core/Core.h>
#include <WebDriver/WebDriver.h>
#include <Aria/Aria.h>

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

	// 3. FF calendar weekly CSV export (browser-free)
	Cout() << "\n[3] Testing FF calendar weekly export helpers...\n";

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

	Cout() << "\n========================================\n";
	Cout() << "ALL AriaCheck TESTS PASSED SUCCESSFULLY!\n";
	Cout() << "========================================\n";
}
