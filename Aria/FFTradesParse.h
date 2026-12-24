#ifndef _Aria_FFTradesParse_h_
#define _Aria_FFTradesParse_h_

// Pure helpers for parsing /trades activity rows. No browser/Navigator
// involvement: input is the raw cell text the extractor script collected,
// output is typed fields for ForexTrade. Row layout verified live on
// 2026-12-24:
//   overview cell : "SYMBOL SIDE [~ ]PRICE" — the symbol may contain spaces
//                   ("Jump 75 Index"), prices use comma thousands separators
//                   ("1,564.6", "48,510.78"), "~" marks an approximate price.
//   info cell     : <a> status ("Opened Long", "Closed Short", "Scaled In",
//                   "Scaled Out") + span.nowrap time-ago ("< 1 min ago",
//                   "~5 mins ago", "2 hours ago").
//   return cell   : mark-to-market percent ("0.0%", "-0.3%").
//   pips cell     : result in pips ("na" or a number).

// Splits an overview string anchored at the right edge into symbol and price
// text. Returns false when the shape does not match (caller keeps the raw
// text instead of guessing).
bool FFSplitTradeOverview(const String& text, String& symbol, String& price_str);

// Scans a price with thousands commas removed ("1,564.6" -> 1564.6).
// Strings without any digit yield 0 by explicit guard (ScanDouble's own
// failure value is not reliably zero in this U++ fork).
double FFScanCommaPrice(const String& s);

// Converts a time-ago phrase to whole minutes: "7 min ago" -> 7,
// "< 1 min ago" -> 0 (strictly under one minute), "2 hours ago" -> 120,
// "3 days ago" -> 4320, sub-minute units round down to 0. Returns -1 when
// no number and no known unit are present.
int FFParseTimeAgoMinutes(const String& s);

#endif