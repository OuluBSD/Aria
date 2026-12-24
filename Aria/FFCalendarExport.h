#ifndef _Aria_FFCalendarExport_h_
#define _Aria_FFCalendarExport_h_

// Pure helpers for exporting economic-calendar events as one CSV file per
// ISO week. No browser/Navigator involvement: input is whatever is already
// persisted in the ForexManager, output is flat files for downstream analysis.
//
// CSV column order mirrors the consumer-side CalEvent shape
// (timestamp, impact, title, currency, forecast, previous, actual) plus
// id/source for provenance. Timestamps are ISO-8601 UTC.

String FFCsvHeader();
String FFCsvEscapeField(const String& s);
String FFEventToCsvRow(const ForexEvent& e);

// Normalizes an impact label at ingest so stored values match the CSV
// contract's High/Medium/Low trio. ForexFactory sends lowercase impactName
// ("low"); anything unrecognized passes through verbatim (trimmed).
String FFNormalizeImpactName(const String& raw);

// ISO-8601 week number of t (Mon-start weeks, Thursday-rule years).
// iso_year receives the ISO year the week belongs to (may differ from the
// calendar year at year boundaries).
int FFIsoWeekOfYear(Time t, int& iso_year);

// Week key used for file names, e.g. "2026-W52".
String FFWeekKey(int iso_year, int iso_week);

// Writes <dir>/ff_calendar_<FFWeekKey>.csv for every ISO week present in
// events (rows sorted by time within each file). Creates dir if missing.
// On success returns true and appends written file paths to 'written';
// on failure returns false with a reason in 'err'.
bool FFWriteWeeklyCalendarCsv(const String& dir,
                              const VectorMap<String, ForexEvent>& events,
                              Vector<String>& written, String& err);

#endif