# OSINTsaas search tab: design, icons, motion — inventory and port status (2026-12-10)

Owner's question: did JapanOSINT capture the essence ("la patte") of the OSINTsaas search tab: design, icons, visual signature, animations?

Reference read in full, read-only:
- `OSINTsaas/frontend/app/search/page.js`, `app/search/[id]/page.js`
- `app/components/SearchCard.js`, `ClaudeComponents.js`, `EntityHighlighter.js`, `SearchAutocomplete.js`, `SkeletonLoader.js`, `LoadingSpinner.js`, `APIStatusIndicator.js`, `EntityReviewPanel.js`, `Button.js`
- `app/globals.css`

Compared against:
- the site: `client/src/components/search/*` and `components/ui/{LiveStatus,liveStatus,CodeBlock}`;
- iOS: `ios/JapanOsintApp/Search/*` and `Shared/ScreenKit.swift`.

Status key: **captured** / **partial** / **missing** / **n/a** (not in OSINTsaas, or deliberately not carried, with the reason). "Before" is main at `a12051fe`; "after" is branch `world/search-motion`.

## Facts the inventory established

- **Icons are Heroicons 24/outline, not lucide.** There is one solid `CheckCircleIcon` in EntityReviewPanel. JapanOSINT draws the same glyphs from Lucide through `react-icons/lu`, and on iOS from SF Symbols.
- **OSINTsaas's motion is lighter than its reputation.**
  - There is no `whileHover`/`whileTap`, no `layout`/`layoutId` (the `LayoutGroup` in search/page.js wraps cards that carry no layout prop), no springs, no count-up numbers, no streaming text and no shimmer.
  - There are four CSS keyframes: `claude-spin`, `claude-fade-in`, `claude-slide-up` and `claude-pulse`.
  - What it does have: fade/rise entrances (0.6 s), one 50 ms row stagger, AnimatePresence on dropdowns/popovers/the spinner/the phase line, the header row that slides 28 px when the run ends, the 0.9-scale chip pop, the 900 ms status hold with a 150 ms fade, grid-rows collapses, `animate-pulse` everywhere something works, and the 12-glyph `ClaudeLoader`.
- **Palette.** OSINTsaas is warm terra cotta (`#da7756`) on brown-black. We keep our own palette: amber = selection/primary, cyan = live.

## 1. Icons

Web and iOS columns name the glyph JapanOSINT draws.

| Element | OSINTsaas (Heroicons) | Web (Lucide) | iOS (SF) | Before → after |
|---|---|---|---|---|
| Entity ip | Server | LuServer | server.rack | captured |
| Entity email | Envelope | LuMail | envelope | captured |
| Entity domain / url | GlobeAlt | LuGlobe | globe | captured |
| Entity phone | Phone | LuPhone | phone | captured |
| Entity person / name | User | LuUser | person | captured |
| Entity company | BuildingOffice | LuBuilding2 | building.2 | captured |
| Entity address / coords | MapPin | LuMapPin | mappin.and.ellipse | captured |
| Entity username | AtSymbol | LuAtSign | at | captured |
| Entity timezone | Clock | LuClock | clock | captured |
| Entity hash | Hashtag | LuHash | number | captured |
| Entity asn | ServerStack | LuNetwork | network | partial, kept: Lucide has no server-stack, and LuServer already means ip |
| Entity crypto | CurrencyDollar | LuBitcoin | bitcoinsign.circle | partial, kept: more specific than a dollar sign |
| Entity fallback | Tag | LuTag | tag | captured |
| Phase queued | Clock | LuClock | clock | web captured; iOS missing → **added** (`searchPhaseSymbol`) |
| Phase image_analyzing | Photo | LuImage | photo | web captured; iOS → **added** |
| Phase gpt / followup analyzing | Beaker | LuFlaskConical | flask | web captured; iOS → **added** |
| Phase services_assigned | CpuChip | LuCpu | cpu | web captured; iOS → **added** |
| Phase services_launching | RocketLaunch | LuRocket | paperplane | web captured; iOS → **added** (SF has no rocket) |
| Phase agents_working | Cog6Tooth | LuCog | gearshape | web captured; iOS → **added** |
| Phase preliminary_results | DocumentMagnifyingGlass | LuFileSearch | doc.text.magnifyingglass | web captured; iOS → **added** |
| Phase awaiting_review | ChatBubbleLeftEllipsis | LuMessageSquare → **LuMessageSquareMore** | ellipsis.bubble | partial → captured |
| Phase aggregating | ChartBar | LuChartColumn | chart.bar | web captured; iOS → **added** |
| Phase completed / error | CheckCircle / XCircle | LuCircleCheck / LuCircleX | checkmark.circle / xmark.circle | web captured; iOS → **added** |
| Status running | Bolt | Claude glyph spinner | ClaudeSpinner | partial, kept: per-request spinner is the owner's earlier choice |
| Status completed / failed | Check / XMark | LuCheck / LuX | checkmark / xmark | captured |
| Status pending | EllipsisHorizontal | pulsing dot | dot | partial, kept (same choice) |
| Status skipped | ArrowRight "cached" | LuSkipForward "skipped" | forward.end | partial, kept: our engine's skipped is not a cache hit |
| — (no OSINTsaas glyph) | — | LuLock "needs key", LuMinus "empty" | lock, minus | n/a: rule 1 keeps gated and empty distinct from failed |
| Section AI Summary | Sparkles | LuSparkles | sparkles | web captured; iOS missing → **added** on the detail band |
| Sections Entities / Services / Results | Tag / WrenchScrewdriver / ChartBar | LuTag / LuWrench / LuChartNoAxesColumn | — | captured |
| Stat pills | Tag, ArrowRight, Check, ChartBar | same | — | captured |
| "Discovered by" / "Called for" / "Encountered again by" | Sparkles / Cog6Tooth / MagnifyingGlass | same | same | captured |
| "Sources (n)" label | GlobeAlt | LuDatabase → **LuGlobe** | — | partial → captured |
| Open URL / Open map | ArrowTopRightOnSquare | LuGlobe → **LuExternalLink** (URL); LuExternalLink (map) | — | partial → captured |
| Export | ArrowDownTray | LuDownload | — | captured |
| Expand / collapse | ChevronUp/Down, `-rotate-90` | same | chevron | captured |
| Query " → " separator | ArrowRight | missing → **LuArrowRight** | arrow.right | missing → captured |
| "Active" heading | Clock (pulsing) | missing → **LuClock**, pulsing | clock with `.symbolEffect(.pulse)` | missing → captured |
| Results heading | MagnifyingGlass | missing → **LuSearch** | magnifyingglass | missing → captured |
| Empty state | MagnifyingGlass in a 56 px tinted tile | missing → **added** | `IconTile` | missing → captured |
| AI suggestion | Sparkles | LuSparkles | sparkles | captured |
| Recent search | Clock | LuHistory | clock.arrow.circlepath | partial, kept: the clock-with-arrow reads as "history" |
| Source favicon | Google favicon service | — | — | n/a, **not carried**: it sends every source domain to a third party |

## 2. Animations

Values are OSINTsaas's. The JapanOSINT side uses `motion/react` (web) and SwiftUI (iOS).

| # | OSINTsaas element | Values | Before | After (web / iOS) |
|---|---|---|---|---|
| 1 | Hero block entrance | y 20→0, 0.6 s | missing | The page header stays the shared one (unified page system). The empty state rises with `heroIn` (0.45 s) / `.offset(y:20)` transition. **partial**, deliberate |
| 2 | Search bar entrance | y 30→0, 0.6 s, delay 0.2 | missing | `searchBarIn` 0.45 s / 0.12 s delay. **captured** (web) |
| 3 | Quick templates fade | delay 0.2 | missing | `templatesIn`. **captured** (web); iOS opacity transition |
| 4 | Autocomplete dropdown | AnimatePresence, y −10, fade, exit | missing | Recent-searches panel: AnimatePresence `dropdown` with exit. Suggestions: entrance only (an exit would leave stale chips while a new answer renders). **captured** |
| 5 | Suggestion rows | x −20→0, delay `i*0.05` | missing | `rowIn(i)` (web); `.rowIn` + `delay(i*0.05)` (iOS). **captured** |
| 6 | Card list `LayoutGroup` | Active ↔ Completed (no layout prop in OSINTsaas, so inert there) | missing | Made real: `layout` + `layoutId` per run (web); `matchedGeometryEffect` (iOS). **captured+** |
| 7 | Header row slide | x −28 when terminal, 0.3 s easeOut; spinner exit fade 0.2 s | missing | Same values, 28 px loader slot (web). iOS: loader removal with `.easeOut(0.3)` closes the gap. **captured** |
| 8 | Phase icon and label pulse while running | `animate-pulse` | captured | Kept; iOS `.symbolEffect(.pulse)` **added** |
| 9 | Progress block | AnimatePresence mode wait, fade 0.15; fill `transition-all 300` | partial (CSS only, no exit) | Exits when the run ends; fill eases over 300 ms; iOS `.numericText` percent. The value is the server's `progress_percent` only. **captured** |
| 10 | Phase description | AnimatePresence mode wait, key=phase, 0.3 s | partial (remount, no fade) | `phaseFade` (web); `.id + .transition(.opacity)` on the iOS phase label. **captured** |
| 11 | Status badge hold | ≥ 900 ms, 150 ms fade | captured | unchanged |
| 12 | Section collapse | grid-rows 500 ms + opacity 700 ms; inner 200/600 | captured (300 ms) | unchanged (shorter on purpose) |
| 13 | Entity/service hover-reveal rows | grid-rows 200 ms | captured | unchanged |
| 14 | Service click → result | smooth scroll + 2 s accent ring | captured | unchanged |
| 15 | Entity chips | scale 0.9 pop, `popLayout` | missing | `chipPop` on chips, the service strip, entity rows and service cards. `initial={false}`, so only items the server adds mid-run pop. iOS `.chipPop`. **captured** |
| 16 | Height-auto expand (forms) | height 0→auto | n/a (review form) | Card expand/fold now enters with a short fade/rise; collapse stays CSS. **partial**, deliberate |
| 17 | Popover open (model selector, API status) | scale 0.95, y −4/−10, 0.15 s | n/a | Those widgets are not on our search tab |
| 18 | Feature card | `whileInView` y 20, delay prop | n/a | No feature cards on the search tab (OSINTsaas imports them but never renders them) |
| 19 | Skeleton stagger | item `i` fades after `i*0.1`, `animate-pulse` | partial (pulse only) | `skeletonBar(i)` on the starting card and the synthesis skeleton; iOS `SkeletonBar(index:)`. **captured** |
| 20 | Shimmer | none in OSINTsaas | — | n/a (we use pulse, like OSINTsaas) |
| 21 | ClaudeLoader | 12 glyphs `❊✖❉❖✱୦❄•✻*+×`, 400 ms, hard swap | missing (we had only the 6-glyph tool-call spinner) | `RunLoader` (web + iOS) for run-level marks: card header, starting card, synthesis being written, "Asking the model…". Per-request rows keep `ClaudeSpinner`. **captured** |
| 22 | Ring spinner | `claude-spin` 0.8 s / SVG arc | captured (kit `Spinner`) | unchanged |
| 23 | Primary button hover | translateY(−1px); search button tap scale 0.95 | missing | Investigate: `whileHover y −1`, `whileTap scale 0.97`. **captured** |
| 24 | Card hover | shadow sm→md | partial | Card `shadow-lg` + header hover band. **captured** |
| 25 | Active heading pulse | `claude-pulse` 2 s | missing | `animate-pulse` / `.symbolEffect(.pulse)`. **captured** |
| 26 | Typing/streaming text | none in OSINTsaas (summary appears at once) | — | n/a. Rule 1: nothing types out text the server has not sent |
| 27 | Count-up numbers | none in OSINTsaas | — | n/a. iOS `.numericText` only rolls digits between real values |
| 28 | Reduced motion | all animations and transitions forced to 0.01 ms | captured (index.css) | + `MotionConfig reducedMotion="user"`; the loaders show a still ✻; iOS honours `accessibilityReduceMotion` |

## 3. Visual signature

| Item | OSINTsaas | Before | After |
|---|---|---|---|
| Card | `rounded-xl shadow-xl border-l-4`, phase-coloured left edge | partial (3 px edge, flat) | 4 px edge, shadow, header hover band, header click toggles. iOS: phase-tint leading edge and shadow **added** |
| Phase edge colours | gray / purple / accent / blue / green / orange / red | captured (our tokens) | iOS `searchPhaseTint` **added** |
| AI Summary band | `from-orange-50 to-amber-50` gradient, Sparkles header | missing (flat `bg-accent/5`) | `from-accent/10 to-accent/[0.02]` band with an accent Sparkles header (folded card, pipeline view, synthesis skeleton); iOS LinearGradient band |
| Summary skeleton | orange-tinted bars | partial (grey bars) | accent/20 bars with the loader |
| Input bar | `rounded-2xl`, actions inside the bar, `focus-within:ring-4 ring-orange-500/20` | missing (separate controls) | One bar holding the field, history, Save alert and Investigate; the bar takes `focus-within:ring-4 ring-accent/15` |
| Badge pills (templates) | primary/10 bg, primary/20 border, rounded-full | missing | "Try" pills in `accent/10` / `accent/20` |
| Stat pills | purple / accent / green / blue rounded-full | captured | unchanged |
| Entity colours | per-type 100/700 triples | captured (`entityVisuals.js`, 400-weight on carbon) | unchanged |
| Glass | `backdrop-blur-sm` only on the (unused) hero pill and the overlay | n/a | not used on our search tab |
| Typography | serif headings, query `text-xl bold`, phase `text-lg semibold` | partial | query `text-lg bold`, phase `text-base semibold`. Fonts stay JapanOSINT's (Inter / JetBrains Mono): page system |
| Empty state | 56 px tile `rgba(primary,.1)`, title, text, "Start Searching" focuses the input | partial (text only) | **captured** (web and iOS) |
| Colour roles | orange = primary/active/AI, green = live/data | amber = selection/primary, cyan = live | kept (brief) |

## 4. Search input and autocomplete

| Behaviour | OSINTsaas | Before | After |
|---|---|---|---|
| Static placeholder | yes | yes | captured |
| Recent searches on focus of an empty box | yes | button only (focus closed it) | Opens on focus when empty; typing, Escape or a press outside closes it; animated |
| ↑/↓ select, Enter runs selection, Escape closes | yes | missing (Tab = more ideas only) | **added** (web), with a key hint line. Tab behaviour unchanged. Test: `searchMotion.test.jsx` |
| AI suggestions marked (Sparkles) | yes | captured | unchanged |
| AI loading indicator | ClaudeLoader banner | partial ("Asking the model…") | RunLoader inside the More ideas chip (web + iOS) |
| Click fills vs runs | click fills only; Enter runs | click runs | Kept "click runs" for suggestions (established behaviour; tests depend on it). Example pills fill only, like OSINTsaas templates |
| Entity-type badge while typing | none (type detection only drives examples) | n/a | n/a. The Japanese-query note stays |
| Clear button | none | none | n/a |
| Model selector, image upload, filters, full-search toggle | yes | — | not carried: features, not visual signature (the image path is not cited for this tab) |

## 5. Empty / hero state

- **Before:** the shared page header plus one line of text.
- **After:**
  - the shared header (kept);
  - the search bar rising in;
  - the "Try" format examples fading in;
  - the OSINTsaas empty card (icon tile, title, line, "Start searching" focusing the field) rising in.
- iOS gets the same tile and the same examples.
- The terra-cotta hero gradient and the serif "uncover Intelligence instantly" headline are **not carried**. The idle Search page keeps the site-wide header and background; the amber aura lights only while a run is in flight (an earlier owner decision noted in `SearchPage.jsx`).

## 6. Result page ([id])

OSINTsaas's `[id]` page has no live view. It is a static tabbed report with tab content that fades in. JapanOSINT renders the run inline: card → pipeline view; on iOS, `SearchRunDetailView`. The motion that matters lives in the card (rows 7–10 and 15 above).

## Rule 1 (no fake motion)

- Nothing animates progress the server did not report.
  - The bar and percent are `progress_percent` (eased between frames).
  - The loaders show only while the snapshot is non-terminal.
  - The skeletons carry no text or number.
  - Pops happen only when a snapshot adds an entity or a service.
- The "Try" examples are input formats (`example.com`, `8.8.8.8`, …). A click fills the box and nothing runs or is fetched (tested).

## Summary

- **Before (main `a12051fe`).**
  - The mechanics were captured: the status hold, the hover links, the collapses, the code blocks, the entity icons, the stat pills and the web phase icons.
  - Almost all of the motion layer and the visual signature was missing or partial:
    - the entrances, the stagger and the list glide;
    - the header slide, the phase cross-fade, the progress exit and the chip pops;
    - the 12-glyph loader;
    - the input bar with its focus ring, the keyboard navigation and the recent-on-focus panel;
    - the format examples, the empty tile and the gradient summary band;
    - the iOS phase glyphs.
- **After (`world/search-motion`).**
  - Every item above marked missing is now ported, on the web and on iOS.
  - What stays "partial" is a deliberate keep, each with its reason in the tables: the asn and crypto glyphs, the running/pending/skipped status glyphs, the history icon, the shared page header instead of the hero, and expand without a height tween.

The "not carried" items are listed with reasons above: favicon service, model/image/filter widgets, terra-cotta palette and serif hero.
