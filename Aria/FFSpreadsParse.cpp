#include "Aria.h"

NAMESPACE_UPP

Vector<String> FFSpreadPairNames() {
	Vector<String> v;
	v.Add("EUR/USD");
	v.Add("GBP/USD");
	v.Add("USD/JPY");
	v.Add("USD/CHF");
	v.Add("USD/CAD");
	v.Add("AUD/USD");
	v.Add("NZD/USD");
	v.Add("GBP/JPY");
	v.Add("EUR/GBP");
	v.Add("Gold/USD");
	return v;
}

// Character-wise validator: at least one digit, nothing outside [0-9 . , $].
static bool FFNumericTokenLooksReal(const String& t) {
	if(t.IsEmpty())
		return false;
	bool digit = false;
	for(int i = 0; i < t.GetCount(); i++) {
		char c = t[i];
		if(c >= '0' && c <= '9')
			digit = true;
		else if(c != '.' && c != ',' && c != '$')
			return false;
	}
	return digit;
}

static double FFNumericTokenScan(const String& t) {
	String s = t;
	s.Replace("$", "");
	s.Replace(",", "");
	return ScanDouble(s);
}

bool FFParseSpreadCell(const String& raw, double& pips, double& addon, bool& hasAddon) {
	pips = 0;
	addon = 0;
	hasAddon = false;

	String t = TrimBoth(raw);
	if(t.IsEmpty())
		return false;

	// Everything from the first "+$" onward is the commission add-on; the
	// prefix (if any) is the pip spread. Whitespace around the join varies
	// ("0.6\n+$3" collapses to "0.6 +$3" through the extractor).
	int plus = t.Find("+$");
	String pips_part, addon_part;
	if(plus >= 0) {
		pips_part = t.Mid(0, plus);
		addon_part = t.Mid(plus + 2);
		hasAddon = true;
	}
	else {
		pips_part = t;
	}

	pips_part = TrimBoth(pips_part);
	if(!FFNumericTokenLooksReal(pips_part))
		return false;
	pips = FFNumericTokenScan(pips_part);

	if(hasAddon) {
		addon_part = TrimBoth(addon_part);
		// An add-on that fails validation degrades to "absent" rather than
		// poisoning the dataset with a garbage number.
		if(FFNumericTokenLooksReal(addon_part)) {
			addon = FFNumericTokenScan(addon_part);
		}
		else {
			hasAddon = false;
			addon = 0;
		}
	}
	return true;
}

END_UPP_NAMESPACE