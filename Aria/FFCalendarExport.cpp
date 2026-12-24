#include "Aria.h"

NAMESPACE_UPP

// CSV field escaping per RFC 4180: wrap in quotes when the field contains a
// comma, quote, CR or LF; embedded quotes are doubled. Uses only Find /
// Replace / Cat-level APIs (no manual char scanning).
static bool FFCsvHasSpecial(const String& s) {
	return s.Find(",") >= 0 || s.Find("\"") >= 0 ||
	       s.Find("\r") >= 0 || s.Find("\n") >= 0;
}

String FFCsvEscapeField(const String& s) {
	if(!FFCsvHasSpecial(s))
		return s;
	String t = s;
	t.Replace("\"", "\"\"");
	String out = "\"";
	out << t;
	out << "\"";
	return out;
}

String FFCsvHeader() {
	return "timestamp,impact,title,currency,forecast,previous,actual,id,source";
}

String FFNormalizeImpactName(const String& raw) {
	String trimmed = TrimBoth(raw);
	// Case folding through the WString round trip (repo convention: per-byte
	// tolower() on String is unsafe for UTF-8 multibyte sequences).
	String low = ToLower(trimmed.ToWString()).ToString();
	if(low == "high")
		return "High";
	if(low == "medium")
		return "Medium";
	if(low == "low")
		return "Low";
	return trimmed;
}

String FFEventToCsvRow(const ForexEvent& e) {
	// Time derives from Date and carries y/m/d/h/m/s directly. Scraped event
	// times are stored as UTC epoch offsets, so label them UTC.
	// NOTE: the forked Format() mis-parses a conversion immediately followed
	// by an alphabetic literal ("%02dT" -> "<N/A 'dT'>"), so the date and time
	// groups are formatted separately and joined with plain literals.
	String src = e.source.IsEmpty() ? String("ForexFactory") : e.source;
	String row;
	row << Format("%04d-%02d-%02d", e.time.year, e.time.month, e.time.day)
	    << "T"
	    << Format("%02d:%02d:%02d", e.time.hour, e.time.minute, e.time.second)
	    << "Z"
	    << "," << FFCsvEscapeField(e.impact)
	    << "," << FFCsvEscapeField(e.name)
	    << "," << FFCsvEscapeField(e.currency)
	    << "," << FFCsvEscapeField(e.forecast)
	    << "," << FFCsvEscapeField(e.previous)
	    << "," << FFCsvEscapeField(e.actual)
	    << "," << FFCsvEscapeField(e.id)
	    << "," << FFCsvEscapeField(src);
	return row;
}

int FFIsoWeekOfYear(Time t, int& iso_year) {
	// U++ core implements the ISO-8601 week rule (Mon-start weeks, the week
	// containing Jan 4 is week 1); GetWeek fills in the ISO year.
	return GetWeek(t, iso_year);
}

String FFWeekKey(int iso_year, int iso_week) {
	// Same Format() adjacency caveat as FFEventToCsvRow: keep 'W' out of the
	// conversion-adjacent position by concatenating instead.
	String key = Format("%d", iso_year);
	key << "-W";
	key << Format("%02d", iso_week);
	return key;
}

bool FFWriteWeeklyCalendarCsv(const String& dir,
                              const VectorMap<String, ForexEvent>& events,
                              Vector<String>& written, String& err) {
	if(events.GetCount() == 0) {
		err = "No calendar events to export";
		return false;
	}

	// Flatten and sort by time, then split into per-week buffers on the fly:
	// rows land time-ordered and files come out in chronological order without
	// needing an intermediate map.
	Vector<ForexEvent> all;
	for(int i = 0; i < events.GetCount(); i++)
		all.Add(events[i]);
	for(int i = 1; i < all.GetCount(); i++) {
		ForexEvent tmp = all[i];
		int j = i - 1;
		while(j >= 0 && all[j].time > tmp.time) {
			all[j + 1] = all[j];
			j--;
		}
		all[j + 1] = tmp;
	}

	RealizeDirectory(dir);

	String cur_key;
	String csv;
	for(int i = 0; i < all.GetCount(); i++) {
		int iso_year = 0;
		int wk = FFIsoWeekOfYear(all[i].time, iso_year);
		String key = FFWeekKey(iso_year, wk);
		if(key != cur_key) {
			if(!cur_key.IsEmpty()) {
				String path = AppendFileName(dir, "ff_calendar_" + cur_key + ".csv");
				if(!SaveFile(path, csv)) {
					err = Format("Failed to write %s", path.ToString());
					return false;
				}
				written.Add(path);
			}
			cur_key = key;
			csv = FFCsvHeader();
			csv << "\n";
		}
		csv << FFEventToCsvRow(all[i]);
		csv << "\n";
	}
	String path = AppendFileName(dir, "ff_calendar_" + cur_key + ".csv");
	if(!SaveFile(path, csv)) {
		err = Format("Failed to write %s", path.ToString());
		return false;
	}
	written.Add(path);
	return true;
}

END_UPP_NAMESPACE