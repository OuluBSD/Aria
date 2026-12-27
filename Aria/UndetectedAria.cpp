#include "Aria.h"

NAMESPACE_UPP

void CreateUndetectedFirefoxSession(bool headless, const String& profile_path) {
	AriaNavigator navigator;
	//Forward the caller's profile when given; otherwise the dedicated automation
	//profile (Seppo ruling 2026-12-27), never the user's default browsing profile.
	navigator.StartSession("firefox", headless, true,
		profile_path.IsEmpty() ? GetAutomationProfilePath() : profile_path);
}

END_UPP_NAMESPACE
