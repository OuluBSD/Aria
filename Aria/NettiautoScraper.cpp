#include "Aria.h" // pulls NettiautoScraper.h inside NAMESPACE_UPP (repo pattern)

NAMESPACE_UPP

const char* NettiautoScraper::BASE_URL = "https://www.nettiauto.com";

namespace {

// Politeness knobs (Seppo's eternal rules: single-digit seconds between
// requests). In-page fetch loops pace themselves; C++ pacing separates chunks.
const int kPageFetchPaceMs = 3500;
const int kChunkGapMs      = 1200;
const int kListChunkPages  = 3;   // result pages per in-page fetch loop
const int kDetailChunkAds  = 4;   // ad pages per in-page fetch loop

void SplitLines(const String& src, Vector<String>& out) {
	out.Clear();
	String cur;
	for (int i = 0; i < src.GetLength(); i++) {
		char c = src[i];
		if (c == '\n') { out.Add(cur); cur.Clear(); }
		else if (c != '\r') cur.Cat(c);
	}
	if (!cur.IsEmpty()) out.Add(cur);
}

String JoinLines(const Vector<String>& lines) {
	String s;
	for (int i = 0; i < lines.GetCount(); i++)
		s << lines[i] << "\n";
	return s;
}

// Null-safe field read on eval results (this fork's operator[] yields Null for
// missing keys; guards keep non-map values from ever reaching it).
Value MVal(Value& v, const char* key) {
	if (!v.Is<ValueMap>()) return Value();
	Value x = v[String(key)];
	return x.IsNull() ? Value() : x;
}

String StrVal(Value& v, const char* key) {
	Value x = MVal(v, key);
	return x.Is<String>() ? (String)x : String();
}

// Collapse whitespace so JSONL stays strictly one-record-per-line.
String SanitizeText(String s) {
	s.Replace("\r", " ");
	s.Replace("\n", " ");
	s.Replace("\t", " ");
	while (s.Find("  ") >= 0) s.Replace("  ", " ");
	return TrimBoth(s);
}

bool SafeCritValue(const String& v) {
	if (v.IsEmpty()) return true;
	for (int i = 0; i < v.GetLength(); i++) {
		char c = v[i];
		bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
		          || c == '-' || c == '_' || c == '.';
		if (!ok) return false;
	}
	return true;
}

// Shared eval-result parsing (Duunitori pattern): string -> JSON decode, map
// with an "error" field surfaces as human-readable text.
Value ParseEvalResult(Value& res, String& error_out) {
	error_out.Clear();
	Value parsed = res.Is<String>() ? ParseJSON((String)res) : res;
	if (!parsed.Is<ValueMap>()) { error_out = "non-map eval result"; return parsed; }
	Value err = MVal(parsed, "error");
	if (!err.IsNull()) {
		error_out = err.Is<String>() ? (String)err : AsJSON(err);
		Value st = MVal(parsed, "status");
		if (!st.IsNull()) error_out << " (status " << (int)(double)st << ")";
		Value body = MVal(parsed, "body");
		if (body.Is<String>()) error_out << ": " << ((String)body).Left(160);
	}
	return parsed;
}

} // namespace

NettiautoScraper::NettiautoScraper(AriaNavigator& navigator, SiteManager& sm,
                                   const String& output_dir)
	: navigator(navigator)
	, sm(sm)
	, site_name("nettiauto")
{
	// Seppo decision 2026-12-28: hidden app-data default, CLI-overridable.
	output_root = output_dir.IsEmpty() ? GetHomeDirFile(".aria/nettiauto") : output_dir;
}

String NettiautoScraper::RunsDir() const {
	return AppendFileName(output_root, "runs");
}

void NettiautoScraper::WriteLatestMarker(const String& run_dir) const {
	RealizeDirectory(output_root);
	SaveFile(AppendFileName(output_root, "LATEST.txt"), run_dir);
}

bool NettiautoScraper::EnsureReady() {
	try {
		if (navigator.GetCurrentURL().Find("nettiauto.com") >= 0) return true;
	} catch (...) {}
	try {
		GetAriaLogger(site_name).Info("Warming up: navigating to base domain");
		navigator.Navigate(BASE_URL);
		Sleep(4000);
		return true;
	} catch (const Exc& e) {
		GetAriaLogger(site_name).Error("Warm-up navigation failed: " + String(e));
		return false;
	}
}

bool NettiautoScraper::IsCriterionKey(const String& key) {
	static const char* kKeys[] = {
		"vehicleType", "make", "model", "bodyType", "fuelType", "gearType",
		"yearFrom", "yearTo", "kilometersFrom", "kilometersTo", "priceFrom", "priceTo"
	};
	static const int kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);
	for (int i = 0; i < kKeyCount; i++)
		if (key == kKeys[i]) return true;
	return false;
}

String NettiautoScraper::CreateRun(const ValueMap& criteria) {
	// Never embed caller maps verbatim: whitelist keys, sanitize values.
	ValueMap clean;
	for (int i = 0; i < criteria.GetCount(); i++) {
		String k = criteria.GetKey(i);
		Value cv = criteria[k];
		String v = cv.Is<String>() ? (String)cv : AsJSON(cv);
		if (!IsCriterionKey(k) || !SafeCritValue(v)) {
			GetAriaLogger(site_name).Error("CreateRun: rejected criterion '" + k + "'");
			return "";
		}
		clean.Set(k, v);
	}
	String crit_json = clean.IsEmpty() ? String("{}") : AsJSON(clean);

	if (!EnsureReady()) return "";

	String script = R"(return (async function() {
  try {
    const crit = )" + crit_json + R"(;
    const appEl = document.getElementById('app');
    const tok = appEl ? appEl.getAttribute('data-csrf-search-hash') : null;
    if (!tok) return { error: 'no_csrf_token' };
    const names = ['vehicleType','make','model','bodyType','fuelType','gearType','yearFrom','yearTo','kilometersFrom','kilometersTo','priceFrom','priceTo'];
    const params = new URLSearchParams();
    for (const n of names) params.set(n, (crit[n] != null && crit[n] !== '') ? String(crit[n]) : '');
    params.set('_csrf_token', tok);
    const r = await fetch('/generate-search-hash', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded; charset=UTF-8', 'X-Requested-With': 'XMLHttpRequest' }, body: params.toString() });
    const t = await r.text();
    let j = null; try { j = JSON.parse(t); } catch (e) {}
    if (!r.ok || !j || !j.searchHash) return { error: 'hash_failed', status: r.status, body: t.substring(0, 200) };
    return { ok: true, hash: String(j.searchHash) };
  } catch (e) { return { error: String(e) }; }
})();)";

	Value res;
	try { res = navigator.Eval(script); }
	catch (const Exc& e) {
		GetAriaLogger(site_name).Error("CreateRun eval failed: " + String(e));
		return "";
	}
	String err;
	Value parsed = ParseEvalResult(res, err);
	if (!err.IsEmpty() || StrVal(parsed, "hash").IsEmpty()) {
		GetAriaLogger(site_name).Error("generate-search-hash failed: " +
			(err.IsEmpty() ? String("no hash in response") : err));
		return "";
	}
	String hash = StrVal(parsed, "hash");

	String run_dir = AppendFileName(RunsDir(),
		FormatTime(GetSysTime(), "YYYYMMDD_HHMMss") + "_" + hash);
	RealizeDirectory(run_dir);
	RealizeDirectory(AppendFileName(run_dir, "raw"));

	ValueMap meta;
	meta.Set("hash", hash);
	meta.Set("criteria", clean);
	meta.Set("created", FormatTime(GetSysTime(), "YYYY-MM-DD HH:mm:ss"));
	SaveFile(AppendFileName(run_dir, "meta.json"), AsJSON(meta));
	WriteLatestMarker(run_dir);
	sm.SetSiteData(site_name, "last_run", run_dir);

	GetAriaLogger(site_name).Info("Created run " + run_dir + " (hash " + hash + ")");
	return run_dir;
}

String NettiautoScraper::GetLatestRun() const {
	String path = AppendFileName(output_root, "LATEST.txt");
	if (!FileExists(path)) return "";
	String run = TrimBoth(LoadFile(path));
	if (run.IsEmpty() || !DirectoryExists(run)) return "";
	return run;
}

Value NettiautoScraper::ScrapeListings(const String& run_dir, int max_pages) {
	ValueMap fail;
	fail.Set("error", String("scrape-failed"));

	String meta_path = AppendFileName(run_dir, "meta.json");
	if (!FileExists(meta_path)) { fail.Set("error", "no meta.json in " + run_dir); return fail; }
	Value mv = ParseJSON(LoadFile(meta_path).Begin());
	if (!mv.Is<ValueMap>()) { fail.Set("error", "meta.json unparsable"); return fail; }
	ValueMap meta = mv;
	Value hv0 = meta["hash"];
	String hash = hv0.Is<String>() ? (String)hv0 : String();
	if (hash.IsEmpty()) { fail.Set("error", "meta.json lacks hash"); return fail; }

	String raw_dir = AppendFileName(run_dir, "raw");
	RealizeDirectory(raw_dir);
	String listings_file = AppendFileName(run_dir, "listings.jsonl");

	Vector<String> lines;
	VectorMap<String, int> seen_ids;
	if (FileExists(listings_file)) {
		SplitLines(LoadFile(listings_file), lines);
		for (int i = 0; i < lines.GetCount(); i++) {
			Value lv = ParseJSON(lines[i].Begin());
			if (!lv.Is<ValueMap>()) continue;
			String id = StrVal(lv, "id");
			if (!id.IsEmpty()) seen_ids.Add(id, 1);
		}
	}

	int pages_done = 0, cards_new = 0, max_hint = 0, last_error_page = 0;
	String fatal_err;
	int p = 1;
	while (p <= max_pages && !(max_hint && p > max_hint)) {
		String page_file = AppendFileName(raw_dir, Format("list-p%d.html", p));
		if (FileExists(page_file)) { p++; continue; } // resumable: raw already stored

		int end = p + kListChunkPages - 1;
		if (end > max_pages) end = max_pages;
		if (max_hint && end > max_hint) end = max_hint;

		String script = R"(return (async function() {
  var hash = )" + AsJSON(hash) + R"(;
  var pace = )" + Format("%d", kPageFetchPaceMs) + R"(;
  function sleep(ms) { return new Promise(function(r) { setTimeout(r, ms); }); }
  window.__ntvPages = window.__ntvPages || {};
  var out = [];
  var maxSeen = 0;
  var stop = false;
  var P0 = )" + Format("%d", p) + R"(, P1 = )" + Format("%d", end) + R"(;
  for (var pg = P0; pg <= P1 && !stop; pg++) {
    if (pg > P0) await sleep(pace);
    var res;
    try { res = await fetch('/hakutulokset?haku=' + encodeURIComponent(hash) + '&page=' + pg); }
    catch (e) { out.push({ page: pg, error: String(e) }); break; }
    if (!res.ok) { out.push({ page: pg, status: res.status, error: 'http_error' }); break; }
    var html = await res.text();
    window.__ntvPages[pg] = html;
    var doc = new DOMParser().parseFromString(html, 'text/html');
    var anchors = doc.getElementsByTagName('a');
    var seen = {};
    var cards = [];
    for (var i = 0; i < anchors.length; i++) {
      var href = (anchors[i].getAttribute('href') || '').split('#')[0].split('?')[0];
      var parts = href.split('/').filter(function(x) { return x.length > 0; });
      if (parts.length < 3) continue;
      var id = parts[parts.length - 1];
      if (!/^[0-9]+$/.test(id) || seen[id]) continue;
      if (!/^[a-z0-9-]+$/i.test(parts[0]) || !/^[a-z0-9-]+$/i.test(parts[1])) continue;
      seen[id] = 1;
      var card = anchors[i];
      for (var k = 0; k < 8 && card.parentElement; k++) {
        card = card.parentElement;
        if ((card.getAttribute('class') || '').indexOf('product-card') >= 0) break;
      }
      var rec = null;
      var dl = card.getAttribute('data-datalayer');
      if (dl) { try { rec = JSON.parse(dl); } catch (e) {} }
      var txt = (card.textContent || '').replace(/\s+/g, ' ').trim();
      var imgs = card.getElementsByTagName('img');
      var url = 'https://www.nettiauto.com/' + href.replace(/^\//, '');
      if (rec) {
        rec.id = id;
        rec.url = url;
        rec.make_slug = parts[0];
        rec.model_slug = parts[1];
        rec.title = imgs[0] ? (imgs[0].getAttribute('alt') || '') : '';
        rec.card_text = txt.substring(0, 200);
      } else {
        rec = { id: id, url: url, make_slug: parts[0], model_slug: parts[1] };
      }
      cards.push(rec);
    }
    for (var j = 0; j < anchors.length; j++) {
      var h2 = anchors[j].getAttribute('href') || '';
      var mm = h2.match(/page=([0-9]+)/);
      if (mm) { var n = parseInt(mm[1], 10); if (n > maxSeen) maxSeen = n; }
    }
    out.push({ page: pg, status: res.status, bytes: html.length, cards: cards, max_page_seen: maxSeen });
    if (cards.length === 0) stop = true;
  }
  return { pages: out };
})();)";

		Value res;
		try { res = navigator.Eval(script); }
		catch (const Exc& e) {
			fatal_err = "eval exception at page " + Format("%d", p) + ": " + String(e);
			GetAriaLogger(site_name).Error(fatal_err);
			break;
		}
		String err;
		Value parsed = ParseEvalResult(res, err);
		if (!err.IsEmpty()) {
			fatal_err = err;
			GetAriaLogger(site_name).Error("Listings chunk error: " + err);
			break;
		}
		ValueArray pages;
		{
			Value pv0 = MVal(parsed, "pages");
			if (pv0.Is<ValueArray>()) pages = (ValueArray)pv0;
		}
		bool chunk_broke = false;
		int last_page = p - 1;
		for (int pi = 0; pi < pages.GetCount(); pi++) {
			Value pv = pages[pi];
			Value pgv = MVal(pv, "page");
			int page_num = pgv.IsNull() ? 0 : (int)(double)pgv;
			if (!page_num) { fatal_err = "page entry lacks number"; chunk_broke = true; break; }
			Value perr = MVal(pv, "error");
			if (!perr.IsNull()) {
				last_error_page = page_num;
				chunk_broke = true;
				GetAriaLogger(site_name).Error("Listing page " + Format("%d", page_num) + " failed: " +
					(perr.Is<String>() ? (String)perr : "?"));
				break;
			}
			Value mps = MVal(pv, "max_page_seen");
			if (!mps.IsNull()) {
				int mps_i = (int)(double)mps;
				if (mps_i > max_hint) max_hint = mps_i;
			}

			// Pull the byte-exact raw HTML out of the page-context slot.
			String raw_html = "";
			try {
				Value rv = navigator.Eval(String("return window.__ntvPages[") + Format("%d", page_num) + "] || '';");
				if (rv.Is<String>()) raw_html = (String)rv;
				navigator.Eval(String("window.__ntvPages[") + Format("%d", page_num) + "] = null; return 1;");
			} catch (const Exc& e) {
				GetAriaLogger(site_name).Warning("Raw pull failed for page " + Format("%d", page_num) + ": " + String(e));
			}
			if (!raw_html.IsEmpty()) SaveFile(AppendFileName(raw_dir, Format("list-p%d.html", page_num)), raw_html);
			else GetAriaLogger(site_name).Warning("Empty raw HTML for page " + Format("%d", page_num));

			ValueArray cards;
			{
				Value cv0 = MVal(pv, "cards");
				if (cv0.Is<ValueArray>()) cards = (ValueArray)cv0;
			}
			int added = 0;
			for (int ci = 0; ci < cards.GetCount(); ci++) {
				Value cv = cards[ci];
				String id = StrVal(cv, "id");
				if (id.IsEmpty() || seen_ids.Find(id) >= 0) continue;
				seen_ids.Add(id, 1);
				ValueMap lm = cv; // conversion copy (proven pattern)
				lm.Set("listing_page", page_num);
				lm.Set("search_hash", hash);
				lines.Add(AsJSON(lm));
				added++;
			}
			cards_new += added;
			pages_done++;
			last_page = page_num;
			GetAriaLogger(site_name).Info(Format("Listings page %d: %d cards (%d new)", page_num, cards.GetCount(), added));
			SaveFile(listings_file, JoinLines(lines)); // incremental + idempotent
			Sleep(kChunkGapMs);
		}
		p = last_page + 1;
		if (chunk_broke || pages.GetCount() == 0) break;
	}

	ValueMap result;
	result.Set("done_pages", pages_done);
	result.Set("cards_new", cards_new);
	result.Set("cards_total", lines.GetCount());
	result.Set("max_page_hint", max_hint);
	result.Set("last_page_reached", p - 1);
	result.Set("last_error_page", last_error_page);
	result.Set("listings_file", listings_file);
	if (!fatal_err.IsEmpty()) result.Set("error", fatal_err);
	else if (last_error_page) result.Set("partial_error", 1);
	return result;
}

Value NettiautoScraper::ScrapeDetails(const String& run_dir, int max_ads) {
	ValueMap fail;
	fail.Set("error", String("scrape-failed"));

	String listings_file = AppendFileName(run_dir, "listings.jsonl");
	if (!FileExists(listings_file)) { fail.Set("error", "no listings.jsonl - run search first"); return fail; }
	String details_file = AppendFileName(run_dir, "details.jsonl");
	String raw_dir = AppendFileName(run_dir, "raw");
	RealizeDirectory(raw_dir);

	// Done-set: ids already present in details.jsonl OR raw ad file stored.
	VectorMap<String, int> done_ids;
	Vector<String> detail_lines;
	if (FileExists(details_file)) {
		SplitLines(LoadFile(details_file), detail_lines);
		for (int i = 0; i < detail_lines.GetCount(); i++) {
			Value dv = ParseJSON(detail_lines[i].Begin());
			if (!dv.Is<ValueMap>()) continue;
			String id = StrVal(dv, "id");
			if (!id.IsEmpty()) done_ids.Add(id, 1);
		}
	}

	// Pending work list (bounded by max_ads this invocation).
	ValueArray targets;
	int total_pending = 0, fetched = 0, skipped_existing = 0, failed = 0;
	String fatal_err;
	{
		Vector<String> listing_lines;
		SplitLines(LoadFile(listings_file), listing_lines);
		for (int i = 0; i < listing_lines.GetCount(); i++) {
			Value lv = ParseJSON(listing_lines[i].Begin());
			if (!lv.Is<ValueMap>()) continue;
			String id = StrVal(lv, "id");
			String url = StrVal(lv, "url");
			if (id.IsEmpty() || url.IsEmpty()) continue;
			if (done_ids.Find(id) >= 0) { skipped_existing++; continue; }
			total_pending++;
			if ((int)targets.GetCount() >= max_ads) continue;
			ValueMap t;
			t.Set("id", id);
			t.Set("url", url);
			targets.Add(t);
		}
	}
	if (targets.GetCount() == 0) {
		ValueMap result;
		result.Set("fetched", 0);
		result.Set("failed", 0);
		result.Set("skipped_existing", skipped_existing);
		result.Set("pending_after", total_pending);
		result.Set("details_file", details_file);
		return result;
	}

	int pos = 0;
	while (pos < targets.GetCount()) {
		int end = pos + kDetailChunkAds;
		if (end > targets.GetCount()) end = targets.GetCount();
		ValueArray chunk;
		for (int i = pos; i < end; i++) chunk.Add(targets[i]);
		String targets_json = AsJSON(chunk);

		String script = R"(return (async function() {
  var targets = )" + targets_json + R"(;
  var pace = )" + Format("%d", kPageFetchPaceMs) + R"(;
  function sleep(ms) { return new Promise(function(r) { setTimeout(r, ms); }); }
  function collapse(t) { return (t || '').replace(/\s+/g, ' ').trim(); }
  window.__ntvAds = window.__ntvAds || {};
  var out = [];
  for (var i = 0; i < targets.length; i++) {
    if (i > 0) await sleep(pace);
    var tg = targets[i];
    var res;
    try { res = await fetch(tg.url); }
    catch (e) { out.push({ id: tg.id, error: String(e) }); continue; }
    if (!res.ok) { out.push({ id: tg.id, error: 'http_' + res.status }); continue; }
    var html = await res.text();
    window.__ntvAds[tg.id] = html;
    var doc = new DOMParser().parseFromString(html, 'text/html');
    var rec = { id: tg.id, url: tg.url };
    // Layer 1: core ad JSON.
    var el = doc.getElementById('dataLayerAdJson');
    if (el) { try { rec.ad_json = JSON.parse(el.getAttribute('data-ad-json') || 'null'); } catch (e) {} }
    // Layer 2: JSON-LD Car/Product (price, seller locality, images).
    var scripts = doc.getElementsByTagName('script');
    for (var s = 0; s < scripts.length; s++) {
      if ((scripts[s].getAttribute('type') || '') !== 'application/ld+json') continue;
      var ld = null;
      try { ld = JSON.parse(scripts[s].textContent || ''); } catch (e) {}
      if (!ld) continue;
      var offer = ld.offers;
      if (offer) {
        rec.ld_price = offer.price != null ? Number(offer.price) : null;
        var sel = offer.seller;
        if (sel) {
          rec.ld_seller = sel.name || null;
          rec.locality = (sel.address && sel.address.addressLocality) || null;
        }
      }
      if (ld.image) rec.image_count = Object.prototype.toString.call(ld.image) === '[object Array]' ? ld.image.length : 1;
    }
    // Layer 3: vehicle-info-box spec pairs.
    var pairs = {};
    var boxes = doc.getElementsByClassName('vehicle-info-box');
    for (var b = 0; b < boxes.length; b++) {
      var lab = boxes[b].getElementsByClassName('vehicle-info-box__vehicle-info')[0];
      var val = boxes[b].getElementsByClassName('vehicle-info-box__vehicle-det')[0];
      if (!lab || !val) continue;
      var lname = collapse(lab.textContent);
      var vname = collapse(val.textContent);
      if (!lname || !vname) continue;
      pairs[lname] = vname;
      if (lname.toLowerCase() === 'katsastettu') rec.katsastettu_raw = vname;
    }
    rec.spec_pairs = pairs;
    // Layer 4: free-text notes.
    var fn = doc.getElementById('fullNote');
    var sn = doc.getElementsByClassName('short-note-disc');
    rec.notes_text = collapse(fn ? fn.textContent : (sn[0] ? sn[0].textContent : ''));
    // Layer 4b: unique-selling-point highlight boxes - carry facts absent from
    // notes_text (e.g. "Siita vuoden leimalla"), verified live 2026-12-28.
    var usps = doc.getElementsByClassName('unique-selling-point');
    var uspTxt = '';
    for (var u = 0; u < usps.length; u++) uspTxt += ' ' + collapse(usps[u].textContent);
    rec.usp_text = uspTxt;
    // Layer 4c: the site renders this ad-header badge ONLY for ads declared
    // "Ei tieliikennekelpoinen" (verified 2026-12-28: the sole text variant
    // across 1705 raw ads). Seppo ruling: same effect as missing inspection.
    var rw = doc.getElementsByClassName('details-page-header__road-worthy');
    rec.road_worthy_badge = rw[0] ? collapse(rw[0].textContent) : '';
    var h1 = doc.getElementsByTagName('h1');
    rec.title = h1[0] ? collapse(h1[0].textContent) : '';
    out.push(rec);
  }
  return { records: out };
})();)";

		// Transient geckodriver wedges (HTTP 405 with empty body) have been
		// observed to self-heal after a short pause; retry before giving up.
		Value res;
		String err;
		Value parsed;
		bool have_result = false;
		for (int attempt = 0; attempt < 3 && !have_result; attempt++) {
			if (attempt > 0) {
				GetAriaLogger(site_name).Warning("Retrying detail chunk (attempt " +
					Format("%d", attempt + 1) + ") at target " + Format("%d", pos));
				Sleep(8000);
			}
			try { res = navigator.Eval(script); }
			catch (const Exc& e) {
				fatal_err = "detail eval exception at target " + Format("%d", pos) + ": " + String(e);
				GetAriaLogger(site_name).Error(fatal_err);
				continue;
			}
			parsed = ParseEvalResult(res, err);
			if (err.IsEmpty()) have_result = true;
			else { fatal_err = err; GetAriaLogger(site_name).Error("Detail chunk error: " + err); }
		}
		if (!have_result) break;
		ValueArray records;
		{
			Value rv0 = MVal(parsed, "records");
			if (rv0.Is<ValueArray>()) records = (ValueArray)rv0;
		}

		for (int ri = 0; ri < records.GetCount(); ri++) {
			Value rv = records[ri];
			String id = StrVal(rv, "id");
			if (id.IsEmpty()) continue;
			Value rerr = MVal(rv, "error");
			if (!rerr.IsNull()) {
				failed++;
				GetAriaLogger(site_name).Error("Ad " + id + " failed: " +
					(rerr.Is<String>() ? (String)rerr : "?"));
				continue;
			}
			// Byte-exact raw capture + slot cleanup.
			try {
				Value hv = navigator.Eval(String("return window.__ntvAds['") + id + String("'] || '';"));
				String raw_html = hv.Is<String>() ? (String)hv : String();
				if (!raw_html.IsEmpty())
					SaveFile(AppendFileName(raw_dir, "ad-" + id + ".html"), raw_html);
				navigator.Eval(String("window.__ntvAds['") + id + String("'] = null; return 1;"));
			} catch (const Exc& e) {
				GetAriaLogger(site_name).Warning("Raw pull failed for ad " + id + ": " + String(e));
			}

			// Flatten extraction layers into one scoring-friendly record.
			ValueMap line;
			line.Set("id", id);
			line.Set("url", StrVal(rv, "url"));
			line.Set("title", SanitizeText(StrVal(rv, "title")));
			Value aj = MVal(rv, "ad_json");
			if (!aj.IsNull()) {
				String brand = StrVal(aj, "item_brand");
				if (!brand.IsEmpty()) line.Set("brand", brand);
				String variant = StrVal(aj, "item_variant");
				if (!variant.IsEmpty()) line.Set("model", variant);
				Value y = MVal(aj, "item_year_model");
				if (!y.IsNull()) line.Set("year", (int)(double)y);
				Value pr = MVal(aj, "item_vehicle_price");
				if (!pr.IsNull()) line.Set("price_eur", (int)(double)pr);
				Value km = MVal(aj, "item_mileage");
				if (!km.IsNull()) line.Set("mileage_km", (int)(double)km);
				String fuel = StrVal(aj, "item_power_type");
				if (!fuel.IsEmpty()) line.Set("fuel", fuel);
				String seller = StrVal(aj, "item_seller");
				if (!seller.IsEmpty()) {
					bool priv = seller == "Private seller";
					line.Set("seller", seller);
					line.Set("seller_private", priv);
					line.Set("seller_type", priv ? String("private") : String("dealer"));
				}
				String status = StrVal(aj, "item_ad_status");
				if (!status.IsEmpty()) line.Set("ad_status", status);
				Value cr = MVal(aj, "condition_inspection_report");
				if (!cr.IsNull()) line.Set("inspection_report", (bool)cr);
			}
			Value ldp = MVal(rv, "ld_price");
			if (!ldp.IsNull() && line["price_eur"].IsNull())
				line.Set("price_eur", (int)(double)ldp);
			String loc = StrVal(rv, "locality");
			if (!loc.IsEmpty()) line.Set("locality", SanitizeText(loc));
			Value ic = MVal(rv, "image_count");
			if (!ic.IsNull()) line.Set("image_count", (int)(double)ic);
			String kats = StrVal(rv, "katsastettu_raw");
			if (!kats.IsEmpty()) line.Set("katsastettu_raw", SanitizeText(kats));
			Value sp = MVal(rv, "spec_pairs");
			if (sp.Is<ValueMap>()) {
				line.Set("spec_pairs", sp); // full pairs kept for offline re-scoring
				ValueMap svm = sp;
				bool got_reg = false;
				for (int ki = 0; ki < svm.GetCount(); ki++) {
					String kname = svm.GetKey(ki);
					String kval = svm[kname].Is<String>() ? (String)svm[kname] : String();
					String lk = ToLower(kname);
					if (!got_reg && lk == "rekisterinumero" && !kval.IsEmpty()) {
						line.Set("registration", SanitizeText(kval));
						got_reg = true;
					}
					if (lk == "moottori" && !kval.IsEmpty() && line["engine_disp_l"].IsNull()) {
						double disp = ParseDisplacementLiters(kval);
						if (disp > 0) line.Set("engine_disp_l", disp);
					}
					if (lk == "korimalli" && !kval.IsEmpty() && line["korimalli"].IsNull())
						line.Set("korimalli", SanitizeText(kval));
				}
			}
			line.Set("notes_text", SanitizeText(StrVal(rv, "notes_text")));
			String usp = StrVal(rv, "usp_text");
			if (!TrimBoth(usp).IsEmpty()) line.Set("usp_text", SanitizeText(usp));
			String rw = StrVal(rv, "road_worthy_badge");
			line.Set("road_worthy_badge", TrimBoth(rw).IsEmpty() ? String() : SanitizeText(rw));
			line.Set("collected_at", FormatTime(GetSysTime(), "YYYY-MM-DD HH:mm:ss"));

			done_ids.Add(id, 1);
			detail_lines.Add(AsJSON(line));
			fetched++;
			SaveFile(details_file, JoinLines(detail_lines)); // incremental + idempotent
			GetAriaLogger(site_name).Info("Detail captured: " + id);
			Sleep(kChunkGapMs);
		}
		pos = end;
	}

	ValueMap result;
	result.Set("fetched", fetched);
	result.Set("failed", failed);
	result.Set("skipped_existing", skipped_existing);
	int pending_after = total_pending - fetched;
	if (pending_after < 0) pending_after = 0;
	result.Set("pending_after", pending_after);
	result.Set("details_file", details_file);
	if (!fatal_err.IsEmpty()) result.Set("error", fatal_err);
	return result;
}

// ------------------------------------------------- offline spec enrichment ---

String NettiautoScraper::ExtractSpecBoxValue(const String& html, const String& label) {
	String needle = String(">") + label + "</div>";
	int li = 0;
	while (true) {
		int found = html.Find(needle, li);
		if (found < 0) break;
		int vi = html.Find("vehicle-info-box__vehicle-det", found);
		if (vi < 0) break;
		int vs = html.Find('>', vi);
		if (vs < 0) break;
		vs++;
		int ve = html.Find("</div>", vs);
		if (ve < 0) break;
		String val = html.Mid(vs, ve - vs);
		val.Replace("&nbsp;", " ");
		String out;
		bool in_space = false;
		for (int i = 0; i < val.GetLength(); i++) {
			char c = val[i];
			if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
				if (!in_space && !out.IsEmpty()) out.Cat(' ');
				in_space = true;
			}
			else { out.Cat(c); in_space = false; }
		}
		out = TrimBoth(out);
		if (!out.IsEmpty()) return out;
		li = found + needle.GetLength();
	}
	return "";
}

double NettiautoScraper::ParseDisplacementLiters(const String& value) {
	String t = ToLower(value);
	int n = t.GetLength(), i = 0;
	while (i < n) {
		char c = t[i];
		if ((c >= '0' && c <= '9') || c == ',' || c == '.') {
			String num;
			int j = i;
			while (j < n && ((t[j] >= '0' && t[j] <= '9') || t[j] == ',' || t[j] == '.')) {
				num.Cat(t[j]);
				j++;
			}
			String norm = num;
			norm.Replace(",", ".");
			double d = ScanDouble(norm);
			i = j;
			if (d <= 0) continue;
			if (d >= 500 && d <= 10000) d /= 1000.0; // "1598 cm3"-style token
			if (d > 8) continue;                     // implausible as liters
			return d;
		}
		i++;
	}
	return 0;
}

String NettiautoScraper::ExtractUniqueSellingPoints(const String& html) {
	String needle = "unique-selling-point";
	String out;
	int li = 0;
	while (true) {
		int p = html.Find(needle, li);
		if (p < 0) break;
		int s = html.Find('>', p);
		if (s < 0) break;
		s++;
		int e = html.Find("</div>", s);
		if (e < 0) break;
		String seg = html.Mid(s, e - s);
		// Crude tag strip: drop everything between < and >, keep text runs.
		String clean;
		bool in_tag = false;
		for (int i = 0; i < seg.GetLength(); i++) {
			char c = seg[i];
			if (c == '<') in_tag = true;
			else if (c == '>') in_tag = false;
			else if (!in_tag) clean.Cat(c);
		}
		clean.Replace("&nbsp;", " ");
		String collapsed;
		bool in_space = false;
		for (int i = 0; i < clean.GetLength(); i++) {
			char c = clean[i];
			if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
				if (!in_space && !collapsed.IsEmpty()) collapsed.Cat(' ');
				in_space = true;
			}
			else { collapsed.Cat(c); in_space = false; }
		}
		collapsed = TrimBoth(collapsed);
		if (!collapsed.IsEmpty()) {
			if (!out.IsEmpty()) out << " ";
			out << collapsed;
		}
		li = e + 6;
	}
	return out;
}

String NettiautoScraper::ExtractRoadWorthyBadge(const String& html) {
	// The badge div carries class "details-page-header__road-worthy" and only
	// ever contains "Ei tieliikennekelpoinen" (corpus-verified 2026-12-28).
	String needle = "details-page-header__road-worthy";
	int p = html.Find(needle);
	if (p < 0) return "";
	int s = html.Find('>', p);
	if (s < 0) return "";
	s++;
	int e = html.Find("</div>", s);
	if (e < 0) return "";
	String seg = html.Mid(s, e - s);
	String clean;
	bool in_tag = false;
	for (int i = 0; i < seg.GetLength(); i++) {
		char c = seg[i];
		if (c == '<') in_tag = true;
		else if (c == '>') in_tag = false;
		else if (!in_tag) clean.Cat(c);
	}
	clean.Replace("&nbsp;", " ");
	String collapsed;
	bool in_space = false;
	for (int i = 0; i < clean.GetLength(); i++) {
		char c = clean[i];
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			if (!in_space && !collapsed.IsEmpty()) collapsed.Cat(' ');
			in_space = true;
		}
		else { collapsed.Cat(c); in_space = false; }
	}
	return TrimBoth(collapsed);
}

long NettiautoScraper::ParseMileageKmValue(const String& value) {
	long km = 0;
	bool any = false;
	for (int i = 0; i < value.GetLength(); i++) {
		char c = value[i];
		if (c < '0' || c > '9') continue;
		km = km * 10 + (c - '0');
		if (km > 2000000) { km = 2000000; break; }
		any = true;
	}
	return any ? km : 0;
}

Value NettiautoScraper::EnrichRun(const String& run_dir) {
	ValueMap fail;
	fail.Set("error", String("enrich-failed"));
	String details_file = AppendFileName(run_dir, "details.jsonl");
	if (!FileExists(details_file)) { fail.Set("error", "no details.jsonl"); return fail; }
	String raw_dir = AppendFileName(run_dir, "raw");

	Vector<ValueMap> recs;
	Vector<String> src_lines;
	SplitLines(LoadFile(details_file), src_lines);
	int parsed_bad = 0;
	for (int i = 0; i < src_lines.GetCount(); i++) {
		const String& jl = src_lines[i];
		if (TrimBoth(jl).IsEmpty()) continue;
		Value v = ParseJSON(jl.Begin());
		if (!v.Is<ValueMap>()) { parsed_bad++; continue; }
		recs.Add((ValueMap)v);
	}

	int disp_added = 0, km_filled = 0, body_filled = 0, usp_filled = 0, missing_raw = 0;
	int not_roadworthy = 0;
	Vector<String> out_lines;
	for (int i = 0; i < recs.GetCount(); i++) {
		ValueMap& rec = recs[i];
		bool need_disp = rec["engine_disp_l"].IsNull();
		bool need_km   = rec["mileage_km"].IsNull();
		bool need_body = rec["korimalli"].IsNull();
		bool need_usp  = rec["usp_text"].IsNull();
		bool need_rw   = rec["road_worthy_badge"].IsNull();
		if (need_disp || need_km || need_body || need_usp || need_rw) {
			Value idv = rec["id"];
			String id = idv.Is<String>() ? (String)idv : String();
			String rawf = AppendFileName(raw_dir, "ad-" + id + ".html");
			if (id.IsEmpty() || !FileExists(rawf)) missing_raw++;
			else {
				String html = LoadFile(rawf);
				if (need_disp) {
					double d = ParseDisplacementLiters(ExtractSpecBoxValue(html, "Moottori"));
					if (d > 0) { rec.Set("engine_disp_l", d); disp_added++; }
				}
				if (need_km) {
					long km = ParseMileageKmValue(ExtractSpecBoxValue(html, "Mittarilukema"));
					if (km >= 1000) { rec.Set("mileage_km", (int)km); km_filled++; }
				}
				if (need_body) {
					String km_val = ExtractSpecBoxValue(html, "Korimalli");
					if (!km_val.IsEmpty()) { rec.Set("korimalli", SanitizeText(km_val)); body_filled++; }
				}
				if (need_usp) {
					String usp = ExtractUniqueSellingPoints(html);
					if (!usp.IsEmpty()) { rec.Set("usp_text", usp); usp_filled++; }
				}
				if (need_rw) {
					// Set even when empty so re-runs treat the field as processed.
					String rw = ExtractRoadWorthyBadge(html);
					rec.Set("road_worthy_badge", rw);
					if (!rw.IsEmpty()) not_roadworthy++;
				}
			}
		}
		out_lines.Add(AsJSON(rec));
	}

	String out_file = AppendFileName(run_dir, "details-enriched.jsonl");
	SaveFile(out_file, JoinLines(out_lines));
	ValueMap res;
	res.Set("records", recs.GetCount());
	res.Set("disp_added", disp_added);
	res.Set("km_filled", km_filled);
	res.Set("body_filled", body_filled);
	res.Set("usp_filled", usp_filled);
	res.Set("not_roadworthy", not_roadworthy);
	res.Set("missing_raw", missing_raw);
	res.Set("parse_skipped", parsed_bad);
	res.Set("output", out_file);
	return res;
}

END_UPP_NAMESPACE