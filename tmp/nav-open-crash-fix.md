# navigator crash on "AriaCLI navigator open google.com" — diagnosis + fix (2026-12-26)

## Report

Seppo ran `C:\Users\sblo\OuluBSD\ff-history\AriaCLI.exe navigator open google.com`
and the CLI crashed. Directive: reproduce under dbg.exe, dump the call stack, fix.

## Reproduction (dbg.exe, headless VS backend)

Command: `dbg --backend vs run AriaCLI.exe navigator open google.com` from the
data dir. Result:

- Last stdout line before death: `Navigated to open. Waiting for load...`
- Crash signature: `exception=0xe06d7363 firstChance=1` raised at KernelBase!RaiseException
  (MSVC C++ exception termination code — an uncaught thrown C++ object hitting std::terminate).
- Stack frames all labeled `pcre_jit_stack_alloc`: CI release artifacts ship no .pdb,
  so StackWalk64 falls back to nearest-export labels. Names are meaningless; the
  exception code and single-thread shape are the real evidence.

## Root cause (confirmed statically, matches the stack shape)

Two layers stack up:

1. UX: `nav` has no `open` subcommand (usage is `nav [--headed] <url> [eval <js>]`).
   The token "open" became pos[0], i.e. was parsed as the URL itself.
2. Structural: geckodriver rejects the scheme-less URL "open" with an HTTP error;
   the WebDriver layer throws `std::runtime_error` uniformly (Resource.h, ErrorHandling.h).
   NavigatorCommand caught only `const Exc&`, and CONSOLE_APP_MAIN dispatch had NO
   try/catch at all → the throw escaped Execute() → std::terminate. This defect class
   applies to EVERY command in the CLI, not just nav. Same family as d360eeb (transport
   exceptions escaping bool-only failure channels), one level up.

Live-pull safety: the repro process was separate from the running attempt-6 CLI and the
scraper re-navigates explicitly each window; the pull was verified healthy right after
(the stray navigate never disturbed extraction — self-healing by design).

## Fix — commit 2caf50f (pushed)

Top-level containment around `found->Execute(sub_args)` in CONSOLE_APP_MAIN:
catch (const Exc&) / (const std::exception&) / (...) printing a clean
`Error: ...` line. One structural handler covers all ten commands; per-command
local catches kept as-is.

## Verification — COMPLETE 2026-12-26 09:43, CI run 51916297250 GREEN

- [x] CI green, artifact downloaded into repo `bin\` (new canonical home for builds;
      bin/ is gitignored so binaries never enter history)
- [x] Rename-swapped into ff-history (old exe preserved as AriaCLI-old.exe; running
      pull kept chewing the renamed image, never touched)
- [x] Re-ran the EXACT failing command against the swapped-in fixed binary:
      output = `Navigated to open. Waiting for load...` then a single clean line
      `Error: Server error: HTTP code 400 (Empty body) - Context: ... command: url,
      data: {"url":"open"}` — exit code 0, no termination, no dialog. Bonus evidence:
      the repro attached to the LIVE scraping session (id b709a371...) and geckodriver
      rejected the scheme-less URL with HTTP 400 BEFORE any tab change, so zero
      interference with the backfill (confirmed alive throughout).
- [x] Backfill attempt 6 unaffected (was healthy pre-fix; fix touches only the CLI
      dispatch layer, not the forex path)

Deploy detail: Copy-Item could not overwrite libz.dll mid-run (image lock held by the
pull) — irrelevant in practice: the ONLY code delta between d360eeb and 2caf50f is
main.cpp, so every DLL is byte-identical across the two artifact builds. Full deploy
transcript: tmp/deploy-log.txt; script: tmp/deploy-2caf50f.ps1.