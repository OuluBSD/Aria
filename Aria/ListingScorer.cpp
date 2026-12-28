#include "Aria.h"
#include "ListingScorer.h"

NAMESPACE_UPP

// ============================================================================
// ListingScorer — generic vehicle-listing scoring (Seppo 2026-12-28).
//
// All parsing helpers are pure and browser-free so AriaCheck can pin them.
// Coordinates are GUESSES: the embedded table holds approximate municipal
// centroids (~5-10 km accuracy, fine for hundreds-of-km ranking). Users may
// extend or override via a JSON file {"name": [lat, lon], ...} (--places=FILE).
//
// Producer invariant: text fields are whitespace-collapsed (no raw newlines)
// so JSONL stays one record per line.
//
// Fork-safe container rules applied throughout (lessons from CI history):
//   - no String(Value) casts on possibly-numeric Values -> operator double()
//   - writes via ValueMap::Set/Add, reads via operator[] with IsNull()/
//     Is<String>() guards (missing keys yield Null, never throw)
//   - records are NEVER copied/moved: ranking works on an index order only.
// ============================================================================

namespace {

struct PlaceSeed { const char* name; double lat; double lon; };

// Approximate centroids; keys survive CS::NormalizePlaceName. Coarse rural
// guesses are deliberately few - better an unresolved 'none' than wrong km.
const PlaceSeed kPlaces[] = {
	// Southern Finland / major cities
	{ "helsinki",      60.1737, 24.9411 },
	{ "espoo",         60.2055, 24.6559 },
	{ "vantaa",        60.2936, 24.9624 },
	{ "tampere",       61.4991, 23.7856 },
	{ "turku",         60.4518, 22.2675 },
	{ "jarvenpaa",     60.4744, 25.0904 },
	{ "kerava",        60.4034, 25.1090 },
	{ "porvoo",        60.3937, 25.6647 },
	{ "hyvinkaa",      60.6135, 24.8619 },
	{ "kouvola",       60.8684, 26.7041 },
	{ "kotka",         60.4673, 26.9445 },
	{ "lappeenranta",  61.0588, 28.1889 },
	{ "imatra",        61.1857, 28.7334 },
	{ "rauma",         61.1273, 21.5042 },
	{ "pori",          61.4842, 21.7775 },
	{ "lahti",         61.5141, 25.4561 },
	{ "mikkeli",       61.6886, 27.2720 },
	{ "savonlinna",    61.8688, 28.8805 },
	// Central/western
	{ "jyvaskyla",     62.2415, 25.7486 },
	{ "seinajoki",     62.7904, 22.8404 },
	{ "kokkola",       63.8390, 23.1305 },
	{ "kalajoki",      63.0333, 22.9333 },
	{ "vaasa",         63.0960, 21.6158 },
	{ "laihia",        61.9333, 24.1667 },
	// Northern Ostrobothnia (Seppo's home area)
	{ "oulu",          65.0121, 25.4667 },
	{ "kempele",       64.8872, 25.4969 },
	{ "liminka",       64.8242, 25.3667 },
	{ "lumijoki",      64.8678, 25.1044 },
	{ "muhos",         64.8100, 25.0100 },
	{ "hailuoto",      65.0082, 24.7791 },
	{ "ii",            65.2642, 25.3933 },
	{ "pudasjarvi",    65.3611, 25.6789 },
	{ "oulainen",      64.4200, 24.8100 },
	{ "yalmonen",      64.3167, 23.8833 },
	{ "parasinen",     64.3833, 23.0167 },
	{ "pyhajoki",      64.2500, 23.4167 },
	// Other regional centers likely to appear in listings
	{ "kuopio",        62.8924, 27.6770 },
	{ "siilinjaervi",  63.2499, 27.8331 },
	{ "iisalmi",       63.5590, 27.1900 },
	{ "kiuruvesi",     63.6917, 25.3436 },
	{ "kuusamo",       65.9847, 29.1447 },
	{ "kajaani",       64.2269, 27.7291 },
	{ "rovaniemi",     66.5039, 25.7294 },
	{ "kemi",          65.7333, 24.5667 },
	{ "tornio",        65.8333, 24.1333 },
	{ "sodankyla",     67.4167, 26.6333 },
	{ "joensuu",       62.6012, 29.7638 },
	{ "lieksa",        63.3167, 30.0167 },
};

int DigitRunValue(const String& tok) {
	if (tok.GetCount() == 0 || tok.GetCount() > 4) return -1;
	int v = 0;
	for (int i = 0; i < tok.GetCount(); i++) {
		char c = tok[i];
		if (c < '0' || c > '9') return -1;
		v = v * 10 + (c - '0');
	}
	return v;
}

// Shared interpretation of 2-3 numeric components (Finnish conventions):
// 3 components -> d.m.y; 2 -> either m.yyyy or yyyy-m. Distractor numbers are
// the caller's problem (keyword windowing); these rules never guess wildly.
bool InterpretDateParts(const Vector<int>& nums, int& y, int& m, int& d) {
	y = m = d = 0;
	if (nums.GetCount() >= 3) {
		int a = nums[0], b = nums[1], c = nums[2];
		if (c < 1900 || c > 2100) return false;
		if (b < 1  || b > 12)     return false;
		if (a < 1  || a > 31)     return false;
		d = a; y = c; m = b;
		return true;
	}
	if (nums.GetCount() == 2) {
		int a = nums[0], b = nums[1];
		if (b >= 1900 && b <= 2100 && a >= 1 && a <= 12) { y = b; m = a; return true; }
		if (a >= 1900 && a <= 2100 && b >= 1 && b <= 12) { y = a; m = b; return true; }
	}
	return false;
}

// Tokenize digit runs (<=4 digits each), max `cap` groups, from a text span.
void CollectNumbers(const String& s, Vector<int>& nums, int cap) {
	String tok;
	nums.Clear();
	for (int i = 0; i <= s.GetLength(); i++) {
		char c = i < s.GetLength() ? s[i] : ' ';
		if (c >= '0' && c <= '9') { tok.Cat(c); continue; }
		if (tok.GetCount()) {
			int v = DigitRunValue(tok);
			if (v >= 0 && nums.GetCount() < cap) nums.Add(v);
			tok.Clear();
		}
	}
}

String XEsc(const String& s) {
	String r;
	for (int i = 0; i < s.GetLength(); i++) {
		char c = s[i];
		switch (c) {
			case '&':  r << "&amp;";  break;
			case '<':  r << "&lt;";   break;
			case '>':  r << "&gt;";   break;
			case '"':  r << "&quot;"; break;
			default:   r.Cat(c);      break;
		}
	}
	return r;
}

// Defensive readers over parsed records (missing key -> Null -> defaults).
Value RecGet(ValueMap& rec, const char* key) {
	return rec[String(key)]; // U++ Map semantics: absent key yields Null Value
}

bool RecHasNumber(ValueMap& rec, const char* key, double& out) {
	Value v = RecGet(rec, key);
	if (v.IsNull()) return false;
	if (v.Is<String>()) {
		String s = (String)v;
		s.Replace(" ", "");
		if (s.IsEmpty()) return false;
		out = ScanDouble(s);
		return true;
	}
	out = (double)v; // INT_V / DOUBLE_V safe cast (never String() on numbers!)
	return true;
}

String RecGetString(ValueMap& rec, const char* key) {
	Value v = RecGet(rec, key);
	return v.Is<String>() ? (String)v : String();
}

double ScoreOf(ValueMap& rec, const char* key) {
	Value v = RecGet(rec, key);
	return v.IsNull() ? -1.0 : (double)v;
}

} // namespace

// ---------------------------------------------------------------- public CS --

String CS::NormalizePlaceName(const String& s) {
	// Fold Finnish diacritics (UTF-8 pairs), drop separators, collapse spaces.
	String folded;
	for (int i = 0; i < s.GetLength(); ) {
		unsigned char b = (unsigned char)s[i];
		if (b == 0xC3 && i + 1 < s.GetLength()) {
			unsigned char b2 = (unsigned char)s[i + 1];
			if (b2 == 0xA4 || b2 == 0x84) { folded.Cat('a'); i += 2; continue; } // ä/Ä
			if (b2 == 0xB6 || b2 == 0x96) { folded.Cat('o'); i += 2; continue; } // ö/Ö
			if (b2 == 0xA5 || b2 == 0x85) { folded.Cat('a'); i += 2; continue; } // å/Å
			i += 2; continue; // other accented letters: drop the mark silently
		}
		if (b >= 'A' && b <= 'Z') { folded.Cat(char(b - 'A' + 'a')); i++; continue; }
		if ((b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == ' ' || b == '-' || b == '.') {
			folded.Cat((char)b); i++; continue;
		}
		i++;
	}
	String out;
	bool prev_space = true;
	for (int i = 0; i < folded.GetLength(); i++) {
		char c = folded[i];
		if (c == '.' || c == '-') c = ' ';
		if (c == ' ') {
			if (!prev_space) { out.Cat(' '); prev_space = true; }
		}
		else { out.Cat(c); prev_space = false; }
	}
	return TrimBoth(out);
}

bool CS::ResolvePlace(const String& locality, double& lat, double& lon,
                      const String& places_override_file) {
	lat = lon = 0;
	String needle = NormalizePlaceName(locality);
	if (needle.IsEmpty()) return false;

	// User override file wins (extensibility + corrections). Probed by both
	// the normalized needle and the raw locality spelling - no key iteration.
	if (!places_override_file.IsEmpty() && FileExists(places_override_file)) {
		String txt = LoadFile(places_override_file);
		Value pv = ParseJSON(txt.Begin());
		if (pv.Is<ValueMap>()) {
			ValueMap pm = pv;
			String raw_lower = ToLower(TrimBoth(locality));
			Vector<String> probes;
			probes.Add(needle);
			probes.Add(raw_lower);
			for (int p = 0; p < probes.GetCount(); p++) {
				Value coord = pm[probes[p]];
				if (coord.IsNull() || !coord.Is<ValueArray>()) continue;
				ValueArray arr = coord;
				if (arr.GetCount() != 2) continue;
				lat = (double)arr[0];
				lon = (double)arr[1];
				if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) return true;
				lat = lon = 0;
			}
		}
	}

	for (const auto& p : kPlaces) {
		if (needle == p.name) { lat = p.lat; lon = p.lon; return true; }
	}
	// Tolerate "oulu naapurikunnat"-style suffixes: match on first word.
	int sp = needle.Find(' ');
	String first_word = sp < 0 ? needle : needle.Left(sp);
	if (!first_word.IsEmpty()) {
		for (const auto& p : kPlaces) {
			if (first_word == p.name) { lat = p.lat; lon = p.lon; return true; }
		}
	}
	return false;
}

double CS::HaversineKm(double lat1, double lon1, double lat2, double lon2) {
	const double R = 6371.0088;
	const double d2r = M_PI / 180.0;
	double ph1 = lat1 * d2r, ph2 = lat2 * d2r;
	double dp = ph2 - ph1, dl = (lon2 - lon1) * d2r;
	double a = pow(sin(dp / 2), 2) + cos(ph1) * cos(ph2) * pow(sin(dl / 2), 2);
	return 2 * R * atan2(sqrt(a), sqrt(1 - a));
}

bool CS::ParseInspectionDate(const String& s, int& y, int& m, int& d) {
	y = m = d = 0;
	Vector<int> nums;
	CollectNumbers(s, nums, 3);
	return InterpretDateParts(nums, y, m, d);
}

bool CS::FindInspectionDateInText(const String& text, int& y, int& m, int& d) {
	String lower = ToLower(text);
	y = m = d = 0;
	int from = 0;
	while (true) {
		int idx = lower.Find("katsast", from);
		if (idx < 0) break;
		// Numeric window right after the keyword phrase.
		int wlen = text.GetLength() - idx;
		if (wlen > 60) wlen = 60;
		String window = text.Mid(idx, wlen);
		Vector<int> nums;
		CollectNumbers(window, nums, 3);
		if (InterpretDateParts(nums, y, m, d)) return true;
		// Retry dropping a leading distractor number (e.g. price before date).
		if (nums.GetCount() >= 3) {
			Vector<int> rest;
			for (int i = 1; i < nums.GetCount(); i++) rest.Add(nums[i]);
			if (InterpretDateParts(rest, y, m, d)) return true;
		}
		from = idx + 8;
	}
	return false;
}

double CS::DistanceScore(double km, double radius_km) {
	if (radius_km <= 0 || km < 0) return 0;
	double s = 1.0 - km / radius_km;
	if (s < 0) s = 0;
	if (s > 1) s = 1;
	return s;
}

double CS::KatsastusScore(int last_y, int last_m, int now_y, int now_m) {
	if (last_y < 1900 || last_m < 1 || last_m > 12) return 0;
	// Finnish passenger-car cycle heuristic: re-inspection due 24 months after
	// the latest pass. Freshly inspected -> ~1.0; due-imminent -> ~0; overdue -> 0.
	int last_idx = last_y * 12 + (last_m - 1);
	int next_due = last_idx + 24;
	int now_idx  = now_y * 12 + (now_m - 1);
	int remaining = next_due - now_idx;
	if (remaining <= 0) return 0;
	double s = (double)remaining / 24.0;
	return s > 1.0 ? 1.0 : s;
}

double CS::SpeeduinoScore(const String& make, int year) {
	String mk = ToLower(make);
	if (mk.Find("honda") >= 0 && year >= 1995 && year <= 2005) return 1.0;
	if (mk.Find("lada") >= 0) return (year >= 1995 && year <= 2005) ? 0.95 : 0.90;
	if (year >= 1995 && year <= 2005) return 0.70; // simpler-ECU era band
	if (year > 0 && year < 1995)      return 0.50; // pre-ECU/carb-era simplicity
	if (year > 2005 && year <= 2012)  return 0.25; // CAN/immobilizer complexity
	if (year > 2012)                  return 0.05; // effectively impractical
	return 0.30; // unknown year: neutral-low guess
}

double CS::RustGuessScore(const String& notes_text, String& quality) {
	quality = "guess";
	if (TrimBoth(notes_text).IsEmpty()) { quality = "no-text"; return 0.5; }
	String t = ToLower(notes_text);
	// NOTE: UTF-8 bytes for a-diaeresis (0xC3 0xA4) - plain "\xe4" would be
	// Latin-1 and could never match lowercased Finnish text.
	static const char* kPos[] = { "gara", "sis\xc3\xa4kat", "katoks", "everst" };
	static const char* kNeg[] = { "ruoste", "pohje", "hitsattiin" };
	int pos_hits = 0, neg_hits = 0;
	for (const auto* p : kPos) if (t.Find(p) >= 0) pos_hits++;
	for (const auto* n : kNeg) if (t.Find(n) >= 0) neg_hits++;
	double s = 0.5 + 0.25 * (pos_hits < 2 ? pos_hits : 2) - 0.25 * neg_hits;
	if (s < 0) s = 0;
	if (s > 1) s = 1;
	return s;
}

int CS::EngineSwapState(const String& notes_text) {
	if (TrimBoth(notes_text).IsEmpty()) return 0;
	String t = ToLower(notes_text);
	// Originality statements first: "alkuperainen moottori" / "... alkuperainen".
	static const char* kOrig[] = {
		"alkuper\xc3\xa4inen moottori",   // alkuperäinen moottori
		"moottori alkuper\xc3\xa4inen",   // moottori alkuperäinen
		"alkuper\xc3\xa4iset moottor",    // alkuperäiset moottori(t)
	};
	for (const auto* p : kOrig) if (t.Find(p) >= 0) return -1;
	// Swap claims: a claim phrase within a small window of any "moottori"
	// mention, minus negations in either direction ("ei vaihdettua moottoria",
	// "moottoria ei olla vaihdettu"). Phrases chosen to avoid homographs like
	// "vaihteenvaihto" (bare "vaihto" would false-positive there).
	static const char* kClaimKw[] = { "vaihdet", "uusi moottori", "moottorivaihto" };
	int from = 0;
	while (true) {
		int i = t.Find("moottori", from);
		if (i < 0) break;
		int w0 = i - 35; if (w0 < 0) w0 = 0;
		int wlen = t.GetLength() - w0;
		if (wlen > 85) wlen = 85;
		String win = t.Mid(w0, wlen);
		int mi = i - w0;                    // offset of the mention inside win
		int pre0 = i - 16; if (pre0 < 0) pre0 = 0;
		bool negated_pre = t.Mid(pre0, i - pre0).Find("ei ") >= 0;
		for (const auto* kw : kClaimKw) {
			int ki = win.Find(kw, 0);
			while (ki >= 0) {
				bool neg = negated_pre;
				if (!neg && ki > mi) {      // claim AFTER the mention
					String seg = win.Mid(mi, ki - mi);
					if (seg.Find("ei ") >= 0) neg = true;
				}
				if (!neg) return 1;
				ki = win.Find(kw, ki + 2);
			}
		}
		from = i + 8;
	}
	return 0;
}

double CS::KmAgeScore(int km, int year, int now_y, int swap_state) {
	if (km <= 0 || year < 1900) return 0.5; // callers guard; defensive neutral
	int age = now_y - year;
	if (age < 1) age = 1;
	double kpy = km / (double)age;
	// Usage-rate view: full marks up to 12k km/yr, zero at 30k km/yr.
	double band = kpy <= 12000.0 ? 1.0 : 1.0 - (kpy - 12000.0) / 18000.0;
	if (band < 0) band = 0;
	if (band > 1) band = 1;
	// Absolute-mileage view (Seppo 2026-12-28): 50-200k is the target range;
	// deteriorate much harder over 200k regardless of age. Low km (<50k)
	// carries a mild 0.9 plateau (idle-car caution) until ruled otherwise.
	double absv;
	if (km <= 50000)       absv = 0.90;
	else if (km <= 200000) absv = 1.00;
	else {
		static const int    ak[] = { 200000, 250000, 300000, 350000, 400000, 500000 };
		static const double av[] = {  1.00,   0.70,   0.45,   0.30,   0.15,   0.08 };
		const int NA = sizeof(ak) / sizeof(ak[0]);
		if (km >= ak[NA - 1]) absv = 0.03;
		else {
			int seg = 0;
			while (seg < NA - 1 && km >= ak[seg + 1]) seg++;
			double span = ak[seg + 1] - ak[seg];
			double t = span > 0 ? (km - ak[seg]) / (double)span : 0;
			absv = av[seg] + t * (av[seg + 1] - av[seg]);
		}
	}
	// Stricter of the two views wins.
	double base = band < absv ? band : absv;
	if (swap_state == 1) {
		// Claimed fresh engine resets the wear clock: lift the floor, but
		// mega-mileage chassis still caps out.
		if (km > 400000) { if (base > 0.30) base = 0.30; }
		else if (base < 0.75) base = 0.75;
	}
	return base;
}

double CS::ConditionTextScore(const String& notes_text, String& matched) {
	matched.Clear();
	if (TrimBoth(notes_text).IsEmpty()) return 0.5;
	String t = ToLower(notes_text);
	// Vocabulary measured against the real 2026-12 corpus: these stems
	// actually occur (ruoste x425, kolah-dus x9, reik x44, kahdet renkaat
	// x200...); negations ("ei vuotaa/vuotoa/ruostetta") are skipped.
	static const char* kNeg[] = { "kolah", "kolisi", "kilise", "vuotaa", "vuoto",
	                             "savuta", "ylikuumen", "rista", "heittele",
	                             "jousitu", "ruoste", "reik" };
	static const char* kPos[] = { "huollet", "huoltokirja", "talvirenkaat",
	                              "kausi renkaat", "kahdet renkaat", "2 renk",
	                              "siisti" };
	Vector<String> fired_neg, fired_pos;
	for (const auto* n : kNeg) {
		int from = 0; bool hit = false;
		while (true) {
			int i = t.Find(n, from);
			if (i < 0) break;
			// Filter homograph compounds: "ristikko/rista-atlas"-style words.
			bool filtered = false;
			if (String(n) == "rista") {
				int after = i + 4;
				int nlen = t.GetLength() - after;
				if (nlen > 4) nlen = 4;
				String nxt = t.Mid(after, nlen);
				if (nxt.Find("ikko") >= 0 || nxt.Find("aita") >= 0) filtered = true;
			}
			// Negation scan: up to 10 chars before the hit for "ei ".
			int p0 = i - 10; if (p0 < 0) p0 = 0;
			String pre = t.Mid(p0, i - p0);
			if (pre.Find("ei ") >= 0) filtered = true;
			if (!filtered) { hit = true; break; }
			from = i + 2;
		}
		if (hit && FindIndex(fired_neg, String(n)) < 0) fired_neg.Add(String(n));
	}
	for (const auto* p : kPos) {
		String ps(p);
		if (t.Find(ps) >= 0 && FindIndex(fired_pos, ps) < 0) fired_pos.Add(ps);
	}
	if (fired_neg.GetCount()) {
		String s = "R:";
		for (int i = 0; i < fired_neg.GetCount(); i++) { if (i) s << ","; s << fired_neg[i]; }
		matched = s;
	}
	if (fired_pos.GetCount()) {
		if (!matched.IsEmpty()) matched << " ";
		matched << "P:";
		for (int i = 0; i < fired_pos.GetCount(); i++) { if (i) matched << ","; matched << fired_pos[i]; }
	}
	int n_red  = fired_neg.GetCount() > 4 ? 4 : fired_neg.GetCount();
	int n_pos  = fired_pos.GetCount() > 3 ? 3 : fired_pos.GetCount();
	double s = 0.5 - 0.12 * n_red + 0.08 * n_pos;
	if (s < 0) s = 0;
	if (s > 1) s = 1;
	return s;
}

namespace {
	struct CurbKgEntry { const char* make; const char* model; int kg; };
	const CurbKgEntry kCurbTable[] = {
		{ "honda", "accord", 1450 }, { "honda", "civic", 1250 },
		{ "honda", "cr-v", 1550 },   { "honda", "fr-v", 1400 },
		{ "volvo", "v70", 1520 },    { "volvo", "s60", 1400 },
		{ "volvo", "s80", 1520 },    { "volvo", "s90", 1600 },
		{ "volvo", "xc60", 1750 },   { "volvo", "v40", 1350 },
		{ "volvo", "850", 1450 },    { "volvo", "940", 1400 },
		{ "volkswagen", "golf", 1250 }, { "volkswagen", "passat", 1450 },
		{ "volkswagen", "polo", 1100 }, { "volkswagen", "touran", 1350 },
		{ "volkswagen", "sharan", 1650 }, { "volkswagen", "tiguan", 1600 },
		{ "volkswagen", "bora", 1250 },  { "volkswagen", "caddy", 1500 },
		{ "vw", "golf", 1250 }, { "vw", "passat", 1450 }, { "vw", "polo", 1100 },
		{ "ford", "mondeo", 1500 }, { "ford", "focus", 1300 },
		{ "ford", "fiesta", 1150 }, { "ford", "ka", 1050 },
		{ "opel", "astra", 1300 }, { "opel", "vectra", 1400 },
		{ "opel", "corsa", 1100 }, { "opel", "meriva", 1250 },
		{ "opel", "insignia", 1600 },
		{ "nissan", "almera", 1150 }, { "nissan", "qashqai", 1400 },
		{ "nissan", "juke", 1350 }, { "nissan", "micra", 1050 },
		{ "toyota", "corolla", 1250 }, { "toyota", "avensis", 1400 },
		{ "toyota", "yaris", 1100 }, { "toyota", "rav4", 1600 },
		{ "toyota", "auris", 1300 }, { "toyota", "starlet", 950 },
		{ "mazda", "3", 1300 }, { "mazda", "6", 1400 },
		{ "skoda", "octavia", 1350 }, { "skoda", "fabia", 1100 },
		{ "skoda", "superba", 1500 }, { "skoda", "roomster", 1650 },
		{ "peugeot", "206", 1100 }, { "peugeot", "207", 1150 },
		{ "peugeot", "307", 1300 }, { "peugeot", "308", 1350 },
		{ "peugeot", "406", 1400 }, { "peugeot", "407", 1500 },
		{ "renault", "megane", 1300 }, { "renault", "captur", 1400 },
		{ "renault", "clio", 1100 }, { "renault", "laguna", 1400 },
		{ "audi", "a4", 1400 }, { "audi", "a6", 1550 },
		{ "kia", "ceed", 1250 }, { "kia", "carens", 1450 },
		{ "hyundai", "i30", 1250 }, { "hyundai", "sonata", 1450 },
		{ "hyundai", "getz", 1050 }, { "subaru", "forester", 1450 },
		{ "subaru", "impreza", 1300 },
		{ "saab", "9-3", 1400 }, { "saab", "9-5", 1500 }, { "saab", "900", 1350 },
		{ "lada", "samara", 1000 }, { "lada", "niva", 1400 },
		{ "daihatsu", "sirion", 950 },
		{ "fiat", "panda", 950 }, { "fiat", "punto", 1050 },
		{ "citroen", "c3", 1100 }, { "citroen", "berlingo", 1300 },
		{ "suzuki", "swift", 950 }, { "mitsubishi", "carisma", 1250 },
	};
}

int CS::EstimateCurbKg(const String& brand, const String& model) {
	String lb = ToLower(brand), lm = ToLower(model);
	if (lb.IsEmpty()) return 0;
	for (const auto& e : kCurbTable) {
		if (lb.Find(e.make) < 0) continue;
		if (lm.IsEmpty() || e.model[0] == 0 || lm.Find(e.model) >= 0) return e.kg;
	}
	return 0;
}

double CS::PowerWeightScore(double disp_l, int curb_kg_est) {
	if (disp_l <= 0) return 0.5;
	double disp_comp = (disp_l - 0.8) / 1.6;         // 0.8 l -> 0, 2.4 l+ -> 1
	if (disp_comp < 0) disp_comp = 0;
	if (disp_comp > 1) disp_comp = 1;
	double w_comp = 0.5;                              // unknown weight: neutral
	if (curb_kg_est > 0) {
		w_comp = (1500.0 - curb_kg_est) / 500.0;      // 1000 kg -> 1, 1500+ -> 0
		if (w_comp < 0) w_comp = 0;
		if (w_comp > 1) w_comp = 1;
	}
	return 0.55 * disp_comp + 0.45 * w_comp;
}

int CS::LeimaEvidence(const String& text, int& y, int& m, int& d) {
	y = m = d = 0;
	String t = ToLower(text);
	if (t.Find("leima") < 0) return 0;
	// Distant explicit no-stamp markers.
	static const char* kGlobalNeg[] = { "ei leima", "leimaton", "ilman leimaa" };
	for (const auto* p : kGlobalNeg)
		if (t.Find(p) >= 0) return -1;
	// Per-mention window analysis. Expired/needs-work vocabulary anywhere near
	// a mention vetoes evidence (the real corpus is full of "leima ON MENNY
	// jo umpeen"-style interleavings that fixed phrases would miss); a
	// parseable date becomes dated evidence; validity phrases become claims.
	static const char* kWindowNeg[] = {
		"umpeen", "menny", "loppunut", "vanhentunut", "puuttuu",
		"tarvits", "vaati", "korjattav"
	};
	static const char* kClaimP[] = {
		"kuukauden leima", "vuoden leima", "leima asti", "uusi leima",
		"uudet leimat", "leima uus", "leimassa", "voimassa leima"
	};
	bool claim_found = false;
	int from = 0;
	while (true) {
		int i = t.Find("leima", from);
		if (i < 0) break;
		int w0 = i - 20; if (w0 < 0) w0 = 0;
		int wlen = t.GetLength() - w0;
		if (wlen > 90) wlen = 90;
		String win = t.Mid(w0, wlen);
		for (const auto* p : kWindowNeg)
			if (win.Find(p) >= 0) return -1; // conservative: any veto kills evidence
		Vector<int> nums;
		CollectNumbers(win, nums, 3);
		if (InterpretDateParts(nums, y, m, d)) return 2;
		for (const auto* p : kClaimP)
			if (win.Find(p) >= 0) { claim_found = true; break; }
		from = i + 5;
	}
	return claim_found ? 1 : 0; // ambiguous mentions leave the gate untouched
}

double CS::FuelScore(const String& fuel_type) {
	String f = ToLower(fuel_type);
	if (TrimBoth(f).IsEmpty()) return -1;
	// UTF-8 ä = \xc3\xa4, ö = \xc3\xb6 (single Latin-1 bytes would never
	// match real Finnish text - same trap as the old RustGuessScore bug).
	String sakhko = "s\xc3\xa4hk\xc3\xb6"; // "sähkö"
	bool hybrid = f.Find(sakhko) >= 0;
	if (f.Find("bensiini") >= 0) return hybrid ? 0.75 : 1.0;
	if (hybrid)                  return 0.70;              // BEV
	if (f.Find("diesel") >= 0)   return 0.35;              // Seppo ruling: tax + low mileage
	if (f.Find("kaasu") >= 0)    return 0.60;              // LPG/methane/ethanol families
	return 0.50;                                          // unrecognized type: neutral
}

double CS::SleepScore(const String& korimalli, const String& extra_text) {
	String b = ToLower(korimalli);
	if (TrimBoth(b).IsEmpty()) return -1; // unknown body -> component drops out
	String txt = b + " " + ToLower(extra_text);
	// Bed shapes explicitly ruled out by Seppo 2026-12-28.
	if (b.Find("avolava") >= 0 || b.Find("erilliskori") >= 0 || b.Find("erillis kori") >= 0)
		return 0.15;
	if (b.Find("farmari") >= 0) return 0.95;
	double base = -1;
	if (b.Find("tila-auto") >= 0)                 base = 0.85;
	else if (b.Find("jatko-ohjaamo") >= 0)        base = 0.70;
	else if (b.Find("maastoauto") >= 0 || b.Find("suv") >= 0) base = 0.80;
	else if (b.Find("pakettiauto") >= 0 || b.Find("kuorma-auto") >= 0) base = 0.70;
	if (base >= 0) {
		// Size modifiers for commercial bodies. PROVISIONAL order from
		// Seppo's 2026-12-28 message (korkea not great; puolipitkä best):
		// pending his explicit ranking confirmation.
		double adj = 0;
		if (txt.Find("korkea") >= 0)      adj -= 0.20;
		if (txt.Find("puolipitk") >= 0)   adj += 0.15;
		if (txt.Find("matala") >= 0)      adj += 0.10;
		if (txt.Find("pitk") >= 0 && txt.Find("puolipitk") < 0) adj += 0.05; // "pitkä" holds an ä
		base += adj;
		if (base < 0) base = 0;
		if (base > 1) base = 1;
		return base;
	}
	if (b.Find("avoauto") >= 0) return 0.10;
	if (b.Find("coupe") >= 0)   return 0.30;
	return 0.40; // sedan / viistoperä / baseline passenger shapes
}

// ------------------------------------------------------- record-level logic --

void CS::ScoreRecord(ValueMap& rec, const ListingScorerConfig& cfg, int now_y, int now_m) {
	// --- not-roadworthy declaration: hard zero (Seppo ruling 2026-12-28) ---
	// The site badge "Ei tieliikennekelpoinen" outranks ANY positive evidence
	// on the page (spec-box inspection dates included): overall 0, excluded.
	if (ToLower(RecGetString(rec, "road_worthy_badge")).Find("ei tieliikenne") >= 0) {
		rec.Set("not_roadworthy", 1);
		rec.Set("excluded", 1);
		rec.Set("exclude_reason", String("not-roadworthy"));
		rec.Set("score_overall", 0.0);
		return;
	}
	// --- coordinates: explicit lat/lon in record, else locality resolution ---
	rec.Set("coords_source", String("none"));
	double lat = 0, lon = 0;
	bool have = false;
	if (RecHasNumber(rec, "lat", lat) && RecHasNumber(rec, "lon", lon)) {
		have = true;
		rec.Set("coords_source", String("record"));
	}
	else {
		String locality = RecGetString(rec, "locality");
		if (locality.IsEmpty()) locality = RecGetString(rec, "location");
		if (!locality.IsEmpty() && ResolvePlace(locality, lat, lon, cfg.places_override_file)) {
			have = true;
			rec.Set("coords_source", String("place-table"));
		}
	}
	if (have) { rec.Set("lat", lat); rec.Set("lon", lon); }

	// --- distance score ---
	if (cfg.distance && have && cfg.have_ref_coords) {
		double km = HaversineKm(cfg.ref_lat, cfg.ref_lon, lat, lon);
		rec.Set("distance_km", km);
		rec.Set("score_distance", DistanceScore(km, cfg.radius_km));
	}
	// else: score stays null -> drops out of the average (documented behaviour)

	// --- text sources (notes may be truncated; USP box and description carry
	//     extra truth - e.g. "Siitä vuoden leimalla" lives in unique-selling-
	//     point, not in notes_text) ---
	String src_notes = RecGetString(rec, "notes_text");
	if (src_notes.IsEmpty()) src_notes = RecGetString(rec, "description");
	String scan_text = src_notes;
	scan_text << " " << RecGetString(rec, "usp_text") << " " << RecGetString(rec, "description");

	// --- katsastettu evidence + score ---
	bool evidence = false;
	int iy = 0, im = 0, idd = 0;
	String raw = RecGetString(rec, "katsastettu_raw");
	if (!raw.IsEmpty() && ParseInspectionDate(raw, iy, im, idd)) {
		evidence = true;
		rec.Set("katsastettu_source", String("box"));
	}
	if (!evidence && !scan_text.IsEmpty() && FindInspectionDateInText(scan_text, iy, im, idd)) {
		evidence = true;
		rec.Set("katsastettu_source", String("notes"));
	}
	// Leima ruling (Seppo 2026-12-28): stamp claims count as evidence when
	// no structured/date evidence exists yet. Explicit negatives and ambiguous
	// mentions leave the gate untouched (corpus-audited bucketing).
	int ly = 0, lm = 0, ld = 0;
	int leima_state = CS::LeimaEvidence(scan_text, ly, lm, ld);
	rec.Set("leima_state", leima_state);
	if (!evidence && leima_state == 2) {
		evidence = true; iy = ly; im = lm; idd = ld;
		rec.Set("katsastettu_source", String("leima-date"));
	}
	else if (!evidence && leima_state == 1) {
		// Validity claim without a date: assume inspected half a cycle ago
		// (remaining ~18/24 -> 0.75). Documented heuristic, tunable.
		evidence = true;
		int idx = now_y * 12 + (now_m - 1) - 6;
		iy = idx / 12; im = idx % 12 + 1;
		rec.Set("katsastettu_source", String("leima-assumed"));
	}
	if (evidence) {
		rec.Set("katsastettu_evidence", 1);
		rec.Set("katsastettu_year", iy);
		rec.Set("katsastettu_month", im);
		if (idd) rec.Set("katsastettu_day", idd);
		if (cfg.katsastus)
			rec.Set("score_katsastus", KatsastusScore(iy, im, now_y, now_m));
	}
	else {
		rec.Set("katsastettu_evidence", 0);
		if (cfg.require_katsastettu) {
			rec.Set("excluded", 1);
			rec.Set("exclude_reason", String("no-inspection-evidence"));
		}
	}

	// --- speeduino-era score ---
	if (cfg.speeduino) {
		String make = RecGetString(rec, "brand");
		if (make.IsEmpty()) make = RecGetString(rec, "make");
		if (make.IsEmpty()) make = RecGetString(rec, "item_brand");
		double year = 0;
		bool have_year = RecHasNumber(rec, "year", year);
		if (!have_year) have_year = RecHasNumber(rec, "item_year_model", year);
		if (have_year)
			rec.Set("score_speeduino", SpeeduinoScore(make, int(year)));
	}

	// --- shared text source (condition + swap detection) ---
	String notes = RecGetString(rec, "notes_text");
	if (notes.IsEmpty()) notes = RecGetString(rec, "description");

	// --- engine-swap state (informational; lifts km penalty when claimed) ---
	int swap_state = CS::EngineSwapState(notes);
	rec.Set("engine_swap_state", swap_state);

	// --- legacy rust guesser (off by default since 2026-12 revamp) ---
	if (cfg.rust) {
		String quality;
		rec.Set("score_rust", RustGuessScore(notes, quality));
		rec.Set("rust_guess_quality", quality);
	}

	// --- mileage-vs-age score ---
	if (cfg.km_age) {
		double kmv = 0; bool have_km = false;
		if (RecHasNumber(rec, "mileage_km", kmv)) have_km = true;
		else if (RecHasNumber(rec, "item_mileage", kmv)) have_km = true;
		double yrv = 0; bool have_yr = false;
		if (RecHasNumber(rec, "year", yrv)) have_yr = true;
		else if (RecHasNumber(rec, "item_year_model", yrv)) have_yr = true;
		if (have_km && have_yr && kmv >= 1000 && yrv >= 1900) {
			int kmi = int(kmv), yri = int(yrv);
			int age = now_y - yri;
			if (age < 1) age = 1;
			rec.Set("km_per_year", kmi / age);
			rec.Set("score_km", CS::KmAgeScore(kmi, yri, now_y, swap_state));
		}
	}

	// --- condition text scan ---
	if (cfg.condition) {
		String matched;
		rec.Set("score_condition", CS::ConditionTextScore(notes, matched));
		rec.Set("condition_matched", matched);
	}

	// --- power-to-weight proxy (displacement vs estimated curb weight) ---
	if (cfg.power_weight) {
		double disp = 0;
		if (RecHasNumber(rec, "engine_disp_l", disp) && disp > 0) {
			String brand = RecGetString(rec, "brand");
			if (brand.IsEmpty()) brand = RecGetString(rec, "make");
			String model = RecGetString(rec, "model");
			if (model.IsEmpty()) model = RecGetString(rec, "item_variant");
			int kg = CS::EstimateCurbKg(brand, model);
			if (kg > 0) rec.Set("curb_kg_est", kg);
			rec.Set("score_power_weight", CS::PowerWeightScore(disp, kg));
		}
	}

	// --- body-shape sleeping score (Seppo's farmer target) ---
	if (cfg.sleep) {
		String body = RecGetString(rec, "korimalli");
		// Known-better overrides (Seppo rulings 2026-12-28): site body-type
		// data is wrong for these models. Keyed on brand+model tokens as
		// displayed, so sibling estates that legitimately ARE farmari stay
		// untouched (Lada 111/2104, Ford Focus wagon et al.).
		static const struct { const char* brand_sub; const char* model_sub; const char* body; } kBodyOv[] = {
			{ "lada",  "samara", "Viistoperä" }, // "NEVER farmari" - it's a hatchback
			{ "mazda", "demio",  "Viistoperä" }, // listed Farmari on nettiauto; ruled not
		};
		String ov_brand = ToLower(RecGetString(rec, "brand"));
		String ov_model = ToLower(RecGetString(rec, "model"));
		for (const auto& o : kBodyOv)
			if (ov_brand.Find(o.brand_sub) >= 0 && ov_model.Find(o.model_sub) >= 0)
				body = o.body;
		String extra = notes;
		extra << " " << RecGetString(rec, "title");
		double s = TrimBoth(body).IsEmpty() ? -1 : CS::SleepScore(body, extra);
		// Seppo ruling 2026-12-28: first-gen A-Class (W168, ~1997-2004)
		// sleeps as well as a farmari - the removable individual rear seats
		// compensate the tiny body. Site korimalli labels for this model are
		// unreliable (Farmari/Viistoperä/Sedan/Tila-auto all appear on ads),
		// so the override keys on brand+model+year instead.
		double yrv = 0;
		if (ov_brand.Find("mercedes") >= 0 && ov_model.GetLength() > 0
		    && ov_model[0] == 'a'
		    && (ov_model.GetLength() == 1 || ov_model[1] == ' ' || ov_model[1] == '-')
		    && RecHasNumber(rec, "year", yrv) && yrv >= 1997 && yrv <= 2004)
			s = CS::SleepScore("Farmari", ""); // derived, tracks any future farmari change
		if (s >= 0) rec.Set("score_sleep", s);
	}

	// --- fuel-type score (diesel ruled lower: yearly tax + low mileage) ---
	if (cfg.fuel) {
		String fuel = RecGetString(rec, "fuel");
		if (fuel.IsEmpty()) fuel = RecGetString(rec, "item_power_type");
		double fs = CS::FuelScore(fuel);
		if (fs >= 0) rec.Set("score_fuel", fs);
	}

	// --- overall = weighted mean of present component scores ---
	// Weights ruled by Seppo 2026-12-28 (sleep made dominant at his order);
	// others scaled proportionally, rounded to sum exactly 1.0.
	struct Part { const char* key; double w; };
	static const Part parts[] = {
		{ "score_distance",      0.15 },
		{ "score_katsastus",     0.07 },
		{ "score_speeduino",     0.08 },
		{ "score_km",            0.17 },
		{ "score_condition",     0.17 },
		{ "score_power_weight",  0.07 },
		{ "score_sleep",         0.25 },
		{ "score_fuel",          0.04 },
	};
	double wsum = 0, val = 0;
	for (const auto& p : parts) {
		Value v = RecGet(rec, p.key);
		if (v.IsNull()) continue;
		val  += p.w * (double)v;
		wsum += p.w;
	}
	if (wsum > 0) rec.Set("score_overall", val / wsum);
}

void CS::RankRecords(Vector<ValueMap>& recs, const ListingScorerConfig& cfg,
                     Vector<int>& order_out, int& excluded_count, String& excluded_reason) {
	order_out.Clear();
	excluded_count = 0;
	excluded_reason.Clear();
	Date now = GetSysDate();
	int n = recs.GetCount();
	Vector<int> is_excluded; // 0/1 flags, appended positionally
	for (int i = 0; i < n; i++) {
		ScoreRecord(recs[i], cfg, now.year, now.month);
		is_excluded.Add(!recs[i]["excluded"].IsNull() ? 1 : 0);
	}
	// Exclusion tally (reason strings joined, deduplicated by content).
	for (int i = 0; i < n; i++) {
		if (!is_excluded[i]) continue;
		excluded_count++;
		String why = RecGetString(recs[i], "exclude_reason");
		if (why.IsEmpty()) why = "unknown";
		if (excluded_reason.Find(why) < 0) {
			if (!excluded_reason.IsEmpty()) excluded_reason << "; ";
			excluded_reason << why;
		}
	}
	// Index insertion sort on ints only (no container element moves): kept
	// records first by score_overall desc, excluded last, original order
	// preserved within equal ranks (bubbling stops on ties - strict >).
	Vector<int> kept_order, dropped_order;
	for (int i = 0; i < n; i++) {
		if (is_excluded[i]) { dropped_order.Add(i); continue; }
		kept_order.Add(i);
		int pos = kept_order.GetCount() - 1;
		while (pos > 0) {
			double up   = ScoreOf(recs[kept_order[pos - 1]], "score_overall");
			double mine = ScoreOf(recs[kept_order[pos]],     "score_overall");
			if (up >= mine) break; // tie keeps earlier (original) order
			int tmp = kept_order[pos - 1];
			kept_order[pos - 1] = kept_order[pos];
			kept_order[pos] = tmp;
			pos--;
		}
	}
	// Kept records first (documented contract), excluded appended after.
	for (int i = 0; i < kept_order.GetCount(); i++)    order_out.Add(kept_order[i]);
	for (int i = 0; i < dropped_order.GetCount(); i++) order_out.Add(dropped_order[i]);
}

String CS::BuildReportHtml(Vector<ValueMap>& recs, const Vector<int>& order,
                           int excluded_count, const String& excluded_reason,
                           const ListingScorerConfig& cfg, const String& input_file,
                           int top_limit) {
	String ts = FormatTime(GetSysTime(), "YYYY-MM-DD HH:mm:ss");
	String html;
	html << "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"UTF-8\">\n"
	        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
	        "<title>Vehicle listing score report</title>\n<style>\n"
	        "body{font-family:'Segoe UI',Tahoma,Geneva,Verdana,sans-serif;line-height:1.5;color:#333;margin:0;background:#f9f9f9;}\n"
	        ".wrap{max-width:1500px;margin:0 auto;padding:24px;overflow-x:auto;}\n"
	        ".card{background:#fff;padding:24px;border-radius:8px;box-shadow:0 4px 6px rgba(0,0,0,0.1);}\n"
	        "h1{color:#2c3e50;border-bottom:2px solid #3498db;padding-bottom:8px;}\n"
	        ".meta{color:#7f8c8d;font-size:0.9em;}\n"
	        "table{border-collapse:collapse;width:100%;font-size:0.85em;}\n"
	        "th,td{text-align:left;padding:6px 8px;border-bottom:1px solid #ddd;vertical-align:top;}\n"
	        "th{background:#ecf0f1;}\n"
	        "tr:nth-child(even){background:#fafafa;}\n"
	        ".num{text-align:right;white-space:nowrap;}\n"
	        "a{color:#2980b9;}\n"
	        "</style>\n</head>\n<body>\n<div class=\"wrap\"><div class=\"card\">\n";
	html << "<h1>Vehicle listing score report</h1>\n";
	html << "<p class=\"meta\">Generated " << XEsc(ts) << " &middot; input: " << XEsc(input_file) << "\n"
	     << "&middot; ref: " << XEsc(cfg.ref_place) << " (" << cfg.ref_lat << "," << cfg.ref_lon << ")"
	     << " &middot; radius: " << cfg.radius_km << " km\n"
	     << "&middot; scorers (weights): km .20, condition .20, distance .18, sleep .10, "
	        "speeduino .10, power-weight .09, katsastus .08, fuel .05\n"
	     << "&middot; enabled: "
	     << (cfg.distance ? "distance " : "") << (cfg.katsastus ? "katsastus " : "")
	     << (cfg.speeduino ? "speeduino " : "") << (cfg.km_age ? "km " : "")
	     << (cfg.condition ? "condition " : "") << (cfg.power_weight ? "power-weight " : "")
	     << (cfg.sleep ? "sleep " : "") << (cfg.fuel ? "fuel " : "") << (cfg.rust ? "rust(legacy) " : "")
	     << "&middot; katsastettu required: " << (cfg.require_katsastettu ? "yes" : "no") << "</p>\n";
	html << "<p>" << order.GetCount() << " records total";
	if (excluded_count)
		html << ", " << excluded_count << " excluded (" << XEsc(excluded_reason) << ")";
	html << "</p>\n";

	html << "<table>\n<thead><tr><th>#</th><th class=\"num\">Overall</th><th class=\"num\">Dist</th>"
	     << "<th class=\"num\">Kats.</th><th class=\"num\">Speed.</th><th class=\"num\">Km</th>"
	     << "<th class=\"num\">P/W</th><th class=\"num\">Sleep</th><th class=\"num\">Fuel</th><th>Body</th>"
	     << "<th>Cond.</th><th>Engine</th>"
	     << "<th>Vehicle</th><th class=\"num\">Year</th><th class=\"num\">Price</th><th class=\"num\">Km</th>"
	     << "<th class=\"num\">Disp</th>"
	     << "<th>Locality</th><th>Katsastettu</th><th>Seller</th></tr></thead>\n<tbody>\n";
	int shown = 0;
	for (int oi = 0; oi < order.GetCount(); oi++) {
		if (top_limit > 0 && shown >= top_limit) break;
		ValueMap& r = recs[order[oi]];
		String url   = r["url"].Is<String>()   ? (String)r["url"]     : String();
		String title = r["title"].Is<String>() ? (String)r["title"]   : String();
		if (title.IsEmpty()) {
			String brand = r["brand"].Is<String>() ? (String)r["brand"] : String();
			String model = r["model"].Is<String>() ? (String)r["model"] : String();
			title = brand << " " << model;
			title = TrimBoth(title);
		}
		html << "<tr><td>" << (shown + 1) << "</td>";
		static const char* score_keys[] = { "score_overall", "score_distance", "score_katsastus",
		                                    "score_speeduino", "score_km", "score_power_weight",
		                                    "score_sleep", "score_fuel" };
		for (int k = 0; k < 8; k++) {
			Value v = r[score_keys[k]];
			if (v.IsNull()) html << "<td class=\"num\">-</td>";
			else            html << Format("<td class=\"num\">%.2f</td>", (double)v);
		}
		String body = r["korimalli"].Is<String>() ? (String)r["korimalli"] : String();
		html << "<td>" << XEsc(body) << "</td>";
		String cond_m = r["condition_matched"].Is<String>() ? (String)r["condition_matched"] : String();
		html << "<td>" << XEsc(cond_m) << "</td>";
		int sw = r["engine_swap_state"].IsNull() ? 0 : int((double)r["engine_swap_state"]);
		html << (sw == 1  ? "<td>swap claimed</td>"
		        : sw == -1 ? "<td>orig. stated</td>" : "<td>-</td>");
		html << "<td>";
		if (!url.IsEmpty()) html << "<a href=\"" << XEsc(url) << "\">" << XEsc(title.Left(60)) << "</a>";
		else               html << XEsc(title.Left(60));
		html << "</td>";
		Value yr = r["year"];
		if (yr.IsNull()) yr = r["item_year_model"];
		html << (yr.IsNull() ? "<td class=\"num\">-</td>" : Format("<td class=\"num\">%d</td>", int((double)yr)));
		Value pr = r["price_eur"];
		if (pr.IsNull()) pr = r["item_vehicle_price"];
		html << (pr.IsNull() ? "<td class=\"num\">-</td>" : Format("<td class=\"num\">%d&euro;</td>", int((double)pr)));
		Value km = r["mileage_km"];
		html << (km.IsNull() ? "<td class=\"num\">-</td>" : Format("<td class=\"num\">%d</td>", int((double)km)));
		Value disp = r["engine_disp_l"];
		if (disp.IsNull()) html << "<td class=\"num\">-</td>";
		else               html << Format("<td class=\"num\">%.1f l</td>", (double)disp);
		String loc = r["locality"].Is<String>() ? (String)r["locality"] : String();
		html << "<td>" << XEsc(loc) << "</td>";
		String kat = r["katsastettu_raw"].Is<String>() ? (String)r["katsastettu_raw"] : String();
		html << "<td>" << XEsc(kat) << "</td>";
		String seller = r["seller_type"].Is<String>() ? (String)r["seller_type"] : String();
		html << "<td>" << XEsc(seller) << "</td></tr>\n";
		shown++;
	}
	html << "</tbody>\n</table>\n";
	html << "<p class=\"meta\">" << shown << " rows shown. Scores are 0..1 guesses; overall = weighted mean "
	     << "of enabled scorers that produced a value (weights above, renormalized over present ones). "
	     << "Cond. lists fired stems (R:negative P:positive); Engine column shows only what the seller "
	     << "states. Distance uses great-circle km from approximate place centroids; curb weights are "
	     << "per-model estimates (+-10-15%).</p>\n";
	html << "</div></div>\n</body>\n</html>\n";
	return html;
}

// ------------------------------------------------------------------ config ----

ListingScorerConfig ListingScorerConfig::FromArgs(const VectorMap<String, String>& opts) {
	ListingScorerConfig cfg;
	// AMap has Get(key, default); absence yields the default cleanly.
	String score_list = opts.Get("score", "all");
	if (!score_list.IsEmpty() && score_list != "all") {
		cfg.distance = cfg.katsastus = cfg.speeduino = cfg.rust = false;
		cfg.km_age = cfg.condition = cfg.power_weight = cfg.sleep = cfg.fuel = false;
		String item;
		for (int i = 0; i <= score_list.GetLength(); i++) {
			char c = i < score_list.GetLength() ? score_list[i] : ',';
			if (c == ',') {
				item = ToLower(item);
				if (item == "distance")     cfg.distance     = true;
				if (item == "katsastus")    cfg.katsastus    = true;
				if (item == "speeduino")    cfg.speeduino    = true;
				if (item == "rust")         cfg.rust         = true; // legacy opt-in
				if (item == "km" || item == "age") cfg.km_age = true;
				if (item == "condition")    cfg.condition    = true;
				if (item == "power" || item == "pw") cfg.power_weight = true;
				if (item == "sleep" || item == "body") cfg.sleep = true;
				if (item == "fuel")           cfg.fuel          = true;
				item.Clear();
				continue;
			}
			item.Cat(c);
		}
	}
	String ref = opts.Get("ref", "");
	if (!ref.IsEmpty()) {
		cfg.ref_place = ref;
		int comma = ref.Find(',');
		if (comma > 0) {
			cfg.ref_lat = ScanDouble(ref.Mid(0, comma));
			cfg.ref_lon = ScanDouble(ref.Mid(comma + 1));
			cfg.have_ref_coords = true;
		}
		else if (CS::ResolvePlace(ref, cfg.ref_lat, cfg.ref_lon)) {
			cfg.have_ref_coords = true;
		}
	}
	else if (CS::ResolvePlace(cfg.ref_place, cfg.ref_lat, cfg.ref_lon)) {
		cfg.have_ref_coords = true;
	}
	if (opts.Find("radius-km") >= 0) cfg.radius_km = ScanDouble(opts.Get("radius-km", ""));
	if (opts.Find("places") >= 0)    cfg.places_override_file = opts.Get("places", "");
	if (opts.Find("katsastettu") >= 0 && opts.Get("katsastettu", "") == "any")
		cfg.require_katsastettu = false;
	return cfg;
}

END_UPP_NAMESPACE