# Full-history FF calendar pull — runbook (rev 3, 2026-12-26)

One-shot continuous pull of ForexFactory economic-calendar history,
2007-01-01 through present, using the T9 `?week=` machinery. Dataset and
state live in `C:\Users\sblo\OuluBSD\ff-history\` (outside the repo on
purpose — tmp/ inside the repo is gitignored scratch).

## Attempt history (all logs archived beside the live ones)

- **Attempt 1** (Dec 25, 03:08–03:30): healthy start — ~190 windows scraped
  at a measured ~540/hr, zero failures — then CANCELLED by the task framework
  at 03:30:16 (session-level event, not a site or machine problem; last boot
  was Dec 21). Data reached only the last 25-window checkpoint; no sidecar
  exists (written only at clean completion). Log: backfill-attempt1-cancelled.log.
- **Attempt 2** (Dec 26, ~08:33): instant death, exit code 1 (taskkill later
  reported clean; the harness recorded 1), single log line. Cause chain:
  stale session id in ~/.aria/aria_session_firefox.json
  (from Dec 24) → reconnect correctly failed → StartSession's use_profile
  guard threw SessionError("Close all Firefox instances...") because
  Seppo's freshly restarted Firefox was running. The throw fires before ANY
  logging and panic dialogs are suppressed (-noaskdialogs), so a silent
  exit code 3 was the only trace. Log: backfill-attempt2-stale-session.log.
- **Attempt 3** (08:39): same profile-guard kill (Firefox still open per
  Seppo's restart request). Exit code 3 again. Driver stack separately
  proven healthy: raw POST /session creates a browser in ~5 s.
  Log: backfill-attempt3-failed.log.
- **Attempt 4** (08:44, Seppo ruling: close Firefox for the run): session
  STARTED successfully for the first time (f8cb8a55, user profile
  vfcpefuf.default-release, headless patched binary) and navigated to
  jan1.2007 — then the automation browser CRASHED mid-scrape (Cloudflare
  Turnstile challenge noise in the geckodriver err log; "Exiting due to
  channel error"). The transport-level exception flew straight through the
  backfill loop (whose only failure channel was the bool return) and killed
  the CLI, exit code 3. Log: backfill-attempt4.log.
- **Attempt 5** (08:57, LIVE, hardened binary d360eeb / CI 51911198705):
  relaunched per the procedure above after swapping exe+DLLs into the data
  dir. Health-checked at +80 s: session started, plan 1043 confirmed,
  jan1.2007 extracted 71 events (identical to attempt 1's count —
  deterministic ingest), stepping cleanly through February 2007, CLI alive,
  zero warnings. Tasks: CLI bg_6a0463ce, watcher bg_4ff65002. ETA ~2 h
  from 08:57 → finish ≈ 11:00 local. Watcher restores Seppo's Firefox
  automatically when the CLI exits.

- **Attempt 6** (~09:30, LIVE, same hardened binary d360eeb): attempt 5
  died after ~82 windows (window jul21.2008; driver wedged ready=False —
  likely driver-side crash beyond client reach). Prep: fresh geckodriver on
  :4444 (ready=True), zombie Firefox killed, all firefox.exe clear before
  launch (profile guard), attempt-5 logs archived as *.attempt5.log.
  Tasks: CLI bg_8b1577b6, watcher bg_22b476e2. Health-check +100 s:
  past mar19.2007 with zero warnings, ~65–94 events/window (matches
  baseline); 12 headless firefox procs = automation browser only (no
  visible windows by design). ETA ~2 h from ~09:30 → finish ≈ 11:30 local.
  First real containment test passed mid-run: 09:44 window jun10.2013
  threw HTTP 405 twice on the consent-eval execute call → WARNING logged
  naming the anchor, recover_session ran, watermark PINNED per design,
  loop continued unharmed through jun17/jun24+. Net effect: exactly one
  missing week; fix after completion is a cheap single-window top-up
  (`forex backfill 2013-06-10 2013-06-16`, different tiling origin ⇒
  watermark ignored ⇒ just fetches that week; idempotent ingest), NOT a
  full-range relaunch. Checkpoint 09:50: 405 windows extracted, pace
  ~570/hr holding, ETA ~10:50.

- **Attempt 6 COMPLETED 2026-12-26 12:15** (switched to a VISIBLE browser
  mid-run at Seppo's ruling "the default is non-headless" — killed the
  headless CLI at ~40%, opened a visible session via `nav --headed` on the
  then-current binary, relaunched detached; it attached to the existing
  visible session and rode it home): summary done=1042 skipped=0 failed=1,
  watermark=2026-02-16, **total events=92857**, Forex.bin 11.8 MB. The one
  failure was NOT jun10.2013 (that week refetched fine) but **feb23.2026**:
  a Cloudflare cold-start interstitial on the freshly launched visible
  browser (title length 22, no calendarComponentStates) made the scrape
  honestly return 0 events with ok=true. Post-completion top-up
  (`forex backfill 2026-02-23 2026-03-01`, sidecar deleted first since the
  mini-origin watermark would otherwise skip): first attempt hit the same
  challenge (0 events); after warming the session via the homepage nav,
  retry extracted **85 events** → dataset COMPLETE, 92,942 events total.
  Lesson recorded: a cold browser after hours of rate-limit-heavy traffic
  can meet Turnstile even with stealth patching — warm up via base-domain
  nav before calendar scrapes, and treat "extracted 0 events" as suspect
  rather than accepted. Sidecar now reads mini-origin "2026-02-23
  2026-02-23"; the full-range resume state is superseded but irrelevant —
  the store itself holds every window.

## Structural fix (commit d360eeb, CI run 51911198705)

BackfillFFCalendar's window loop now wraps each ScrapeFFCalendarWeek call
(including its retry) in try/catch: any exception is logged as a WARNING
naming the window anchor, recover_session() runs best-effort (ConnectToSession,
else StartSession headless exactly like main.cpp's EnsureSession), and the
window counts as failed through the EXISTING accounting (retry/pin/watermark/
summary). One crashed browser can no longer take down a multi-hour run.

## Relaunch procedure (after CI green)

1. Download artifact of run 51911198705 (ariacli-windows) and replace
   AriaCLI.exe + DLLs in C:\Users\sblo\OuluBSD\ff-history\ (keep Forex.bin,
   progress.log, and the archived logs untouched).
2. Verify NO firefox.exe is running (StartSession's profile guard demands
   exclusivity and throws silently otherwise — exit code 3, no message).
3. Launch from the data dir, backgrounded, stdout+stderr to backfill.log:
   `AriaCLI.exe forex backfill 2007-01-01 2026-12-26`
4. Arm tmp\watch-ff-history.ps1 (15-min snapshots; NEW behaviour: restores
   Seppo's Firefox automatically when AriaCLI exits — success or failure).
5. Health-check within ~2 min: navigator log must show "Session started"
   AND backfill.log must show the first "extracted N events" line.

## Measured baseline (from attempt 1, same binary lineage)

- First window jan1.2007 returned 71 events — FF history genuinely reaches
  2007-01-01, confirming the survey's fullRange claim.
- Throughput ~540 windows/hour (~6.7 s/window); full plan 1043 windows →
  ~2 h wall clock when healthy. Volume projection ~65–90k events total.

## Operational constraints while the run lives

- Firefox stays CLOSED for the whole run (profile exclusivity). If Seppo
  needs it mid-run, the run must be paused first (kill CLI, reopen FF).
  The watcher reopens Firefox automatically once the CLI exits.
- A mid-run kill means relaunch refetches ALL windows from scratch (sidecar
  only written at clean completion); ingested data survives via the 25-window
  Store cadence and idempotent GetAdd-by-id ingest.
- Geckodriver hygiene: one healthy listener on :4444 (chocolatey shim parent
  → c:\tools\selenium build). Never spawn a second driver; dueling listeners
  hang WebDriver commands (see memory: dueling-geckodriver-hangs).

## Completion sign-off chain

1. Summary line in backfill.log: done≈1043, failed=0 (any pinned-watermark
   WARNING ⇒ relaunch to close the gap, then re-check).
2. Spot-check depth via `forex export`: weekly CSVs for earliest 2007 weeks
   and latest Dec-2026 weeks; totals vs the 65–90k projection.
3. mgr task[17] → done with evidence; append outcome to t9-backfill-worklog.
4. Dataset location for downstream consumers: everything lives under
   C:\Users\sblo\OuluBSD\ff-history\.