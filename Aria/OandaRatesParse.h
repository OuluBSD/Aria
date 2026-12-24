#ifndef _Aria_OandaRatesParse_h_
#define _Aria_OandaRatesParse_h_

// Pure helpers for the Oanda live exchange rates dataset (T8). No browser
// involvement: the extraction JS ships RAW textContent strings (whitespace
// and commas already stripped page-side), and ALL validation happens here so
// every rule is fixture-tested in AriaCheck instead of drifting inside JS.
//
// Why textContent and never innerText (live-probed 2026-12-24, see
// tmp/t8-oanda-worklog.md): price cells render as three stacked styled divs
// ("1.07" + "06" + "2"); innerText injects layout spaces between them, so a
// naive scan reads 1.07 instead of 1.07062 — plausible-looking but WRONG.
// textContent concatenates the segments cleanly and is immune to the
// version-hashed class names (cc_live_ratesNN) rotating between deploys.
//
// The page's own API (window.liveRatesConfig.liveRatesApiUrl =
// https://labs-api.oanda.com/v2/rates) was probed and REJECTED as a source:
// it demands an instruments parameter and real-data queries never responded
// within 5 minutes, while the page itself never calls it during load (the
// rendered rates ship with the HTML). Do not retry blindly.

// Symbol validity: non-empty after trim, exactly one '/', both sides purely
// alphanumeric with 1..8 characters. Covers the whole probed universe
// (EUR/USD … XAU/USD, BTC/USD, USD/CNH) and rejects junk shapes ("<td>",
// "EURUSD", "EUR//USD", spaced-out sides, oversized runs).
bool OandaValidSymbol(const String& sym);

// Price validity: strict digit grammar — digits only, at most one '.', and a
// dot requires digits on BOTH sides (so "1.", ".5", "1.0.6" all fail); any
// other character (space, sign, comma, letters) poisons the value. The parsed
// number must lie in (0, 1e9): zero is a placeholder/closed-market artifact,
// never a tradable quote. ScanDouble only ever sees grammar-validated input
// (fork's ScanDouble is unreliable on garbage — repo CI history).
bool OandaScanPrice(const String& raw, double& value);

// Combined row parser used by the scraper ingest: validates symbol AND both
// price cells; on success fills trimmed symbol + typed bid/ask. Any failure
// rejects the whole row (partial rows never enter the dataset).
bool OandaParseRate(const String& symbol, const String& bid, const String& ask,
                    String& sym_out, double& bid_out, double& ask_out);

#endif