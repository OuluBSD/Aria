#include "Aria.h"

NAMESPACE_UPP

bool FFSplitTradeOverview(const String& text, String& symbol, String& price_str) {
	symbol.Clear();
	price_str.Clear();
	
	// Split on single spaces; drop empty tokens defensively even though the
	// extractor script already collapsed whitespace runs.
	Vector<String> tokens = Split(TrimBoth(text), ' ');
	Vector<String> clean;
	for(int i = 0; i < tokens.GetCount(); i++)
		if(!tokens[i].IsEmpty())
			clean.Add(tokens[i]);
	if(clean.GetCount() < 3)
		return false;
	
	// Right-anchored price token: digits with optional '.' / ',' separators,
	// optionally prefixed by a standalone '~' approximate-price marker whose
	// tilde may also be glued to the number.
	String price = clean[clean.GetCount() - 1];
	if(price.StartsWith("~"))
		price = price.Mid(1);
	bool digit = false;
	bool price_ok = !price.IsEmpty();
	for(int i = 0; i < price.GetCount(); i++) {
		char c = price[i];
		if(c >= '0' && c <= '9')
			digit = true;
		else if(c != '.' && c != ',') {
			price_ok = false;
			break;
		}
	}
	if(!price_ok || !digit)
		return false;
	
	// Side keyword sits immediately left of the price (with an optional
	// standalone "~" between). Compare case-insensitively through the WString
	// round trip (repo convention: per-byte tolower() is unsafe on UTF-8).
	int side_idx = clean.GetCount() - 2;
	if(clean[side_idx] == "~")
		side_idx--;
	if(side_idx < 1)
		return false;
	String side = ToLower(clean[side_idx].ToWString()).ToString();
	if(side != "buy" && side != "sell")
		return false;
	
	String sym;
	for(int i = 0; i < side_idx; i++) {
		if(i > 0)
			sym << ' ';
		sym << clean[i];
	}
	if(sym.IsEmpty())
		return false;
	
	symbol = sym;
	price_str = price;
	return true;
}

double FFScanCommaPrice(const String& s) {
	String t = s;
	t.Replace(",", "");
	// ScanDouble's own failure value is not reliably zero in this U++ fork
	// (CI caught "na" tripping an ==0 assertion, 2026-12-24), so the contract
	// "no parseable number -> 0" is enforced here explicitly: bail out unless
	// the string actually carries a digit.
	bool digit = false;
	for(int i = 0; i < t.GetCount(); i++)
		if(t[i] >= '0' && t[i] <= '9') {
			digit = true;
			break;
		}
	return digit ? ScanDouble(t) : 0.0;
}

int FFParseTimeAgoMinutes(const String& s) {
	String t = TrimBoth(s);
	if(t.StartsWith("<"))
		return 0; // "< 1 min ago": strictly under one minute
	
	String low = ToLower(t.ToWString()).ToString();
	
	// First digit run is the quantity.
	int num = -1;
	for(int i = 0; i < t.GetCount(); i++) {
		char c = t[i];
		if(c >= '0' && c <= '9') {
			if(num < 0)
				num = 0;
			num = num * 10 + (c - '0');
		}
		else if(num >= 0)
			break;
	}
	if(num < 0)
		return -1;
	
	// Unit detection: the tokens below are pairwise non-overlapping, order is
	// therefore irrelevant but kept largest-first for readability.
	if(low.Find("day") >= 0)
		return num * 24 * 60;
	if(low.Find("hour") >= 0 || low.Find("hr") >= 0)
		return num * 60;
	if(low.Find("min") >= 0)
		return num;
	if(low.Find("sec") >= 0)
		return 0;
	return -1;
}

END_UPP_NAMESPACE