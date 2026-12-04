# Folio reference UI implementation roadmap

Date: 2026-12-04

Targets:

- `design-references/editor-approved.png`
- `design-references/git-approved.png`

The goal is a native C99/CUI implementation that matches the references'
layout, density, color, typography, and interaction states while preserving
Folio's ultra-lightweight profile. The references are design targets, not
screenshots of current behavior. AI, live collaboration, avatars, and other
shown services must not be faked; they enter only through their own explicit
product phases.

## Non-negotiable budgets

Every phase must pass these gates before it is considered done:

- UltraLite idle memory with a typical source file open: **<= 24 MiB RSS**
  and **<= 18 MiB PSS** in the Xvfb reference environment.
- Normal profile idle memory: no regression greater than **5%** from the
  previous phase without an explicit decision.
- Idle CPU: effectively zero; no continuous redraw when nothing changed.
- Editor frame work: **<= 4 ms** median and **<= 8 ms** p95 on the reference
  VM for a 10,000-line file, excluding deliberate background jobs.
- Input-to-paint: **<= 16 ms** for typing, cursor movement, tab switching,
  and Explorer selection.
- Startup to first interactive frame: **<= 250 ms** UltraLite and
  **<= 500 ms** normal profile on the reference VM, excluding language
  servers and extension hosts.
- No Electron, Chromium, mandatory Node runtime, web view, or per-frame heap
  allocation in editor, Explorer, Git graph, or status rendering.
- Virtualize Explorer rows, editor lines, minimap marks, Git commits, changed
  files, diagnostics, and extension results. Render only visible rows plus a
  small overscan.
- Cache icons, text measurements, syntax spans, Git graph lanes, and diff
  hunks by stable IDs/generations. Invalidate narrowly.
- Background work stays cancellable, generation-tagged, and off the UI thread:
  workspace indexing/search, Git, LSP, previews, extensions, and AI if added.

## Reference geometry and visual tokens

At the reference scale, preserve these proportions and adapt by breakpoints,
not by stretching every control:

- Outer window: 14-18 px radius, 1 px violet border, deep navy/violet glass
  surfaces, restrained shadow. The desktop backdrop is not part of Folio.
- Title/menu bar: about 52 px high; Folio mark and wordmark left, menus next,
  centered command search, window/account actions right.
- Activity rail: about 92 px wide with large rounded selected tile and
  icon-plus-label items: Explorer, Search, Source Control, Extensions, Run,
  Settings.
- Explorer/Source Control sidebar: about 300 px at 1440 px window width,
  resizable within roughly 240-420 px.
- Editor tabs: about 44 px high, active tab violet underline/fill, inactive
  tabs transparent, close affordance only where space allows.
- Editor: 15-16 px code font, 24-26 px line height, muted line numbers,
  current-line violet wash, thin minimap at right, no heavy card around code.
- Status bar: about 34 px high, branch/sync/problems left; encoding, EOL,
  language, cursor, indentation, and session state right.
- Git workspace: left Source Control column, center commit graph, right
  commit-details/diff column. Selected commit is a violet rounded row; graph
  lanes are thin multi-color curves with small nodes.
- Radius scale: 6 px small controls, 10 px rows/cards, 14 px panels,
  18 px floating surfaces.
- Color direction: near-black indigo editor, slightly lighter indigo panels,
  violet primary/selection, cyan/blue/green/yellow/pink syntax and graph
  accents, muted lavender secondary text.
- Typography: one UI sans and one mono family, measured truncation everywhere;
  never allow labels to overlap or push fixed chrome off-screen.

Responsive behavior:

- >= 1280 px: full rail, sidebar, editor, minimap; Git shows three columns.
- 960-1279 px: narrower sidebar, Git details becomes toggleable overlay or
  bottom split, minimap optional.
- < 960 px: activity rail collapses to icons, sidebar overlays, Git shows one
  primary column at a time, command search becomes an icon/button.
- Respect display scaling and user font sizes; geometry tokens scale, but
  hit targets do not shrink below 32 px.

## Phase 0 — Baseline and visual test harness

Purpose: make "exactly like the reference" measurable.

- Extract `workbench` UI state/layout from `main.c` incrementally; do not
  rewrite the editor core.
- Add deterministic demo workspaces for Editor and Git screenshots with fixed
  files, tabs, cursor, diagnostics, branches, commits, and window sizes.
- Add screenshot capture at 1440x900, 1280x800, and 960x700 in normal and
  UltraLite profiles.
- Add image-diff tooling with region masks for text/antialiasing variance.
- Record startup, frame, input, RSS/PSS/USS, and idle-CPU baselines.
- Inventory CUI primitives against the reference: rounded clipping, shadows,
  gradients, blur/glass, icon rendering, text measurement, scrollbars,
  popovers, menus, split panes, canvas curves, and image/avatar clipping.
- Decide which missing primitives belong in CUI versus Folio canvas code.
  Prefer one reusable CUI primitive over repeated Folio hacks.

Exit gate: repeatable screenshots and benchmark report; current UI diff is
quantified by region.

## Phase 1 — Design system and window chrome

Purpose: match the shell before moving features.

- Implement Folio theme tokens for surfaces, borders, selection, hover,
  focus, syntax, diagnostics, Git states, graph lanes, and status.
- Implement title/menu bar, command search pill, activity rail, status bar,
  panel borders, radii, spacing, scrollbars, tooltips, menus, and dialogs in
  the reference style.
- Use the approved Folio mark; replace procedural/placeholder icons with a
  small embedded vector/icon set rendered from cached paths or atlas.
- Add focus rings, hover/pressed/disabled states, keyboard navigation, and
  reduced-motion behavior.
- Keep glass/blur cheap: precomputed gradients and alpha surfaces in
  UltraLite; optional blur only in normal profile if it does not affect idle
  CPU or frame budget.

Exit gate: empty editor shell matches reference proportions/colors at all
three screenshot sizes; no feature regressions; budgets pass.

## Phase 2 — Explorer and editor workspace

Purpose: match the first reference screen.

- Rebuild Explorer as a virtualized tree with disclosure triangles, folder/file
  icons, selected row, dirty/external indicators, context actions, inline
  create/rename, drag/drop where safe, and measured truncation.
- Match tab strip behavior: pinned/active/dirty/close states, overflow menu,
  middle-click close, keyboard cycling, split editor entry.
- Make the advanced editor the default only after parity and stability gates;
  retain classic fallback during migration.
- Match editor gutter, current line, selection, matching brackets, indent
  guides, folding markers, diagnostics, semantic tokens, minimap, scrollbars,
  and cursor rendering.
- Implement caret-anchored completion/hover/signature popovers instead of
  modal dialogs where the reference implies inline UI.
- Implement command palette/Quick Open as centered floating surfaces matching
  the title search affordance.
- Preserve 1 MiB behavior explicitly until document-model work raises it;
  large-file mode must degrade syntax/minimap/LSP before it degrades typing.

Exit gate: deterministic Editor screenshot is visually aligned by region;
typing/scrolling/tab/Explorer benchmarks pass; session recovery still works.

## Phase 3 — Search, Run, Extensions, and Settings surfaces

Purpose: complete the activity-rail destinations in the same visual system.

- Search: query/replace controls, case/word/regex toggles, grouped virtualized
  results, preview, replace review, cancellation, and stale-result tagging.
- Run: launch configurations/tasks, output/terminal bottom panel, problem
  matcher results, stop/restart, and status integration.
- Extensions: marketplace/search cards, installed list, enable/disable,
  trust prompts, declarative contributions, and explicit runtime state.
  Do not claim full VS Code compatibility from the visual shell.
- Settings: searchable categories, typed controls, keybinding editor, theme
  and icon-theme management, import/export, and validation messages.
- All surfaces share list-row, card, input, toggle, badge, and empty-state
  components from Phase 1.

Exit gate: every rail destination is usable without modal-dialog fallback for
primary workflows; background jobs remain cancellable and bounded.

## Phase 4 — Source Control and Commit Graph

Purpose: match the second reference screen with real Git data.

- Replace text status/branch panes with structured, generation-tagged models:
  branches, staged files, changed files, untracked files, remotes,
  repositories, ahead/behind, and operation state.
- Implement commit message editor, commit split-button, stage/unstage
  checkboxes, discard confirmation, branch create/checkout/merge/rebase entry
  points, fetch/pull/push, and conflict state.
- Implement virtualized commit graph with lane assignment, branch/merge
  curves, ref pills, author/time, search/filter, Graph/List toggle, and
  pull-request entry only when a real provider integration exists.
- Implement commit details: subject/body, hash, branch, author, date,
  changed-file list with +/- counts, and virtualized unified diff with syntax
  coloring and hunk navigation.
- Keep Git execution external, asynchronous, cancellable, root/generation
  tagged, and protected from stale results. Bound commit count, diff bytes,
  file count, and lane count with explicit truncation UI.
- Extensions card in Source Control appears only if it performs a real action;
  otherwise omit it rather than copying decorative reference content.

Exit gate: deterministic Git screenshot aligns by region; graph scrolling and
selection meet frame/input budgets; destructive Git actions require review.

## Phase 5 — Real assistant and collaboration

Purpose: add the reference assistant and presence composition only behind
real, explicitly configured services.

The design baseline is
[`PHASE5-ASSISTANT-COLLABORATION.md`](PHASE5-ASSISTANT-COLLABORATION.md).
It specifies optional on-demand assistant/collaboration helpers, an
OpenAI-compatible provider adapter first, exact context consent, reviewed
edit proposals, a self-hostable encrypted relay, CRDT evaluation gates,
invite roles, presence, resource limits, and implementation slices.

- No helper, network connection, floating assistant, presence, avatar, or
  Go Live state exists while the feature is unconfigured.
- Assistant code egress requires a visible context manifest; edits require
  review and stale-base checks; tools are deferred.
- Collaboration shares explicitly selected text documents first, with
  end-to-end encryption and revocation/epoch rotation by default.
- Neither service exposes terminal execution, secrets, arbitrary filesystem
  access, or Git credentials.

Exit gate: enabled services have privacy, cancellation, failure, cost,
permission, convergence, and resource controls verified by tests. Design
completion alone does not mark either service implemented.

Phase 5.0 protocol spikes, Phase 5.1 read-only assistant, Phase 5.2
assistant edit review, Phase 5.3 local collaboration prototype, and
Phase 5.4 relay hardening are
complete: bounded helper IPC, schemas/fixtures, fake provider/relay tests,
provider profile/credential references, explicit context preview,
streaming, cancellation, structured proposals, diff review,
stale/overlap/multi-file preflight, one-group undo, explicitly shared
documents, owner/editor/viewer roles, presence, reconnect/offline queue,
randomized CRDT convergence, wss:// TLS, SQLite persistence, invite
expiry/max-use/revocation, epoch rotation, room deletion, retention, audit
metadata, and relay packaging/install-remove tests are implemented.
Assistant tools and hosted collaboration still require later slices.

## Phase 6 — Polish, accessibility, and release hardening

Purpose: make the reference UI dependable on real machines.

- Pixel-polish pass against both references at multiple scales/DPI values.
- Keyboard-only completion of primary workflows; screen-reader labels where
  CUI/platform support permits; contrast checks for text and focus states.
- Test X11, XWayland, Wayland path if supported, ARM, low-memory systems,
  software rendering, missing fonts/icons, huge trees, binary files, and
  repositories with many branches/commits.
- Fuzz parsers and UI state transitions; run ASan/UBSan, GUI, and UltraLite
  suites in CI.
- Package license/notices, icons, desktop file, runtime dependencies, and
  clean install/upgrade/remove tests.
- Publish benchmark and screenshot artifacts for each release candidate.

Exit gate: visual, performance, accessibility, packaging, and regression
gates pass together; no phase is declared complete from screenshots alone.

Phase 6 hardening slice (2026-12-04): development version bumped to 2.5.4;
`THIRD-PARTY-NOTICES.md` inventory added and installed; Debian packaging
refuses stale binaries and missing SDL/CUI license texts; clean
install/upgrade/remove DESTDIR test with installed-binary Xvfb launch;
deterministic parser fuzz-smoke test (helper envelope, collaboration
batch/presence/base64, assistant proposal/SSE) under ASan/UBSan; WCAG AA
contrast test for built-in themes (muted colors lightened where they failed
on raised surfaces); benchmark harness emits `report.json`. Verified:
ASan/UBSan and GUI 25/25, UltraLite 21/21, UltraLite 22,148 KiB RSS /
17,331 KiB PSS. Still open: project license/maintainer, ARM and real-hardware
GUI testing, screenshot artifacts (ImageMagick unavailable in the VM),
and a .deb build on a host with dpkg-registered dependencies.
Coverage-guided fuzzing and clangd integration were completed after
this slice (see `docs/FUZZING.md`): five libFuzzer parser targets run
15 seconds each under ASan/UBSan, and real clangd 20.1.2 integration
passes; both exposed and fixed parser/LSP defects.

## Implementation order inside each phase

1. Model/state extraction with tests.
2. Static layout using deterministic demo data.
3. Real data wiring with cancellation/stale-result protection.
4. Keyboard/mouse interaction and accessibility states.
5. Screenshot comparison and pixel polish.
6. Performance/memory profiling and optimization.
7. Documentation/status update with honest limits.

## Immediate next slice

Phases 1-4 have established the reference shell, Explorer/editor, rail
surfaces, and Source Control/Commit Graph. Phase 5.4 relay hardening is
implemented; Phase 5.5 review is complete and the Phase 6 hardening slice
above is implemented, with license/ARM/real-hardware gates still open.
