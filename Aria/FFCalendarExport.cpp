#include "Aria.h"

NAMESPACE_UPP

// CSV field escaping per RFC 4180: wrap in quotes when the field contains a
// comma, quote, CR or LF; embedded quotes are doubled.
String FFCsvEscapeField(const String& s) {
	bool needs_quote = false;
	for(int i = 0; i < s.GetCount(); i++) {
		char c = s[i];
		if(c == ',' || c == '"' || c == '\r' || c == '\n') {
			needs_quote = true;
			break;
		}
	}
	if(!needs_quote)
		return s;
	String out = "\"";
	for(int i = 0; i < s.GetCount(); i++) {
		if(s[i] == '"')
			out << '"';
		out << s[i];
	}
	out << '"';
	return out;
}

String FFCsvHeader() {
	return "timestamp,impact,title,currency,forecast,previous,actual,id,source";
}

String FFEventToCsvRow(const ForexEvent& e) {
	// Time derives from Date and carries y/m/d/h/m/s directly (UTC here:
	// scraped event times are stored as UTC epoch offsets).
	String ts = Format("%04d-%02d-%02dT%02d:%02d:%02dZ",
		e.time.year, e.time.month, e.time.day, e.time.hour, e.time.minute, e.time.second);
	String src = e.source.IsEmpty() ? String("ForexFactory") : e.source;
	return Format("%s,%s,%s,%s,%s,%s,%s,%s,%s",
		FFCsvEscapeField(ts).GetBuffer(),
		FFCsvEscapeField(e.impact).GetBuffer(),
		FFCsvEscapeField(e.name).GetBuffer(),
		FFCsvEscapeField(e.currency).GetBuffer(),
		FFCsvEscapeField(e.forecast).GetBuffer(),
		FFCsvEscapeField(e.previous).GetBuffer(),
		FFCsvEscapeField(e.actual).GetBuffer(),
		FFCsvEscapeField(e.id).GetBuffer(),
		FFCsvEscapeField(src).GetBuffer());
}

int FFIsoWeekOfYear(Time t, int& iso_year) {
	// U++ core implements the ISO-8601 week rule (Mon-start weeks, the week
	// containing Jan 4 is week 1); GetWeek fills in the ISO year.
	return GetWeek(t, iso_year);
}

String FFWeekKey(int iso_year, int iso_week) {
	return Format("%d-W%02d", iso_year, iso_week);
}

bool FFWriteWeeklyCalendarCsv(const String& dir,
                              const VectorMap<String, ForexEvent>& events,
                              Vector<String>& written, String& err) {
	if(events.GetCount() == 0) {
		err = "No calendar events to export";
		return false;
	}

	Map<String, Vector<ForexEvent>> by_week;
	for(int i = 0; i < events.GetCount(); i++) {
		const ForexEvent& e = events[i];
		int iso_year = 0;
		int wk = FFIsoWeekOfYear(e.time, iso_year);
		by_week.Add(FFWeekKey(iso_year, wk)).Add(e);
	}

	CreateDirectory(dir);

	Vector<String> keys;
	by_week.Keys(keys);
	Sort(keys);

	for(int k = 0; k < keys.GetCount(); k++) {
		const String& key = keys[k];
		Vector<ForexEvent>& rows = by_week(key);
		// Insertion sort by time; per-week event counts are small.
		for(int i = 1; i < rows.GetCount(); i++) {
			ForexEvent tmp = rows[i];
			int j = i - 1;
			while(j >= 0 && rows[j].time > tmp.time) {
				rows[j + 1] = rows[j];
				j--;
			}
			rows[j + 1] = tmp;
		}

		String path = AppendFileName(dir, "ff_calendar_" + key + ".csv");
		String csv = FFCsvHeader() << Line();
		for(int i = 0; i < rows.GetCount(); i++)
			csv << FFEventToCsvRow(rows[i]) << Line();

		if(!SaveFile(path, csv)) {
			err = Format("Failed to write %s", path.ToString());
			return false;
		}
		written.Add(path);
	}
	return true;
}

END_UPP_NAMESPACE