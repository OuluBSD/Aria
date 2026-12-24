#include "Aria.h"

NAMESPACE_UPP

bool OandaValidSymbol(const String& sym) {
	String t = TrimBoth(sym);
	if(t.IsEmpty())
		return false;
	int slashes = 0;
	for(int i = 0; i < t.GetCount(); i++)
		if(t[i] == '/')
			slashes++;
	if(slashes != 1)
		return false;
	int slash = t.Find("/");
	String base = t.Mid(0, slash);
	String quote = t.Mid(slash + 1);
	// Both sides: purely alphanumeric, 1..8 chars (exotics like CNH fit; the
	// probed universe is uniformly 3/3 but headroom costs nothing).
	auto alnum_side = [](const String& s) {
		if(s.GetCount() < 1 || s.GetCount() > 8)
			return false;
		for(int i = 0; i < s.GetCount(); i++) {
			char c = s[i];
			bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
			if(!ok)
				return false;
		}
		return true;
	};
	return alnum_side(base) && alnum_side(quote);
}

bool OandaScanPrice(const String& raw, double& value) {
	String t = TrimBoth(raw);
	if(t.IsEmpty())
		return false;
	bool dot_seen = false;
	bool digit_before_dot = false;
	bool digit_after_dot = false;
	for(int i = 0; i < t.GetCount(); i++) {
		char c = t[i];
		if(c >= '0' && c <= '9') {
			if(dot_seen)
				digit_after_dot = true;
			else
				digit_before_dot = true;
			continue;
		}
		if(c == '.' && !dot_seen) {
			dot_seen = true;
			continue;
		}
		return false; // space / sign / comma / letters poison the row
	}
	if(!digit_before_dot)
		return false;              // ".5" and bare "." have no leading digits
	if(dot_seen && !digit_after_dot)
		return false;              // "1." trailing dot rejected
	value = ScanDouble(t.Begin());
	return value > 0.0 && value < 1e9; // zero = placeholder, huge = junk
}

bool OandaParseRate(const String& symbol, const String& bid, const String& ask,
                    String& sym_out, double& bid_out, double& ask_out) {
	if(!OandaValidSymbol(symbol))
		return false;
	double b = 0, a = 0;
	if(!OandaScanPrice(bid, b) || !OandaScanPrice(ask, a))
		return false;
	sym_out = TrimBoth(symbol);
	bid_out = b;
	ask_out = a;
	return true;
}

END_UPP_NAMESPACE