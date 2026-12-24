#include "Aria.h"

NAMESPACE_UPP

// Anchor format contract (live-verified jan5.2020 / jan5.2008 in T9 recon):
// month abbreviation + day WITHOUT leading zero + dot + year. This mirrors
// the old static GetFFDateString exactly; that helper now delegates here so
// scraper URL building and backfill planning cannot drift apart.
String FFWeekAnchor(Time t) {
	if(t.month < 1 || t.month > 12)
		return String(); // defensive: never index months[] out of bounds
	static const char *months[] = { "jan", "feb", "mar", "apr", "may", "jun",
	                                "jul", "aug", "sep", "oct", "nov", "dec" };
	return Format("%s%d.%d", months[t.month - 1], t.day, t.year);
}

// Non-alpha literals only — immune to the fork's adjacent-alpha Format rule.
String FFISODate(Time t) {
	return Format("%04d-%02d-%02d", t.year, t.month, t.day);
}

bool FFParseISODate(const String& iso, Time& out) {
	String s = TrimBoth(iso);
	if(s.GetCount() != 10)
		return false;
	if(s[4] != '-' || s[7] != '-')
		return false;
	for(int i = 0; i < 10; i++) {
		if(i == 4 || i == 7)
			continue;
		if(s[i] < '0' || s[i] > '9')
			return false;
	}
	int yyyy = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
	int mm   = (s[5] - '0') * 10 + (s[6] - '0');
	int dd   = (s[8] - '0') * 10 + (s[9] - '0');
	if(mm < 1 || mm > 12)
		return false;
	static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int maxd = dim[mm - 1];
	if(mm == 2 && ((yyyy % 4 == 0 && yyyy % 100 != 0) || yyyy % 400 == 0))
		maxd = 29;
	if(dd < 1 || dd > maxd)
		return false;
	out = Time(yyyy, mm, dd, 0, 0, 0);
	return true;
}

int FFBackfillPlan(Time from, Time to, Vector<String>& anchors_out) {
	anchors_out.Clear();
	if(from > to)
		return 0;
	static const int64 DAY = 24LL * 3600;
	const int MAX_WINDOWS = 2000; // ~38 years: typo guard far beyond fullRange depth
	int count = 0;
	Time anchor = from;
	while(anchor <= to && count < MAX_WINDOWS) {
		anchors_out.Add() = FFWeekAnchor(anchor);
		count++;
		anchor = anchor + (int64)7 * DAY;
	}
	return count;
}

bool FFParseBackfillState(const String& line, String& origin_out, String& watermark_out) {
	String s = TrimBoth(line);
	int sp = s.Find(" ");
	if(sp < 0)
		return false; // no separator -> legacy v1 bare form or junk: treat as absent
	String origin = TrimBoth(s.Mid(0, sp));
	String watermark = TrimBoth(s.Mid(sp + 1));
	Time scratch;
	if(!FFParseISODate(origin, scratch))
		return false;
	if(!FFParseISODate(watermark, scratch))
		return false;
	origin_out = origin;
	watermark_out = watermark;
	return true;
}

END_UPP_NAMESPACE