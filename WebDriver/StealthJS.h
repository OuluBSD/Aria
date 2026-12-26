#ifndef _WebDriver_StealthJS_h_
#define _WebDriver_StealthJS_h_

#include <Core/Core.h>

NAMESPACE_UPP

inline const char* GetStealthJS() {
	return R"(
		// --- navigator.webdriver ---
		// Every current browser defines navigator.webdriver as a GET-ONLY
		// accessor living on Navigator.prototype (it reads false when the
		// browser is not automated). The previous patch installed an
		// instance-level accessor on the navigator object instead -- with a
		// stub setter and value undefined -- which left the prototype getter
		// looking "missing/moved": descriptor-shape fingerprinters flag
		// location and shape differences, not merely the value. Fix: redefine
		// the accessor on the prototype, matching the native shape:
		//   - get-only, no setter (assignment is silently ignored)
		//   - returns false, not undefined (what a real undriven browser
		//     reports; undefined is itself a tell)
		//   - configurable + enumerable, mirroring Chromium's native flags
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
		if (window.chrome) delete window.chrome;
		if (window.cdc_adoQtmx083120120533123) delete window.cdc_adoQtmx083120120533123;
		const mockPlugins = [
			{ name: 'PDF Viewer', filename: 'internal-pdf-viewer', description: 'Portable Document Format' },
			{ name: 'Chrome PDF Viewer', filename: 'mhjfbmdgcfjbbpaeojofohoefgiehjai', description: '' },
			{ name: 'Native Client', filename: 'internal-nacl-plugin', description: '' }
		];
		mockPlugins.length = 3;
		try { Object.defineProperty(navigator, 'plugins', { get: () => mockPlugins }); } catch (e) {}
		try { Object.defineProperty(navigator, 'languages', { get: () => ['en-US', 'en'] }); } catch (e) {}
		try { Object.defineProperty(navigator, 'hardwareConcurrency', { get: () => 4 }); } catch (e) {}

		// --- history.pushState / history.replaceState flood throttle ---
		// Chromium ships an IPC flooding protection around history
		// manipulation: beyond ~200 pushState()/replaceState() calls inside a
		// rolling 10-second window it silently IGNORES further calls -- no
		// exception, the call simply has no effect. Puppeteer and Playwright
		// launch their browsers with --disable-ipc-flooding-protection, so an
		// automation browser lets EVERY one of N rapid history calls succeed;
		// fingerprint checkers exploit exactly that (fire 300 replaceState()
		// calls and expect ~200 to land -- all 300 getting through is itself
		// the tell). Geckodriver/Firefox offers no CLI-flag equivalent, so
		// the only lever is mimicking Chromium's semantics in page context:
		// drop over-budget calls silently, never throw.
		const HIST_FLOOD_WINDOW_MS = 10000; // Chromium's rolling window
		const HIST_FLOOD_MAX_CALLS = 200;   // Chromium's per-window budget
		// ONE shared budget for both methods: Chromium's protection counts
		// history manipulations per frame rather than enforcing per-method
		// quotas. Real human traffic never approaches 200 writes in 10 s, so
		// nothing legitimate is ever dropped.
		const histCallStamps = [];
		// Sliding-window limiter: prune timestamps that aged out of the
		// window, then admit the call while fewer than budget entries remain.
		// Dropped calls are NOT recorded, mirroring Chromium: once the burst
		// passes, the window slides and normal traffic flows again.
		const histAdmit = function() {
			const now = Date.now();
			while (histCallStamps.length && now - histCallStamps[0] >= HIST_FLOOD_WINDOW_MS)
				histCallStamps.shift(); // drop entries outside the window
			if (histCallStamps.length >= HIST_FLOOD_MAX_CALLS) return false;
			histCallStamps.push(now);
			return true;
		};
		// Inner names match the native method names so .name reads stay
		// native-looking even if a checker inspects the property directly.
		// Call through to the untouched NATIVE prototype methods instead of
		// the current instance properties: calling History.prototype.* keeps
		// this patch idempotent if the blob is ever re-injected into the same
		// realm (a stacked second wrapper would otherwise consume the shared
		// budget twice per call), and preserves correct |this| + arguments.
		const maskedReplaceState = function replaceState(state, title, url) {
			if (!histAdmit()) return; // over budget: drop silently, never throw
			return History.prototype.replaceState.apply(this, arguments);
		};
		const maskedPushState = function pushState(state, title, url) {
			if (!histAdmit()) return; // over budget: drop silently, never throw
			return History.prototype.pushState.apply(this, arguments);
		};
		try {
			// Placement rationale: a real browser keeps these methods on
			// History.prototype with NO own-instance copy at all, so any
			// instance-level patch is an anomaly some descriptor checker
			// could spot. Of the available choices, enumerable:false is the
			// least conspicuous -- for..in / Object.keys iteration over the
			// history object stays byte-identical to native -- while
			// writable/configurable:true mirror the attribute flags WebIDL
			// operations carry, so a flags comparison also reads normal.
			Object.defineProperty(history, 'replaceState', {
				value: maskedReplaceState,
				writable: true,
				enumerable: false,
				configurable: true
			});
			Object.defineProperty(history, 'pushState', {
				value: maskedPushState,
				writable: true,
				enumerable: false,
				configurable: true
			});
		} catch (e) {
			// Engines exposing history props as non-configurable: fall back to
			// plain assignment, and if even that fails leave the unthrottled
			// natives in place -- degrading to "a checker sees a tell" beats
			// breaking every page's history handling.
			try { history.replaceState = maskedReplaceState; } catch (e2) {}
			try { history.pushState = maskedPushState; } catch (e3) {}
		}

		// Mock Page Visibility API and Focus
		try {
			Object.defineProperty(document, 'hidden', { get: () => false, configurable: true });
			Object.defineProperty(document, 'visibilityState', { get: () => 'visible', configurable: true });
			Object.defineProperty(document, 'webkitHidden', { get: () => false, configurable: true });
			document.hasFocus = () => true;
		} catch (e) {}

		// Block blur events and visibility changes that might throttle the page
		const blockEvent = (e) => {
			e.stopImmediatePropagation();
			if (e.type === 'visibilitychange' || e.type === 'webkitvisibilitychange') {
				// Re-dispatch as visible if needed? Usually overriding properties is enough.
			}
		};
		window.addEventListener('visibilitychange', blockEvent, true);
		window.addEventListener('webkitvisibilitychange', blockEvent, true);
		window.addEventListener('blur', blockEvent, true);
		window.addEventListener('focusout', blockEvent, true);

		const getParameter = WebGLRenderingContext.prototype.getParameter;
		// Keep a named handle on the replacement so the toString trap below
		// can recognize it: fingerprinters that stringify prototype methods
		// would otherwise see our source instead of '[native code]'.
		const maskedGetParameter = function(parameter) {
			if (parameter === 37445) return 'Intel Inc.';
			if (parameter === 37446) return 'Intel Iris OpenGL Engine';
			return getParameter(parameter);
		};
		WebGLRenderingContext.prototype.getParameter = maskedGetParameter;
		const toString = Function.prototype.toString;
		Function.prototype.toString = function() {
			if (this === Function.prototype.toString) return 'function toString() { [native code] }';
			// Mask exactly the patched functions above. (An earlier
			// revision compared |this| against navigator.webdriver, which is
			// a VALUE, not a function, so that comparison never fired.)
			if (this === webdriverGetter) return 'function get webdriver() { [native code] }';
			if (this === maskedGetParameter) return 'function getParameter() { [native code] }';
			if (this === maskedReplaceState) return 'function replaceState() { [native code] }';
			if (this === maskedPushState) return 'function pushState() { [native code] }';
			return toString.call(this);
		};
	)";
}

END_UPP_NAMESPACE

#endif
