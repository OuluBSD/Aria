# navigator.webdriver descriptor fix — WebDriver/StealthJS.h

Date: 2026-12-26 · Commit: `1352b99` (`fix(WebDriver): restore native navigator.webdriver prototype-getter shape`)

## The finding

From Seppo's fingerprint checker run against our automation Firefox:

> "navigator.webdriver descriptor — suspicious Missing — Every current browser defines webdriver as a getter on Navigator.prototype. A property that is missing, moved or rewritten was patched."

## Diagnosis

`GetStealthJS()` in `WebDriver/StealthJS.h` returned a JS blob whose first statement installed an **instance-level** accessor directly on the `navigator` object:

```js
Object.defineProperty(navigator, 'webdriver', {
    get: () => undefined,
    set: () => {},
    configurable: true
});
```

Three deviations from every real browser's native shape:

1. **Location**: the accessor sat on the navigator *instance*, not on `Navigator.prototype`. The checker looks up the descriptor on the prototype; it found nothing there → "Missing / moved".
2. **Shape**: the descriptor carried a stub setter; native `webdriver` is get-only.
3. **Value**: the getter returned `undefined`; an undriven real browser reads `false`.

Secondary defect in the same blob: the `Function.prototype.toString` trap contained a dead line —

```js
if (this === navigator.webdriver) return 'function get webdriver() { [native code] }';
```

— comparing `this` (a function) against `navigator.webdriver` (a *value*) can never fire.

## Before / after

Before (first block of the blob):

```js
try {
    Object.defineProperty(navigator, 'webdriver', {
        get: () => undefined,
        set: () => {},
        configurable: true
    });
} catch (e) {}
```

After:

```js
const webdriverGetter = function() { return false; };
try {
    var nativeWdDesc = Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver');
    // nativeWdDesc is undefined on engines whose prototype carries no
    // webdriver getter (older Firefox builds shipped none). Even then,
    // placing the accessor on the prototype stays closer to the native
    // shape than an own-instance property would, so we redefine
    // unconditionally and keep no instance-level fallback.
    Object.defineProperty(Navigator.prototype, 'webdriver', {
        get: webdriverGetter,
        configurable: true,
        enumerable: true
    });
} catch (e) {}
```

And the toString trap now masks exactly the two patched functions:

```js
if (this === Function.prototype.toString) return 'function toString() { [native code] }';
if (this === webdriverGetter) return 'function get webdriver() { [native code] }';
if (this === maskedGetParameter) return 'function getParameter() { [native code] }';
return toString.call(this);
```

(the anonymous WebGL replacement was renamed to the named handle `maskedGetParameter` so the trap can recognize it).

## Rationale for descriptor choices

- **Prototype vs instance**: descriptor-based fingerprinters compare *where* a property lives and its full shape, not just its value. An own-instance accessor leaves the prototype lookup empty — precisely the "Missing" signal flagged. Prototype placement matches Chromium-family and modern Firefox.
- **No instance-level fallback**: older Firefox builds ship no prototype getter at all; even there, defining on the prototype is strictly closer to native shape than an own-instance property, so the unconditional prototype redefinition subsumes any fallback. The pre-inspection (`getOwnPropertyDescriptor`) documents whether the engine natively had it; the redefinition is needed regardless because geckodriver-driven Firefox reports `true` natively.
- **Get-only (no setter)**: matches native; writes are silently ignored, as the spec dictates.
- **`false`, not `undefined`**: an undriven real browser reads `false`; `undefined` is itself a tell.
- **`configurable: true, enumerable: true`**: mirrors Chromium's native descriptor flags.

Scope discipline: only the webdriver block, the WebGL replacement (named handle), and the two toString mask lines were touched — the dead-line removal plus masking the two patched functions the task called out. No general toString overhaul.

## Verification

- JS blob extracted from the C++ raw string and checked with `node --check`: **SYNTAX_OK**.
- Only one `)"` sequence exists in the file (the raw-string terminator), so the raw literal cannot terminate early.
- Header-only change; no link-surface impact expected.
- Push verified: `git ls-remote origin main` = `1352b991edc98d136e45adaa148b41b83736467f`; `git status -sb` shows no `[ahead]`.

## CI

- Workflow: **Aria CI**, run id **51920302772** (branch main, event push, commit 1352b99).
- Conclusion: **success** (completed; all four jobs passed — macOS/clang++, Ubuntu/g++, Ubuntu/clang++, Windows/MSVC; run wall time ≈ 10 min)

## Live verification plan (after the current scraping run ends)

The running session predates this fix (stealth JS is injected per-session via `Session::Execute(GetStealthJS(), ...)`), so probes below must happen in a **newly launched** automated Firefox session:

1. Confirm the new build/binary containing this header is deployed by the operator first.
2. Probe the descriptor shape (expected: `{get: ƒ, set: undefined, enumerable: true, configurable: true}`, get returns `false`):

   ```js
   JSON.stringify({
       proto: Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver') ? {
           hasGet: typeof Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver').get === 'function',
           hasSet: !!Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver').set,
           enumerable: Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver').enumerable,
           configurable: Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver').configurable
       } : null,
       ownProp: Object.prototype.hasOwnProperty.call(navigator, 'webdriver'),
       value: navigator.webdriver,
       getterSrc: String(Object.getOwnPropertyDescriptor(Navigator.prototype, 'webdriver').get)
   })
   ```

   Expectations: `proto.hasGet === true`, `proto.hasSet === false`, `ownProp === false`, `value === false`, `getterSrc` contains `[native code]`.
3. Sanity probe: `('webdriver' in navigator)` → `true`.
4. Re-run Seppo's fingerprint checker against the fresh session and confirm the "navigator.webdriver descriptor" row flips to clean.