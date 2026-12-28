#ifndef _Aria_NettiautoScraper_h_
#define _Aria_NettiautoScraper_h_

// Nettiauto.com support (Seppo directive 2026-12-28; brief: repo
// tmp/nettiauto-task-brief.md; recon evidence: ~/nettiauto-crawl/FINDINGS.md).
//
// HARD SCOPE RULING: bounded queries only. Fill the search form -> collect the
// resulting car LIST -> visit individual ad pages. Never enumerate the full
// site (no sitemap sweeps, no dealer-directory walks, no unbounded pagination
// beyond one specific search's result pages). Respect robots-disallowed paths.
//
// Mechanics discovered in recon (all verified live 2026-12-28):
//   - HTML surfaces sit behind a Cloudflare interstitial for plain clients;
//     the stealth browser session passes without challenge.
//   - Search is hash-based: POST /generate-search-hash (urlencoded simple_search
//     serialization + _csrf_token from <div id="app">, REQUIRES the
//     X-Requested-With header or the endpoint hard-404s) returns a short
//     server-held searchHash; results render server-side at
//     /hakutulokset?haku=<hash>&page=N (~33 cards/page).
//   - Ad pages live at /<make-slug>/<model-slug>/<adId> and carry three
//     extraction layers: #dataLayerAdJson[data-ad-json] core JSON, JSON-LD
//     Product/Car (price, seller city, images), vehicle-info-box spec pairs
//     (dealer ads expose a structured 'Katsastettu' date; private sellers may
//     lack it - inspection dates then live in the free-text notes).
//   - Ad pages embed NO coordinates; locality strings feed CS::ResolvePlace
//     coordinate-guessing at scoring time (Seppo 2026-12-28).
//
// Storage: raw-first under the output root (default ~/.aria/nettiauto per
// Seppo's 2026-12-28 confirmation; CLI-overridable): runs/<stamp>_<hash>/ with
// raw/list-pNN.html + raw/ad-<id>.html byte-exact originals, listings.jsonl
// and details.jsonl derived incrementally. Every phase is idempotent and
// resumable (existing raw files / ids are skipped).

class AriaNavigator;
class SiteManager;

class NettiautoScraper {
	AriaNavigator& navigator;
	SiteManager&   sm;
	String         site_name;   // "nettiauto"
	String         output_root; // runs live under output_root/runs

	static const char* BASE_URL;

	String RunsDir() const;
	void   WriteLatestMarker(const String& run_dir) const;

public:
 NettiautoScraper(AriaNavigator& navigator, SiteManager& sm, const String& output_dir = "");

	// Session + CF warm-up (base-domain navigation after idle periods).
	bool EnsureReady();

	// Whitelisted simple_search criterion names (form field names verbatim).
	static bool IsCriterionKey(const String& key);

	// POST generate-search-hash for `criteria`, create the run directory with
	// meta.json, point LATEST at it. Returns the run dir path, "" on failure.
	String CreateRun(const ValueMap& criteria);

	// Newest run recorded in LATEST ("" if none).
	String GetLatestRun() const;

	// Fetch result pages [resume..max_pages] of the run's hash; saves byte-exact
	// page HTML, appends card records to listings.jsonl (deduped by ad id).
	// Returns {done, pages_total_hint, cards_new, cards_total, listings_file}
	// or {error}. Resumable: pages with existing raw files are skipped.
	Value ScrapeListings(const String& run_dir, int max_pages);

	// Visit individual ad pages for the run's listings, up to max_ads pending
	// (resume-safe). Per ad: byte-exact raw HTML + merged detail record appended
	// to details.jsonl. Returns {fetched, skipped_existing, failed,
	// pending_after, details_file} or {error}.
	Value ScrapeDetails(const String& run_dir, int max_ads);

	const String& GetOutputRoot() const { return output_root; }

	// --- offline spec enrichment (no network) -------------------------------
	// Extract one vehicle-info-box label->value pair from stored ad HTML.
	static String ExtractSpecBoxValue(const String& html, const String& label);
	// Concatenate all unique-selling-point highlight boxes (tag-stripped,
	// whitespace-collapsed). These carry facts absent from notes_text, e.g.
	// "Siita vuoden leimalla" - verified live against ad 16149688.
	static String ExtractUniqueSellingPoints(const String& html);
	// Text of the ad-header road-worthiness badge ("Ei tieliikennekelpoinen";
	// the div renders ONLY for non-roadworthy declarations - corpus-verified
	// across 1705 raw ads on 2026-12-28), "" when absent. Seppo ruling:
	// same effect as missing katsastus evidence -> hard exclusion.
	static String ExtractRoadWorthyBadge(const String& html);
	// "1,6 l, Bensiini" -> 1.6 ; "1598 cm3"-style -> liters too. Junk -> 0.
	static double ParseDisplacementLiters(const String& value);
	// "346 020 km" / "346\u00a0020 km" -> 346020 ; implausible -> 0.
	static long ParseMileageKmValue(const String& value);
	// Backfill engine_disp_l / mileage_km into a run's detail records from the
	// saved raw/ad-<id>.html originals; writes <run>/details-enriched.jsonl
	// (input details.jsonl untouched). Returns stats map or {error}.
	static Value EnrichRun(const String& run_dir);
};

#endif