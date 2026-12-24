#ifndef _Aria_FFSpreadsParse_h_
#define _Aria_FFSpreadsParse_h_

// Pure helpers for the D13 broker-spread dataset (/brokers/<country>/spreads).
// No browser involvement: input is the raw cell text the extractor collected,
// output is typed fields for BrokerSpread. Cell layout verified live on
// 2026-12-24 (Finland page):
//   spread cells : "<pips>\n+$<commission-addon>" (e.g. "0.6\n+$3",
//                  "$0.20\n+$2.50"), optionally just "<pips>" with no add-on,
//                  and Gold/USD spreads are dollar-denominated ("$0.20").
//   Non-spread junk ("no", "", "[source]" remnants) must parse as failure.

// The fixed 10-pair spread column set in page order (verified against the
// Finland page header row; the same set repeats on every country page).
Vector<String> FFSpreadPairNames();

// Parses one spread cell. Splits the commission add-off at "+$", validates
// both halves character-wise BEFORE handing them to ScanDouble (this fork's
// ScanDouble does not reliably return 0 on garbage — see repo CI history),
// and strips '$'/',' decorations. Returns false when no parsable pip number
// is present; hasAddon reports whether a "+$..." add-on existed.
bool FFParseSpreadCell(const String& raw, double& pips, double& addon, bool& hasAddon);

#endif