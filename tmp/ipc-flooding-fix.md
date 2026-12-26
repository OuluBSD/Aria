# ipcFloodingProtection fix — history-flood throttle in stealth blob

Date: 2026-12-26 · Repo: OuluBSD/Aria · File: `WebDriver/StealthJS.h` (`GetStealthJS()`)
Commit: `adc3183` — "fix(WebDriver): mimic Chromium history-flood throttling in stealth blob"
(preceded by `1352b99`, navigator.webdriver prototype-getter fix — untouched)

## Finding (verbatim from Seppo's fingerprint checker)

> ipcFloodingProtection — 295 ms — All 300 rapid history.replaceState() calls went
> through. Chrome ignores them after 200 within 10 seconds, unless it runs with
> --disable-ipc-flooding-protection (a Puppeteer and Playwright default). Use
> rebrowser-patches to fix it. Evidence JSON: {"applied": 300}

## Diagnosis

Real Chromium silently IGNORES history manipulation beyond ~200 push/replace-state
calls within a rolling 10-second window unless launched with
`--disable-ipc-flooding-protection` — a flag Puppeteer/Playwright set by default.
Checkers therefore treat "all 300 calls got through" as an automation tell. Our
target is stealth-patched Firefox driven by geckodriver, which has no CLI-flag
equivalent, so the only correct lever is a page-context JS mimic injected by the
existing stealth blob.

## Fix

Added a sliding-window limiter around `history.replaceState` AND `history.pushState`
in `GetStealthJS()`:

```js
const HIST_FLOOD_WINDOW_MS = 10000; // Chromium's rolling window
const HIST_FLOOD_MAX_CALLS = 200;   // Chromium's per-window budget
const histCallStamps = [];
const histAdmit = function() {
    const now = Date.now();
    while (histCallStamps.length && now - histCallStamps[0] >= HIST_FLOOD_WINDOW_MS)
        histCallStamps.shift(); // drop entries outside the window
    if (histCallStamps.length >= HIST_FLOOD_MAX_CALLS) return false;
    histCallStamps.push(now);
    return true;
};
const maskedReplaceState = function replaceState(state, title, url) {
    if (!histAdmit()) return; // over budget: drop silently, never throw
    return History.prototype.replaceState.apply(this, arguments);
};
// (maskedPushState mirrors this; both installed via Object.defineProperty on the
//  history INSTANCE with {writable:true, enumerable:false, configurable:true},
//  with a plain-assignment try/catch fallback chain for non-configurable engines)
```

The `Function.prototype.toString` trap gained identity checks for both wrappers,
alongside the existing `webdriverGetter` / `maskedGetParameter` entries:

```js
if (this === maskedReplaceState) return 'function replaceState() { [native code] }';
if (this === maskedPushState) return 'function pushState() { [native code] }';
```

### Before

No history patching at all — all rapid `replaceState()`/`pushState()` calls reached
the engine unthrottled (`{"applied": 300}` from the checker probe).

### After

Burst of 300 rapid `replaceState()` calls → first 200 pass through unchanged
(correct `this`, args, native prototype method invoked); calls 201–300 are silently
dropped (return `undefined`, never throw) — mirroring Chromium's observed semantics.

## Throttle semantics chosen, and why

- **Constants 200 / 10 000 ms** — cited in comments to Chromium's IPC flooding
  protection (the history-manipulation throttle Puppeteer/Playwright disable via
  `--disable-ipc-flooding-protection`). Numbers match the checker's stated contract.
- **Sliding window, prune-on-admit** — timestamps kept in an array; entries ≥10 s old
  are pruned before each admission test. Dropped calls are NOT recorded, exactly like
  Chromium: once a burst ends, the window slides and normal traffic flows again.
- **Shared budget across BOTH methods** — one timestamp array serves replaceState and
  pushState, because Chromium's protection counts history manipulations per frame, not
  per-method quotas. Normal human traffic never approaches 200 writes in 10 s, so
  nothing legitimate is ever dropped. Nothing else is throttled.
- **Instance placement, `{value, writable:true, enumerable:false, configurable:true}`**
  — a real browser keeps these methods on `History.prototype` with no own-instance copy,
  so any instance patch is inherently an anomaly; of the options, `enumerable:false`
  keeps `for..in` / `Object.keys(history)` output byte-identical to native (the most
  visible iteration surface), while writable/configurable mirror WebIDL operation
  attribute flags so descriptor-flag comparison reads normal. Justified in-code.
- **Call-through to `History.prototype.*` natives**, not to captured instance methods —
  keeps the patch idempotent under re-injection into the same realm (a stacked wrapper
  would otherwise double-consume the shared budget per call) and preserves `this`/args.
- **Named inner functions** (`function replaceState(...)`) + named const handles —
  `.name` reads native-looking ("replaceState"/"pushState"), `.length` is 3 like native,
  and the toString trap reports `[native code]` for stringification.
- **Fallback chain** — defineProperty first; on failure (non-configurable history props)
  plain assignment; on further failure the unthrottled natives remain (degrading to
  "checker sees a tell" beats breaking pages).

## Verification performed (local, no toolchain)

- Extracted the raw-string blob to `tmp/stealth_check.js`; asserted no premature `)"`
  terminator; zero space-indented lines (tabs preserved).
- `node --check tmp/stealth_check.js` → syntax OK (Node v26.15.1).
- Node smoke test `tmp/ipc_probe_test.js` (mocks browser globals, injects the blob):
  - descriptors: `writable=true enumerable=false configurable=true` for both methods
  - appearance: `name="replaceState"`/`"pushState"`, `length=3`,
    `String(fn)` → `function replaceState() { [native code] }` (and pushState)
  - `Object.keys(history)` does not include the methods
  - 300-call burst → **appliedReplace=200**, remaining 100 dropped without throwing
  - passthrough correctness: native stub received `this===history` and exact args
  - shared budget: 10 immediate pushState calls after the burst → 0 applied
  - sliding-window recovery: clock jumped +11 s → next 5 replaceState calls all applied
  - Result: SMOKE_TEST_PASS

## Live-verification plan (operator)

1. Wait for the active multi-hour scraping run to finish (~12:15 local); do not disturb
   the running AriaCLI/firefox/geckodriver processes before that.
2. Rebuild/deploy the AriaCLI binary from green CI output per repo deploy conventions
   (bin\ canonical, rename-swap) so the next session picks up the new stealth blob.
3. Restart a session (new ApplyStealthJS injections happen per navigation) and re-run
   the fingerprint checker's 300-call `history.replaceState()` probe.
4. Expected result: evidence JSON shows `applied <= ~200` (typically exactly 200 when
   fired as one burst); the residual ~100 calls are dropped silently. Checker item
   `ipcFloodingProtection` should pass.
5. Optional regression glance: normal site navigation (which performs very few history
   writes) must be unaffected — no dropped-state symptoms on real pages.

## CI

- Workflow: "Aria CI" (GitHub Actions), run id **51922114890** for commit adc3183.
- Conclusion: **success** — all matrix jobs passed:
  POSIX ubuntu clang++ (2m19s), Windows MSVC incl. AriaCLI build+artifact (6m49s),
  POSIX ubuntu g++ (3m2s), macOS clang++ (2m6s). Completed ~7 min after push.
- Repro artifacts kept in gitignored tmp/: `stealth_check.js` (extracted blob) and
  `ipc_probe_test.js` (Node smoke test above).