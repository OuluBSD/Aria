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
			// Mask exactly the two patched functions above. (An earlier
			// revision compared |this| against navigator.webdriver, which is
			// a VALUE, not a function, so that comparison never fired.)
			if (this === webdriverGetter) return 'function get webdriver() { [native code] }';
			if (this === maskedGetParameter) return 'function getParameter() { [native code] }';
			return toString.call(this);
		};
	)";
}

END_UPP_NAMESPACE

#endif
