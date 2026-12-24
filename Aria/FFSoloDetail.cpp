#include "Aria.h"

NAMESPACE_UPP

// Character-wise leading-digit extractor: consumes the digit run at s[pos..]
// into out; returns false when there is no digit or the run overflows int
// (guarded so garbage never reaches a numeric scan — fork ScanDouble history).
static bool FFLeadingDigits(const String& s, int pos, int& out) {
	if(pos >= s.GetCount() || s[pos] < '0' || s[pos] > '9')
		return false;
	int64 v = 0;
	while(pos < s.GetCount() && s[pos] >= '0' && s[pos] <= '9') {
		v = v * 10 + (s[pos] - '0');
		if(v > 0x7FFFFFFF)
			return false; // overflow -> treat as unparseable rather than wrap
		pos++;
	}
	out = (int)v;
	return true;
}

// True when s is non-empty and every character is a digit.
static bool FFAllDigits(const String& s) {
	if(s.IsEmpty())
		return false;
	for(int i = 0; i < s.GetCount(); i++)
		if(s[i] < '0' || s[i] > '9')
			return false;
	return true;
}

bool FFSplitSpecRow(const String& raw, String& label, String& value) {
	String t = TrimBoth(raw);
	int colon = t.Find(":");
	if(colon < 0)
		return false;
	label = TrimBoth(t.Mid(0, colon));
	value = TrimBoth(t.Mid(colon + 1));
	return !label.IsEmpty();
}

bool FFParseNewsRow(const String& raw, String& title_source, String& date_text, int& comments) {
	title_source = "";
	date_text = "";
	comments = -1;

	// Split at '|' boundaries; keep every segment (trim each) so unusual rows
	// with extra separators still land somewhere instead of being dropped.
	Vector<String> parts;
	String rest = TrimBoth(raw);
	for(;;) {
		int bar = rest.Find("|");
		if(bar < 0) {
			parts.Add(rest);
			break;
		}
		parts.Add(rest.Mid(0, bar));
		rest = rest.Mid(bar + 1);
	}

	bool any = false;
	for(int i = 0; i < parts.GetCount(); i++) {
		String p = TrimBoth(parts[i]);
		if(p.IsEmpty())
			continue;
		any = true;
		if(i == 0)
			title_source = p;
		else if(i == 1)
			date_text = p;
		else if(i == 2) {
			// Comments count: digits-only leading run ("51 comm…", "3 comments").
			int n;
			if(FFLeadingDigits(p, 0, n))
				comments = n;
		}
	}
	return any;
}

bool FFParseNewsUrl(const String& href, int& news_id, String& slug) {
	news_id = -1;
	slug = "";
	int marker = href.Find("/news/");
	if(marker < 0)
		return false;
	String tail = href.Mid(marker + 6); // past "/news/"
	int dash = tail.Find("-");
	String id_part = dash >= 0 ? tail.Mid(0, dash) : tail;
	slug = dash >= 0 ? tail.Mid(dash + 1) : "";
	// The id must be a pure digit run spanning the whole part; anything else
	// ("/hit" trackers, junk) degrades to news_id = -1 with the slug kept.
	if(FFAllDigits(id_part)) {
		int n;
		if(FFLeadingDigits(id_part, 0, n))
			news_id = n;
	}
	return true;
}

bool FFParseRelatedHref(const String& href, String& day_str, int& detail_id) {
	day_str = "";
	detail_id = -1;

	// "#detail=<eventId>" is the required identity anchor.
	int det = href.Find("#detail=");
	if(det < 0)
		return false;
	String id_part = href.Mid(det + 8);
	int amp = id_part.Find("&");
	if(amp >= 0)
		id_part = id_part.Mid(0, amp);
	if(!FFAllDigits(id_part))
		return false;
	int n;
	if(!FFLeadingDigits(id_part, 0, n))
		return false; // overflow guard
	detail_id = n;

	// "?day=<mon><dd>.<yyyy>" is optional context; take it when present.
	// Cut at whichever of '#' / '&' comes FIRST — live capture (run of
	// 2026-12-24, BOJ Ueda solo page) showed hrefs shaped like
	// "/calendar?day=X&event=Y#detail=Z" where '&' precedes '#'.
	int day = href.Find("?day=");
	if(day < 0)
		day = href.Find("&day=");
	if(day >= 0) {
		String v = href.Mid(day + 5);
		int hash = v.Find("#");
		int amp = v.Find("&");
		int stop = -1;
		if(hash >= 0)
			stop = hash;
		if(amp >= 0 && (stop < 0 || amp < stop))
			stop = amp;
		day_str = stop >= 0 ? v.Mid(0, stop) : v;
	}
	return true;
}

END_UPP_NAMESPACE