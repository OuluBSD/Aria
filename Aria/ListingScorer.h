#ifndef _Aria_ListingScorer_h_
#define _Aria_ListingScorer_h_

// Generic scoring over normalized vehicle-listing records (JSONL lines).
// Source-agnostic by design (Seppo 2026-12-28): Nettiauto is just one producer
// of the record shape; the CLI 'rate' command consumes any JSONL whose lines
// carry these fields. All scores are 0..1 doubles; the overall score is the
// average of the ENABLED scorers that produced a value (a scorer with missing
// input stays null and simply drops out of the average).
//
// Fork container rules honored here: records are never copied or moved -
// ScoreRecord mutates through Set(), ranking produces an index order only.

class ListingScorerConfig {
public:
	bool distance = true;           // great-circle distance from reference point
	bool katsastus = true;          // time until next inspection due
	bool speeduino = true;          // ECU-swap friendliness era/make heuristic
	bool rust = true;               // rust-free guess from seller notes text
	bool require_katsastettu = true;// hard filter: no inspection evidence -> excluded
	String ref_place = "Oulu";      // resolved via embedded table or --ref=lat,lon
	bool have_ref_coords = false;
	double ref_lat = 0, ref_lon = 0;
	double radius_km = 600;         // distance score decays linearly to 0 at radius
	String places_override_file;    // optional user JSON {"name": [lat, lon], ...}

	static ListingScorerConfig FromArgs(const VectorMap<String, String>& opts);
};

namespace CS {
	// --- date parsing ---------------------------------------------------------
	// Accepts "5/2026", "5.2026", "4.3.2016" (d.m.y), "2026-05"; junk fails.
	bool ParseInspectionDate(const String& s, int& y, int& m, int& d);
	// Scan free text near a "katsast..." keyword for an inspection date
	// ("Katsastettu viimeksi 4.3.2016", "katsastettu 5/2026", ...).
	bool FindInspectionDateInText(const String& text, int& y, int& m, int& d);

	// --- geography ------------------------------------------------------------
	String NormalizePlaceName(const String& s); // lowercase, fold ä/ö/å, strip separators
	bool ResolvePlace(const String& locality, double& lat, double& lon,
	                  const String& places_override_file = "");
	double HaversineKm(double lat1, double lon1, double lat2, double lon2);

	// --- individual scores ----------------------------------------------------
	double DistanceScore(double km, double radius_km);   // linear decay, clamped 0..1
	// Last inspection + 24-month cycle heuristic vs. reference month.
	double KatsastusScore(int last_y, int last_m, int now_y, int now_m);
	// Speeduino-era heuristics (Seppo 2026-12-28): Honda 1995-2005 easiest,
	// Lada (esp. ~2002 111-series) easy; the 1995-2005 band is the
	// simpler-ECU swap era. Bands documented in the .cpp.
	double SpeeduinoScore(const String& make, int year);
	// Rust-free guess: Finnish keyword stems over seller notes. Coarse by
	// nature - labeled a guess ('quality' out: guess / no-text), tunable.
	double RustGuessScore(const String& notes_text, String& quality);

	// --- record-level ---------------------------------------------------------
	// Mutates rec in place: adds score_distance, score_katsastus,
	// score_speeduino, score_rust, score_overall, katsastettu_evidence,
	// coords_source, excluded/exclude_reason (when required && unevidenced).
	void ScoreRecord(ValueMap& rec, const ListingScorerConfig& cfg,
	                 int now_y, int now_m);

	// Scores every record in recs (in place) and produces a ranking order of
	// indices: kept records first by score_overall desc (records lacking an
	// overall score sink), excluded records after, original order within ties.
	// Fills excluded_count and a '; '-joined reason tally. No map copies.
	void RankRecords(Vector<ValueMap>& recs, const ListingScorerConfig& cfg,
	                 Vector<int>& order_out, int& excluded_count, String& excluded_reason);

	// Standalone HTML document for the ranked listing set (used by the CLI
	// 'rate' command). Rows come from recs[order[k]]; nothing is mutated.
	// (Non-const ref because this fork's Map operator[] is non-const.)
	String BuildReportHtml(Vector<ValueMap>& recs, const Vector<int>& order,
	                       int excluded_count, const String& excluded_reason,
	                       const ListingScorerConfig& cfg, const String& input_file,
	                       int top_limit = 0);
}

#endif