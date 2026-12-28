#ifndef _Aria_ListingScorer_h_
#define _Aria_ListingScorer_h_

// Generic scoring over normalized vehicle-listing records (JSONL lines).
// Source-agnostic by design (Seppo 2026-12-28): Nettiauto is just one producer
// of the record shape; the CLI 'rate' command consumes any JSONL whose lines
// carry these fields. All scores are 0..1 doubles; the overall score is the
// WEIGHTED mean of the enabled scorers that produced a value (weights per
// ScoreRecord's parts table - revved 2026-12-28 to make room for the sleep
// component; a scorer with missing input stays null and drops out, weights
// renormalize over present ones).
//
// Fork container rules honored here: records are never copied or moved -
// ScoreRecord mutates through Set(), ranking produces an index order only.

class ListingScorerConfig {
public:
	bool distance = true;           // great-circle distance from reference point
	bool katsastus = true;          // time until next inspection due
	bool speeduino = true;          // ECU-swap friendliness era/make heuristic
	bool rust = false;              // LEGACY keyword rust guesser (superseded by condition)
	bool km_age = true;             // mileage-vs-age (lifted when engine swap claimed)
	bool condition = true;          // red-flag / care-positive scan over seller text
	bool power_weight = true;       // displacement vs estimated curb weight (bigger+lighter better)
	bool sleep = true;              // body-shape suitability for sleeping/farmari use (Seppo target)
	bool fuel = true;               // fuel-type tax/usage score (diesel ruled lower by Seppo)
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
	// LEGACY: superseded by ConditionTextScore (vocabulary measured against
	// the real 2026-12 corpus showed these stems almost never occur).
	double RustGuessScore(const String& notes_text, String& quality);

	// Engine-swap state from seller text: 1 = swap claimed ("moottori
	// vaihdettu" etc.), -1 = originality stated ("alkuperainen moottori"),
	// 0 = unknown. Detection only sees swaps the seller admits.
	int EngineSwapState(const String& notes_text);
	// Mileage score = stricter of two views (Seppo 2026-12-28): usage rate
	// (<=12k km/yr full, 0 at 30k/yr) and an ABSOLUTE curve with the 50-200k
	// target plateau, steep fall past 200k (0.70@250k, 0.45@300k, 0.15@400k,
	// 0.03@600k+), mild 0.9 plateau under 50k. A claimed engine swap lifts
	// the floor to 0.75 (capped 0.30 above 400k). Callers guard missing
	// km/year before calling.
	double KmAgeScore(int km, int year, int now_y, int swap_state);
	// Condition scan over seller text with vocab grounded in the 2026-12
	// corpus (huollettu/talvirenkaat/siisti positives; vuotaa/kolahta/kilise
	// negatives...). Negated hits ("ei vuoda/vuotoa") are skipped. Writes
	// fired stems to matched as "R:a,b P:c,d". Neutral 0.5 on empty text.
	double ConditionTextScore(const String& notes_text, String& matched);
	// Estimated curb weight (kg) from an embedded per-model table; 0 = model
	// not in the table (caller treats as neutral). Estimates are +-10-15%.
	int EstimateCurbKg(const String& brand, const String& model);
	// Power-to-weight proxy: displacement share (bigger engine better) vs
	// weight share (lighter better), 0.55/0.45 blend. curb_kg_est <= 0 means
	// unknown -> weight component neutral 0.5. disp_l must be > 0.
	double PowerWeightScore(double disp_l, int curb_kg_est);

	// Leima (= inspection stamp) evidence scan, Seppo ruling 2026-12-28:
	// returns -1 explicit no-stamp ("ei leima", "leimaton", expired/needs-work
	// contexts), 1 validity claim without date ("vuoden leimalla"), 2 parseable
	// date found near a mention (fills y/m/d), 0 nothing usable. Ambiguous
	// mentions (majority of the real corpus: "leimalle vaatisi ...") return 0
	// and do NOT flip the hard gate - guarded optimism, buckets auditable.
	int LeimaEvidence(const String& text, int& y, int& m, int& d);

	// Fuel-type score (Seppo 2026-12-28): diesel ruled lower (yearly tax +
	// low-mileage usage). Values for fuel types he didn't rule on are my
	// documented guesses, tunable: bensiini 1.0, plug-in hybrid .75, EV .70,
	// gases .60, unknown-string .50. Empty input -> -1 (component drops out).
	double FuelScore(const String& fuel_type);

	// Body-shape "sleeping score" (Seppo 2026-12-28 target shape: a farmer
	// who can sleep in the car). Farmari tops out; maastoauto/SUV and
	// tila-auto follow; avolava / erilliskori bed shapes are explicitly NOT
	// preferred; commercial bodies get size modifiers scanned from korimalli
	// + extra text (PROVISIONAL order pending Seppo's clarification:
	// puolipitkä > matala > baseline > pitkä > korkea). Unknown body -> -1
	// (component drops out of the weighted mean). ScoreRecord applies
	// per-model corrections first where site data is wrong (Lada Samara and
	// Mazda Demio are viistoperä, never farmari - Seppo 2026-12-28).
	double SleepScore(const String& korimalli, const String& extra_text);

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