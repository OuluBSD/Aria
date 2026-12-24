#ifndef _Aria_FFBackfill_h_
#define _Aria_FFBackfill_h_

// Pure helpers for the T9 historical calendar backfill. No browser
// involvement: anchor computation and range planning are fully testable in
// AriaCheck (§8).
//
// Window semantics (live-verified across eras 2008..2026 on 2026-12-24, see
// tmp/t9-backfill-worklog.md): /calendar?week=<anchor> returns a rolling
// SEVEN-day window starting at the anchor date (day boundaries in the
// session's local tz), so exact +7-day stepping tiles any range with zero
// gaps and zero overlaps. The final window may extend past 'to' — events
// inside that overshoot land in the store too (harmless, by design).

// FF URL anchor format: "mon<day>.<year>" with NO leading zero on the day
// ("dec24.2026", "jan5.2020"). This is the single source of truth for the
// string GetFFDateString used to build; invalid month returns empty.
String FFWeekAnchor(Time t);

// ISO calendar date "YYYY-MM-DD" (non-alpha Format literals only — safe
// under the fork's adjacent-alpha corruption rule). Used for sidecar
// watermarks: ISO strings compare lexicographically = chronologically.
String FFISODate(Time t);

// Strict ISO parse: exactly ten characters, dashes at positions 4 and 7,
// digits elsewhere, real-calendar validation via the leap-year rule
// (rejects 2019-02-29, 2020-04-31, loose "2020-1-1", month 00/13). Surrounding
// whitespace trims. On success fills a midnight Time(yyyy, mm, dd).
bool FFParseISODate(const String& iso, Time& out);

// Plans the backfill: anchors stepping exactly 7 days from 'from' while the
// anchor start ≤ 'to' (a window starting exactly at 'to' IS included).
// Hard cap 2000 windows (~38 years — far beyond FF's fullRange depth, guards
// typo'd ranges against runaway multi-day runs); inverted range yields 0.
// Returns the window count and fills anchors_out (cleared first).
int FFBackfillPlan(Time from, Time to, Vector<String>& anchors_out);

// Sidecar state-line parser: "<originISO> <watermarkISO>". Both halves must
// be valid strict ISO dates (halves are whitespace-trimmed, so a stray extra
// space degrades harmlessly). Any malformed shape — including the legacy v1
// bare-watermark form — returns false, which callers MUST treat as "no state":
// a forced full refetch is always safe (idempotent ingest), while a guessed
// watermark could silently skip never-fetched territory. The origin half
// exists because the watermark is only meaningful for the SAME tiling origin:
// extending history backwards with a different start date must NOT be skipped
// just because those dates are chronologically below an old watermark.
bool FFParseBackfillState(const String& line, String& origin_out, String& watermark_out);

#endif