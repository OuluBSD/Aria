#ifndef _Aria_FFSoloDetail_h_
#define _Aria_FFSoloDetail_h_

// Pure helpers for the T4 solo-event detail dataset (/calendar/<ebaseId>-<slug>).
// No browser involvement: input is the raw whitespace-collapsed text / href the
// solo-page extractor collected, output is typed fields for ForexSoloSnapshot.
// Layout verified live 2026-12-24 (survey §4 probe rounds 1-2, US Core PCE
// High sample and AU private-sector-credit sample):
//   Specs rows          : ".broker-profile__row" DIVs reading "Label: value"
//                         (same class the spreads pages reuse), collected in
//                         document order after the "Specs" category divider.
//   News rows           : ".news-block__item" text carrying pipe-separated tail
//                         segments — "<headline> From <source> | <dateText>"
//                         and, on FF-native entries, "| <N> comm…" appended.
//   News hrefs          : "/news/<numericId>-<slug>" (plus "/hit" tracker
//                         siblings that must NOT parse as stories).
//   Related Events hrefs: "/calendar?day=<mon><dd>.<yyyy>#detail=<eventId>".

// Splits one Specs row at the FIRST colon into trimmed label/value. Returns
// false when no colon exists or the label side is empty (junk must fail
// cleanly rather than poisoning the specs map).
bool FFSplitSpecRow(const String& raw, String& label, String& value);

// Parses one rendered news row's collapsed text. Splits at '|' boundaries and
// trims each segment: segment 1 -> title_source (headline + any "From src"
// suffix), segment 2 -> date_text ("Dec 21, 2026", "25 hr ago"), segment 3 ->
// comments count taken ONLY when its leading character run is digits
// (character-wise validation BEFORE any scan; this fork's ScanDouble is not
// reliable on garbage — see repo CI history). Missing/garbage comments stay
// -1. Returns true when at least one non-empty segment parsed.
bool FFParseNewsRow(const String& raw, String& title_source, String& date_text, int& comments);

// Parses a news item href containing "/news/<digits>-<slug>" into id and slug
// (absolute URLs work too — the marker is located by substring). Returns false
// when no "/news/" marker is present ("/hit" trackers, plain anchors). When the
// id run is not pure digits the call still succeeds with news_id = -1.
bool FFParseNewsUrl(const String& href, int& news_id, String& slug);

// Parses a Related Events href ("/calendar?day=<…>#detail=<eventId>"). Requires
// a parsable "#detail=<digits>" anchor (that is the related event's identity);
// day_str receives the raw ?day= value when present, empty otherwise. Returns
// false when no usable #detail= anchor exists.
bool FFParseRelatedHref(const String& href, String& day_str, int& detail_id);

#endif