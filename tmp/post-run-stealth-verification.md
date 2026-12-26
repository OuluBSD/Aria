# Post-run stealth verification — 2026-12-26 12:2x (authoritative, re-run)

Binary: artifact of CI run 51922114890 (head adc3183 = ed228ab visible-default +
1352b99 webdriver prototype-getter + adc3183 history-flood throttle), SHA-256
9dffa85522c5de70a1de1e6db9b20a542346397bb2371d10ef65f3879510033a, deployed to
repo bin\ and C:\Users\sblo\OuluBSD\ff-history\ (hash-verified both).

Note: the first automated pipeline run (12:15) FAILED SILENTLY on deployment —
`gh run download` aborted mid-extraction ("bz2.dll: file exists"), leaving the
OLD build in place; its probe invocations were also malformed (missing URL
argument, so `eval` was parsed as a URL). Detected via session-file evidence
("headless":true proved the old binary), recovered with a clean download to an
empty dir + hash comparison, then re-ran everything below correctly.

## Live probes (fresh visible session, session file "headless":false)

### Probe A — Navigator.prototype descriptor shape
Eval: getOwnPropertyDescriptor(Navigator.prototype,'webdriver') → typeof get/set
Result: **function,undefined** — PASS (get-only accessor present on the prototype;
the old instance-level patch is gone)

### Probe B — value semantics
Eval: navigator.webdriver===false ? 1 : 0
Result: **1** — PASS (strict false, matching an undriven real browser)

### Probe C — history flood throttle
Eval: 300 rapid history.replaceState() calls, counting applied
Result: **200** — PASS (exactly Chromium's ~200/10s budget; the old build let
all 300 through, which was the fingerprint tell)

### Visible-by-default check
Session store after plain `navigator <url>`: {"headless":false}; one firefox
process carried a window title — PASS (ed228ab ruling honored).

Operator next step: re-run Seppo's fingerprint checker against this build —
both prior findings (navigator.webdriver descriptor, ipcFloodingProtection)
should now read clean.

Remaining dataset item (separate from stealth): one missing calendar week
feb23.2026 from the completed full-history pull (done=1042 failed=1, 92,857
events, Forex.bin 11.8 MB). Top-up command when convenient:
`AriaCLI.exe forex backfill 2026-02-23 2026-03-01` (~7 s; needs a browser
session, i.e. no other Firefox running at that moment).