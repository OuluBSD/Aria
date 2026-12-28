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

// ------------------------------------------------------- record-level logic --

void CS::ScoreRecord(ValueMap& rec, const ListingScorerConfig& cfg, int now_y, int now_m) {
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

	// --- katsastettu evidence + score ---
	bool evidence = false;
	int iy = 0, im = 0, idd = 0;
	String raw = RecGetString(rec, "katsastettu_raw");
	if (!raw.IsEmpty() && ParseInspectionDate(raw, iy, im, idd)) evidence = true;
	if (!evidence) {
		String notes = RecGetString(rec, "notes_text");
		if (notes.IsEmpty()) notes = RecGetString(rec, "description");
		if (!notes.IsEmpty() && FindInspectionDateInText(notes, iy, im, idd)) {
			evidence = true;
			rec.Set("katsastettu_source", String("notes"));
		}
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

	// --- rust-guess score ---
	if (cfg.rust) {
		String notes = RecGetString(rec, "notes_text");
		if (notes.IsEmpty()) notes = RecGetString(rec, "description");
		String quality;
		rec.Set("score_rust", RustGuessScore(notes, quality));
		rec.Set("rust_guess_quality", quality);
	}

	// --- overall = mean of present component scores ---
	static const char* parts[] = { "score_distance", "score_katsastus",
	                               "score_speeduino", "score_rust" };
	double sum = 0; int n = 0;
	for (const auto* p : parts) {
		Value v = RecGet(rec, p);
		if (v.IsNull()) continue;
		sum += (double)v;
		n++;
	}
	if (n) rec.Set("score_overall", sum / n);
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
	        ".wrap{max-width:1200px;margin:0 auto;padding:24px;}\n"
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
	     << "&middot; scorers: "
	     << (cfg.distance ? "distance " : "") << (cfg.katsastus ? "katsastus " : "")
	     << (cfg.speeduino ? "speeduino " : "") << (cfg.rust ? "rust " : "")
	     << "&middot; katsastettu required: " << (cfg.require_katsastettu ? "yes" : "no") << "</p>\n";
	html << "<p>" << order.GetCount() << " records total";
	if (excluded_count)
		html << ", " << excluded_count << " excluded (" << XEsc(excluded_reason) << ")";
	html << "</p>\n";

	html << "<table>\n<thead><tr><th>#</th><th class=\"num\">Overall</th><th class=\"num\">Dist</th>"
	     << "<th class=\"num\">Kats.</th><th class=\"num\">Speed.</th><th class=\"num\">Rust?</th>"
	     << "<th>Vehicle</th><th class=\"num\">Year</th><th class=\"num\">Price</th><th class=\"num\">Km</th>"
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
		                                    "score_speeduino", "score_rust" };
		for (int k = 0; k < 5; k++) {
			Value v = r[score_keys[k]];
			if (v.IsNull()) html << "<td class=\"num\">-</td>";
			else            html << Format("<td class=\"num\">%.2f</td>", (double)v);
		}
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
		String loc = r["locality"].Is<String>() ? (String)r["locality"] : String();
		html << "<td>" << XEsc(loc) << "</td>";
		String kat = r["katsastettu_raw"].Is<String>() ? (String)r["katsastettu_raw"] : String();
		html << "<td>" << XEsc(kat) << "</td>";
		String seller = r["seller_type"].Is<String>() ? (String)r["seller_type"] : String();
		html << "<td>" << XEsc(seller) << "</td></tr>\n";
		shown++;
	}
	html << "</tbody>\n</table>\n";
	html << "<p class=\"meta\">" << shown << " rows shown. Scores are 0..1 guesses; overall = mean of "
	     << "enabled scorers that produced a value. Rust score is a keyword heuristic over seller text; "
	     << "distance uses great-circle km from approximate place centroids.</p>\n";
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
		String item;
		for (int i = 0; i <= score_list.GetLength(); i++) {
			char c = i < score_list.GetLength() ? score_list[i] : ',';
			if (c == ',') {
				item = ToLower(item);
				if (item == "distance")  cfg.distance  = true;
				if (item == "katsastus") cfg.katsastus = true;
				if (item == "speeduino") cfg.speeduino = true;
				if (item == "rust")      cfg.rust      = true;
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