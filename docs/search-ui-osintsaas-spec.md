# Search page: OSINTsaas visual and motion port, spec for web and iOS (2026-12-23)

Who this is for: two implementers, one web (React, `client/`) and one iOS (SwiftUI, `ios/JapanOsintApp/`).

What the owner asked for, in their words: copy far more of the OSINTsaas search page UI. That means:
- the suggestion card that pops down under the search bar;
- its style, its layout and the search bar sizes;
- its transitions, its fades and the movement while a request runs;
- where the spinner sits;
- results printed in a code-style section;
- its colours.

They also reported one bug: the orange background fade does not reach the very top of the page, and a grey strip shows above it.

Scope:
- This is a port of looks and motion only. Every feature and every field the page shows today stays. That includes:
  - outcome `data` / `empty` / `not_obtained`;
  - provenance;
  - the pipeline view;
  - history;
  - entity chips;
  - saved searches;
  - review rounds;
  - save as alert;
  - permalinks and export;
  - stage errors;
  - clip disclosures;
  - i18n.
- No OSINTsaas name, logo or headline copy is carried. That covers "Intelligence", "uncover", "Claude", the terra-cotta wordmark and the Copernicus font.
- Reference (read-only): `C:\Users\rayan\source\repos\_ref\OSINTsaas\frontend`. Every `file:line` below is relative to `app/` there unless it says otherwise.
- Previous inventory: `docs/osintsaas-search-essence-2026-12-10.md`. That pass carried the mechanics: the loader, the stagger, the header slide, the status hold and the code blocks. It deliberately kept JapanOSINT's palette, kept the shared page header and used short tweens. **This spec reverses those three choices**, because the owner now asks for the colours, the layout and the transitions.

---

## 0. The essence in one paragraph

OSINTsaas's search page is a warm-paper surface with these parts:
- **Hero band.** A peach-to-apricot band (dark: brown-black to umber) holds a centred title, a one-line subtitle and **one fat search bar**: 58 px tall, radius 16, its buttons sitting inside the bar.
- **Focus.** Focusing the bar paints a **4 px translucent orange ring**.
- **Suggestions.** Typing drops a **floating card** under the bar. It arrives with a slight spring bounce (framer's default spring, stiffness 500, damping 25), and its rows slide in from the left 50 ms apart. While the model is thinking, the card grows a **2 px warm gradient frame** and a peach banner with the cycling glyph loader.
- **Investigation cards.** Each investigation becomes a **white (dark: near-black) card**: radius 12, heavy soft shadow, a **4 px left edge whose colour is the phase**.
- **Card header.** The header pulses while work happens. A **glyph loader** sits in a fixed 28 px slot at the far left. When the run ends, the loader fades out and the whole row **slides 28 px left** into its place.
- **Card body.** Sections open with a slow grid-rows unfold: 500 ms for the height, with the opacity trailing over 700 ms.
- **Raw results.** They print as **monochrome terra-cotta monospace on a parchment block** (`#b85a3a` on `#f8f3ef`; dark: `#da7756` on `#1f1f1f`).
- **Headings.** They are set in a **serif**.

Everything else is ordinary Tailwind grey.

---

## 1. Tokens

### 1.1 Colour

OSINTsaas declares HSL tokens in `globals.css:13-125` (light) and `globals.css:128-153` (dark). The search page itself mostly uses hard-coded Tailwind and hex values. The table gives the values actually rendered on the search page, with their source.

| Role | Light | Dark | OSINTsaas source |
|---|---|---|---|
| Primary (button fill, ring, bar fill, running edge) | `#da7756` | `#da7756` | `page.js:337,427`, `globals.css:17` |
| Primary hover | `#c86645` | `#c86645` | `page.js:427` |
| Primary deep (title gradient end) | `#bd5d3a` | `#bd5d3a` | `globals.css:35` |
| Code text | `#b85a3a` | `#da7756` | `SearchCard.js:1750` |
| Code block background | `#f8f3ef` | `#1f1f1f` | `SearchCard.js:1749` |
| Result block background | `#ffffff` | `#1a1a1a` | `SearchCard.js:1737` |
| Page background | `#fdfdfb` | `#151210` | `globals.css:22,130` |
| Card surface | `#ffffff` | `#151210` | `SearchCard.js:1159` |
| Card header hover | `#f9fafb` (gray-50) | `#1a1613` | `SearchCard.js:1162` |
| Card section strip | `#f9fafb` | `#171310` | `SearchCard.js:1488,1540,1712` |
| Elevated surface (dropdown, bar dark) | `#ffffff` | `#1f1b18` | `SearchAutocomplete.js:359,392` |
| Bar background | `#f9fafb` | `#1f1b18` | `SearchAutocomplete.js:359` |
| Row hover / tertiary | `#f9fafb` / `#f3f4f6` | `#2a231e` | `SearchAutocomplete.js:415` |
| Item hover (entity/service tiles) | `#e5e7eb` | `#352d26` | `SearchCard.js:1504` |
| Border | `#d1d5db` (bar), `#e5e7eb` (card, dropdown) | `#3d332a` | `SearchAutocomplete.js:359,392` |
| Badge neutral | `#d1d5db` / text `#374151` | `#4a3f35` / text `#e5e7eb` | `SearchCard.js:307` |
| Text primary | `#3d3929` (body), `#111827` (titles) | `#f4f2f1`, `#ffffff` (titles) | `globals.css:29,137`, `SearchCard.js:1233` |
| Text secondary | `#847a62` | `#b9b3ac` | `globals.css:30,138` |
| Text muted | `#6b7280` / `#9ca3af` | `#9ca3af` / `#6b7280` | timestamps `SearchCard.js:1304` |
| Hero subtitle | `#4a4538` | `#b9b3ac` | `globals.css:657,664` |
| Focus ring | `rgba(249,115,22,0.20)` 4 px | same | `SearchAutocomplete.js:359` (`ring-orange-500/20`) |
| Focus border | `#f97316` | `#fb923c` | same line |
| Selected row | `#fff7ed` | `rgba(124,45,18,0.30)` | `SearchAutocomplete.js:416` |
| Suggestion icon (local / AI) | `#f97316` | `#f97316` | `SearchAutocomplete.js:419-423` |
| Recent-row icon | `#9ca3af` | `#9ca3af` | same |
| AI loading frame (2 px) | `#f0ebe8` → `#f5f0ed` (to right) | `#5d5048` → `#7a6858` | `SearchAutocomplete.js:392` |
| AI loading banner | `#fff7ed` → `#fffbeb` | `rgba(124,45,18,0.20)` → `rgba(120,53,15,0.20)` | `SearchAutocomplete.js:397` |
| AI loading text | `#c2410c` / `#ea580c` | `#fdba74` / `#fb923c` | `SearchAutocomplete.js:400-401` |
| Disabled primary | bg `#e5e7eb`, text `#9ca3af` | bg `#2a231e`, text `#6b5d52`, border `#3d332a` | `page.js:427` |
| Summary band | `#fff7ed` → `#fffbeb` | `rgba(124,45,18,0.10)` → `rgba(120,53,15,0.10)` | `SearchCard.js:1393` |
| Summary skeleton bars | `#fed7aa` | `rgba(154,52,18,0.5)` | `SearchCard.js:1414` |
| Hero band (135deg) | `#fff7ed` 0%, `#ffedd5` 50%, `#fed7aa` 100% | `#1c1410` 0%, `#251a14` 50%, `#2d1f16` 100% | `globals.css:586-596` |
| Template badge | bg `rgba(218,119,86,0.10)`, border `rgba(218,119,86,0.20)`, text `#da7756` | same | `globals.css:686-697` |
| Empty-state tile | `rgba(218,119,86,0.10)`, glyph `#da7756` | same | `ClaudeComponents.js:321-329` |

Phase edge colours (`SearchCard.js:906-922`) are Tailwind 500-weight:
- queued `#6b7280`;
- model_switch `#f59e0b`;
- image / follow-up `#a855f7`;
- gpt / aggregating `#da7756`;
- services_assigned `#4b5563`;
- launching `#3b82f6`;
- agents_working `#60a5fa`;
- preliminary / completed `#22c55e`;
- awaiting_review `#f97316`;
- error / failed `#ef4444`;
- pending `#eab308`.

Status badges (`SearchCard.js:1147-1153`) use these pairs:

| Status | Light | Dark |
|---|---|---|
| pending | `#e5e7eb` / `#374151` | `#352d26` / `#e5e7eb` |
| running | `rgba(218,119,86,0.2)` / `#da7756` | same |
| completed | `#dcfce7` / `#15803d` | `#14532d` / `#86efac` |
| failed | `#fee2e2` / `#b91c1c` | `#7f1d1d` / `#fca5a5` |

**JapanOSINT mapping: one search skin, scoped.** Do not hand-code hex values into components. Redefine JapanOSINT's own channel variables inside a scope that wraps the Search page only. Every existing `bg-osint-*`, `border-osint-*`, `text-accent`, `bg-accent/10` … then takes the warm values with no component churn.

Add this to `client/src/styles/index.css`:

```css
/* Search skin (OSINTsaas warm palette), scoped to the Search page. */
[data-skin='search'],
:root[data-theme='dark'] [data-skin='search'] {
  --osint-bg: 21 18 16;            /* #151210 */
  --osint-surface: 31 27 24;       /* #1f1b18 */
  --osint-panel: 42 35 30;         /* #2a231e */
  --osint-border: 61 51 42;        /* #3d332a */
  --osint-border-bright: 74 63 53; /* #4a3f35 */
  --osint-text: 244 242 241;
  --osint-text-muted: 185 179 172;
  --accent: 218 119 86;            /* #da7756 */
  --search-card: 21 18 16;         /* #151210 card */
  --search-strip: 23 19 16;        /* #171310 section strip */
  --search-hover: 26 22 19;        /* #1a1613 header hover */
  --search-code-bg: 31 31 31;      /* #1f1f1f */
  --search-code-fg: 218 119 86;    /* #da7756 */
  --search-ring: 251 146 60;       /* #fb923c focus border */
  --search-serif: ui-serif, Georgia, Cambria, 'Hiragino Mincho ProN', 'Yu Mincho', 'Noto Serif JP', 'Times New Roman', serif;
}
:root[data-theme='light'] [data-skin='search'] {
  --osint-bg: 253 253 251;         /* #fdfdfb */
  --osint-surface: 255 255 255;
  --osint-panel: 249 250 251;      /* #f9fafb */
  --osint-border: 229 231 235;     /* #e5e7eb */
  --osint-border-bright: 209 213 219;
  --osint-text: 61 57 41;          /* #3d3929 */
  --osint-text-muted: 132 122 98;  /* #847a62 */
  --accent: 184 90 58;             /* #b85a3a: text-safe on white (4.6:1) */
  --search-card: 255 255 255;
  --search-strip: 249 250 251;
  --search-hover: 249 250 251;
  --search-code-bg: 248 243 239;   /* #f8f3ef */
  --search-code-fg: 184 90 58;     /* #b85a3a */
  --search-ring: 249 115 22;       /* #f97316 */
}
```

Expose the new channels in `client/tailwind.config.js` under `colors.search`: `card`, `strip`, `hover`, `code-bg`, `code-fg` and `ring`, each as `rgb(var(--search-…) / <alpha-value>)`. Also add a literal colour `search-fill: '#da7756'` and `search-fill-hover: '#c86645'`. The button fill is the same hex in both themes, as in OSINTsaas.

What stays out of the skin:
- **Meaning colours keep their app values.** Outcome green and red, provenance tones, entity-type colours and stage-error red all keep the app's `neon-*` values. These colours carry the rule 1 distinctions (data / empty / not obtained). They are not decoration.
- **Portals render outside the skin**, so they keep the app palette. That means the `ConfirmDialog` in the history dropdown, `Sheet`s (Save search, Share view) and toasts. Acceptable; say nothing.

Contrast:
- **Light theme.** White on `#da7756` is 3.1:1, below AA for a 15 px label, but it is what OSINTsaas ships. The skin's text accent in light is `#b85a3a` (4.6:1). The **Investigate** fill stays `#da7756`, as the owner asked for the colours, with its label at `font-semibold` 15.2 px. If the owner wants AA, swap the light fill to `#b85a3a` (hover `#a54f31`): a single token change.
- **Dark theme.** `#da7756` text on `#151210` is fine.

### 1.2 Typography

| Use | OSINTsaas | JapanOSINT spec |
|---|---|---|
| Body | Inter, 16 px (17 px at md, `globals.css:871`), line-height 1.5 | unchanged (Inter, `text-sm` base for dense rows) |
| Headings h1–h6 | serif (`globals.css:186-191`). Copernicus is not loaded, so it falls back to `ui-serif, Georgia` | **`var(--search-serif)`**, weight 600, line-height 1.25, for: hero title, section headings (Active / Completed), card query title, card section headers. No Copernicus (brand font) |
| Hero title | 2.5–3.5 rem mixed serif and sans with gradient (`page.js:289-292`) | 2.25 rem (36 px) at ≥768, 1.875 rem (30 px) below. Weight 600, tracking -0.01em, the **whole title** filled with `linear-gradient(135deg, #da7756, #bd5d3a)` via `bg-clip-text`. Text = existing `t('search.title')`; no extra accent word |
| Hero subtitle | 20 px / 500 / 1.625, `#4a4538`, margin-bottom 40 px (`globals.css:654-660`) | 1.125 rem (18 px) at ≥768, 1 rem below, weight 500, line-height 1.625, max-width 42rem, centred, colour `#4a4538` light / `rgb(var(--osint-text-muted))` dark. Text = the existing subtitle |
| Card query | `text-xl` 20 px bold, truncate (`SearchCard.js:1233`) | 20 px, weight 700, serif, truncate |
| Phase label | `text-lg` 18 px semibold (`SearchCard.js:1199`) | 18 px, weight 600, sans |
| Phase description | `text-sm` 14 px, gray-500 (`SearchCard.js:1263`) | 14 px, `text-osint-muted` |
| Section header in card | `text-sm` medium, icon 16 px (`SearchCard.js:1493`) | 14 px, weight 500, serif, icon 16 px |
| Stat pills | `text-xs` medium, `rounded-full`, px 8 py 4 (`SearchCard.js:1280-1298`) | 12 px, weight 500, `rounded-full`, `px-2 py-1` (today `Pill` is 11 px mono: switch to `mono={false}` and `text-xs` on the search page) |
| Timestamps | `text-sm` gray-400 (`SearchCard.js:1304`) | 13 px sans, `text-osint-muted`, UTC (keep `utcString`) |
| Code | `<pre>` `text-xs` 12 px, `whitespace-pre-wrap`, system monospace | 12 px JetBrains Mono, line-height 1.55 |
| Suggestion row | title 14 px medium, sub-label 12 px (`SearchAutocomplete.js:427-435`) | same |
| Keyboard hint | 12 px, `kbd` px 6 py 2, radius 4, border (`SearchAutocomplete.js:447-448`) | same |

### 1.3 Radii, shadows, blur, spacing

| Token | Value | Source |
|---|---|---|
| Bar radius | 16 px (`rounded-2xl`) | `SearchAutocomplete.js:359` |
| Bar button radius | 8 px; Investigate 10.4 px (`0.65rem`) | `page.js:340,436` |
| Dropdown radius | 14 px; inner, when framed, 12 px | `SearchAutocomplete.js:392,395` |
| Card radius | 12 px (`rounded-xl`) | `SearchCard.js:1159` |
| Result / code block radius | 8 px (`rounded-lg`) | `SearchCard.js:1737,1749` |
| Pill radius | 9999 px (stat pills), 4 px (badges) | `SearchCard.js:1280,120` |
| Popover card radius | 12 px (`--radius-lg`) | `globals.css:249` |
| Bar shadow | `0 1px 2px 0 rgba(0,0,0,0.05)` (`shadow-sm`) | `SearchAutocomplete.js:359` |
| Dropdown shadow | `0 25px 50px -12px rgba(0,0,0,0.25)` (`shadow-2xl`) | `SearchAutocomplete.js:392` |
| Card shadow | `0 20px 25px -5px rgba(0,0,0,0.10), 0 8px 10px -6px rgba(0,0,0,0.10)` (`shadow-xl`); dark: same values at 0.35/0.30 | `SearchCard.js:1159` |
| Popover shadow | `0 10px 25px rgba(0,0,0,0.15)` | `page.js:465,521,656` |
| Blur | none on the search page (only `backdrop-blur-sm` on the unused full-screen spinner, `LoadingSpinner.js:87`) | none. Keep the app's tab-bar blur |
| Hero padding | 80 px top and bottom (48 px below 768) | `globals.css:588,893` |
| Container | max 1280 px, padding 16 / 24 / 32 at <640 / ≥640 / ≥1024 | `globals.css:224-243` |
| Hero content width | 1000 px | `page.js:283,305` |
| Card header padding | 24 px top, 24 px sides, 16 px bottom | `SearchCard.js:1162` |
| Card section padding | 24 px sides; header margin 16 top / 8 bottom; body 8 top / 16 bottom | `SearchCard.js:1488-1499` |
| List gap | 16 px between cards (`space-y-4`), 32 px between sections (`mb-8`) | `page.js:831-836` |

### 1.4 Search bar dimensions

OSINTsaas bar (`SearchAutocomplete.js:359-384`, buttons `page.js:319-451`):
- Wrapper: flex, 1 px border, radius 16, `shadow-sm`. The input is `px-6 py-4 text-base`, so the bar is **58 px tall** (56 + 2 border).
- Action cluster: `gap-1.5 pr-1.5`, so 6 px gap and 6 px right inset.
- Square buttons: **44 × 44**, radius 8, 1 px border, icon 20 px. A button that is on, or has its popover open, is filled `#da7756` with white glyph and no border.
- Primary button: **min-width 96 px, height 44 px**, padding 0 20 px, radius 10.4 px, weight 600, 15.2 px.
- Width: 100 % of a 1000 px column. There are no breakpoints of its own.

JapanOSINT spec:

| Breakpoint | Bar height | Radius | Input padding / size | Square buttons | Investigate | Width |
|---|---|---|---|---|---|---|
| < 640 px | 52 px | 14 px | `px-4`, 16 px text (16 px prevents iOS zoom) | 40 × 40, icon 18 | min-w 0, h 40, px 14, label kept | 100 % of the page column |
| 640–1023 px | 58 px | 16 px | `px-6`, 16 px | 44 × 44, icon 20 | min-w 96 px, h 44, px 20 | 100 % up to 1000 px |
| ≥ 1024 px | 58 px | 16 px | `px-6`, 16 px | 44 × 44 | min-w 120 px (fits "調査" and "Investigate" alike) | max 1000 px, centred |

On phones the Save-as-alert label hides (it already does) and the button becomes a 40 px square.

---

## 2. Components: source, layout, states, motion

### Motion defaults: read this first

OSINTsaas mostly does **not** set durations. framer-motion's defaults then apply, and those are what give the page its feel. JapanOSINT's `motion` 15 package (`client/package.json`) is the same library under its new name, with the same defaults. To match, **omit** `duration`/`ease` where OSINTsaas omits them, or write them out as below:

| Name | Value | When framer uses it |
|---|---|---|
| `springDrop` | `{ type: 'spring', stiffness: 500, damping: 25, restSpeed: 10 }`: damping ratio 0.56, about 0.28 s response, one small overshoot | `x`, `y` with no transition given |
| `springScale` | `{ type: 'spring', stiffness: 550, damping: 30 }` (critically damped when going to 0) | `scale` with no transition given |
| `fadeEase` | `{ duration: 0.3, ease: [0.25, 0.1, 0.35, 1] }` | `opacity`, colours with no transition given |
| `tweenDefault` | `{ ease: 'easeInOut' }` | when only `duration` is given |
| Tailwind `transition-*` | 150 ms `cubic-bezier(0.4, 0, 0.2, 1)` | every CSS `transition-colors` / `transition-all` |
| `animate-pulse` | `opacity 1 → 0.5 → 1`, 2 s `cubic-bezier(0.4, 0, 0.6, 1)` infinite | everything "working" |
| `claude-pulse` | same keyframes, 2 s `ease-in-out` (`globals.css:855-862`) | the Active heading |

Replace `client/src/components/search/motionPresets.js` with these named exports. Keep the existing names so imports do not change; change their values:
- `heroIn = { initial:{opacity:0,y:20}, animate:{opacity:1,y:0}, transition:{duration:0.6} }` (`page.js:284-288`)
- `searchBarIn = { initial:{opacity:0,y:30}, animate:{opacity:1,y:0}, transition:{duration:0.6, delay:0.2} }` (`page.js:299-303`)
- `templatesIn = { initial:{opacity:0}, animate:{opacity:1}, transition:{delay:0.2} }` (`page.js:796-799`)
- `dropdown = { initial:{opacity:0,y:-10}, animate:{opacity:1,y:0}, exit:{opacity:0,y:-10} }`. No transition: spring for `y`, `fadeEase` for opacity (`SearchAutocomplete.js:388-391`)
- `rowIn(i) = { initial:{opacity:0,x:-20}, animate:{opacity:1,x:0}, transition:{delay: Math.min(i,10)*0.05} }` (`SearchAutocomplete.js:410-413`)
- `sectionFold = { height: { duration:0.5, ease:[0.4,0,0.2,1] }, opacity: { duration:0.7, ease:[0.4,0,0.2,1] } }` (`SearchCard.js:1387-1392`)
- `innerFold = { height: { duration:0.2, ease:[0.4,0,0.2,1] }, opacity: { duration:0.6, ease:[0.4,0,0.2,1] } }` (`SearchCard.js:1409-1410`)
- Keep: `phaseFade` (0.3), `progressFade` (0.15 easeOut), `HEADER_SLIDE_PX` (-28), `headerSlide` (0.3 easeOut), `spinnerOut` (0.2), `chipPop`, `skeletonBar(i)` (delay i × 0.1, `SkeletonLoader.js:25`), `layoutGlide`.

`MotionConfig reducedMotion="user"` stays on the page. `Fold` already snaps height under reduced motion, and the CSS rule in `index.css:105-118` covers the rest.

### 2.1 Page layout and hero (idle state)

**Source.** Hero section: `search/page.js:282-297`.
- `.claude-hero` gradient band at `globals.css:586-596`, padding 80 px.
- Centred title and subtitle in a 1000 px column.
- Bar block at `page.js:299-304`.
- Quick templates as centred badges with a serif heading at `page.js:796-825`.
- Empty state: a centred card with a 56 px tile at `page.js:877-893` / `ClaudeComponents.js:318-344`.

**Layout:**

```
+--------------------------------------------------------------+  <- page top: aura starts at y=0
|                     [ OSINT Search ]   (serif, gradient)     |
|        Pivot on any entity — person, org, domain, ...        |  (subtitle, centred, <= 42rem)
|  +--------------------------------------------------------+  |
|  | [search glyph] email, IP, domain…   [R][H][A] [Investigate] |  58 px bar, max 1000 px
|  +--------------------------------------------------------+  |
|          Try: info@example.com  8.8.8.8  example.com ...     |  centred badges
+--------------------------------------------------------------+
   Active (pulsing clock)                                   n
   [card] ...
   Completed                                   n of 30 kept
   [card] ...
   [empty-state card, centred, max 28rem]
   Workspace runs (unchanged)
```

Where `[R]` = Review rounds toggle, `[H]` = recent searches, `[A]` = save as alert.

**JapanOSINT layout:**
- `SearchPage` stops passing `title`/`subtitle` to `Page`. It renders its own `<header>` hero, centred, using the same `t('search.title')` and subtitle string. Add the subtitle as an i18n key, `search.subtitle`, with en and ja, because it is a literal today (`SearchPage.jsx:179`).
- The hero column is `mx-auto max-w-[62.5rem] text-center`, with vertical padding of 80 px (≥768) or 48 px (<768).
- Below the hero, the lists keep the `max-w-page` column, centred with `mx-auto` (`Page` body today is left-aligned). The card column matches the bar's 1000 px.

**Hero compress (idle → running).** A JapanOSINT addition: OSINTsaas never shrinks its hero, so its results start 400 px down.
- **Trigger.** The first card appears (`active.length + completed.length > 0`).
- **Change.** Hero padding goes 80 → 24 px (48 → 16 on phones). The title goes 36 → 24 px. The subtitle collapses with `Fold`.
- **Motion.** Wrap the hero in `motion.header layout` with `transition={{ layout: { duration: 0.45, ease: [0.4,0,0.2,1] } }}`.
- Under reduced motion it snaps.
- If the owner wants the OSINTsaas layout exactly, drop this behaviour. It is one boolean.

**Templates.**
- OSINTsaas `.claude-badge`: pill, px 12 py 4, 14 px medium, primary/10 background, primary/20 border.
- JapanOSINT: keep the `EXAMPLES` list and keep "fill, never run". Restyle the pills to `.claude-badge` values, centred under the bar.
- The "Try" label stays, rendered as plain sentence case "Try" in 12 px muted sans (no mono, no tracking caps).

**Empty state.**
- Keep it as is (`SearchPage.jsx:367-379`; it is already the OSINTsaas card).
- Change: radius 12, `claude-card` border and surface, `shadow-sm`, title in serif 18 px semibold (`ClaudeComponents.js:331`).
- The button uses the solid primary fill.

### 2.2 Search bar

**Source.** Wrapper `SearchAutocomplete.js:359`, input `:364`, action slot `:380`. Buttons: `page.js:319-451`. Focus state: `focus-within:ring-4 ring-orange-500/20 border-orange-500`, with `transition-all` 150 ms.

**States:**

| State | Look |
|---|---|
| Rest | background `rgb(var(--osint-panel))` (light `#f9fafb`, dark `#1f1b18`), 1 px border (light `#d1d5db`, dark `#3d332a`), `shadow-sm` |
| Hover | no change (OSINTsaas has none) |
| Focus-within | border `rgb(var(--search-ring))`, plus `box-shadow: 0 0 0 4px rgba(249,115,22,0.20)`, 150 ms |
| Busy (starting) | Investigate shows the ring spinner and "Starting…"; the bar keeps focus styling |
| Disabled Investigate | light: bg `#e5e7eb`, text `#9ca3af`; dark: bg `#2a231e`, text `#6b5d52`, 1 px `#3d332a` |

**Buttons inside the bar, left to right.** Every function stays. Only the shape changes.
1. **Review rounds** (today a `Toggle` with a label, `SearchPage.jsx:221-223`).
   - Becomes a 44 × 44 square icon button (`LuListChecks`, 20 px). It mirrors OSINTsaas's Full Search button (`page.js:319-355`).
   - Off: transparent with a 1 px border. On: filled `#da7756` with a white glyph, plus a 12 px green dot at its top-right corner (`-top-1 -right-1.5`, 2 px ring in the bar colour, `page.js:349-353`).
   - Hover or focus opens a **popover card** (`page.js:455-507`):
     - Header pill (purple/100 on purple/700) reading "Review rounds".
     - Its existing explanation sentence, 12 px.
     - A full-width button "Turn on" / "Turn off".
   - Popover motion: opacity 100 ms (`transition-opacity duration-100`), with a 150 ms close delay on mouse leave (`page.js:52-64`).
   - Keyboard: Enter or Space toggles; focus shows the popover; Escape hides it.
   - `aria-pressed`. The label "Review rounds" stays the accessible name.
2. **Recent searches** (`LuHistory`): 44 square. It is filled while open, mirroring Filter at `page.js:396-419`.
3. **Save as alert** (`LuBellPlus`).
   - 44 square below 1024 px; at ≥1024 px a 44-high button with its label.
   - Disabled while the box is empty (unchanged). Visible only for analyst and above (unchanged).
4. **Investigate.**
   - Solid fill `#da7756`, hover `#c86645`, white, weight 600, 15.2 px, radius 10.4, height 44.
   - Keep `whileHover {y:-1}` and `whileTap {scale:0.97}`. OSINTsaas's `.claude-search-btn` scales 1.05 on hover and 0.95 on press (`globals.css:427-434`). Keep JapanOSINT's milder values on the in-bar button.
   - **Spinner placement:** while `busy`, a 16 px ring spinner sits **left of the label**, 8 px gap, label "Starting…" (new key `search.starting`, en/ja). Ring: 2 px border, track `rgb(var(--osint-border))`, arc `#fff`, `claude-spin` 0.8 s linear (`globals.css:718-730`, `page.js:443-447`). Replace the kit `Spinner size={12}` here.

The leading `LuSearch` glyph stays: 18 px, 20 px from the left edge, muted. OSINTsaas has none, but the glyph tells the box apart from the other fields. Input `pl-12` at ≥640, `pl-10` below.

### 2.3 Suggestion card (pops down under the bar)

**What changes.** Today suggestions are an inline wrap of pill chips **below** the bar (`SearchPage.jsx:259-317`). OSINTsaas shows a **floating card anchored to the bar**: `SearchAutocomplete.js:386-458`. Port the card. The chips go away. Every piece of information they show stays:
- AI marking;
- source;
- More ideas;
- Tab;
- truncation note;
- failure notes;
- the `meta.llm` note.

**Anchoring.** `position:absolute; left:0; right:0; top:100%; margin-top:8px; z-index:40`, inside the bar's `relative` wrapper (`barRef`). Show it when the field is focused (track `focused`, with OSINTsaas's 200 ms blur delay, `SearchAutocomplete.js:370`) **and** at least one of these holds:
- `items.length > 0`;
- `sugg.canExpand`;
- `sugg.expanding`;
- a failure note exists for the current query.

The recent-searches panel and the suggestion card never show together. The recent-searches panel only shows with an empty box (unchanged).

**Frame states:**

| State | Container | Source |
|---|---|---|
| Normal | radius 14, `shadow-2xl`, background `rgb(var(--osint-surface))`, 1 px `rgb(var(--osint-border))`, `overflow:hidden` | `:392` |
| Model thinking (`sugg.expanding`) | radius 14, **padding 2 px**, background `linear-gradient(to right, #f0ebe8, #f5f0ed)` (dark `#5d5048 → #7a6858`); the inner wrapper radius 12 with the surface background | `:392,395` |

**Body, top to bottom.**

1. **Thinking banner.** Only while `sugg.expanding`, from `:396-407`.
   - `px-4 py-6`, centred row, gap 12, banner gradient (table 1.1), radius 12.
   - Contents: `RunLoader` at 24 px; two lines, "Asking the model" (14 px medium, loading text colour) and "for more ideas about this query…" (12 px); then `LuBot` at 24 px in the same colour.
   - New i18n keys: `search.askingModel`, `search.askingModelSub`. Rule 1: this banner shows only while the expand request is actually in flight.

2. **Rows.** List `max-h-96 overflow-y-auto`; rows come from `:408-441`.
   - Row: `button`, full width, `px-4 py-3`, flex, gap 12, left-aligned.
   - Hover: background `rgb(var(--osint-panel))`, 150 ms.
   - Selected (keyboard or mouse-enter): background light `#fff7ed`, dark `rgba(124,45,18,0.30)`, plus a right-aligned 12 px muted "Press Enter". New key `search.pressEnter`; ja "Enter で実行".
   - Icon (16 px) and sub-label by `item.source`. The sources are the ones the server sends (`native/core/suggest.h:17`):

     | source | icon | icon colour | sub-label (new i18n key) |
     |---|---|---|---|
     | `history` | `LuHistory` | `#9ca3af` | "Recent search" (`search.src.history`) |
     | `saved` | `LuBookmark` | accent | "Saved search" (`search.src.saved`) |
     | `service` | `LuServer` | accent | "From the service index" (`search.src.service`) |
     | `llm` | `LuSparkles` | accent | "Model suggestion: not found in history, saved searches or the service index" (`search.src.llm`) |
     | other / missing | `LuSearch` | muted | the raw source string, or nothing |

   - Title: 14 px medium `text-osint-text`, the suggestion `text`. For a query with ` → `, split it as in `QueryTitle`.
   - Keep, on every row: `role="option"`, `id="search-sugg-{i}"`, `aria-selected`.
   - Keep, on the list: `role="listbox"`, `aria-label="Suggestions"`, `id="search-suggestions"`, `data-testid="search-suggestions"`. Tests read these (`__tests__/searchMotion.test.jsx`).
   - **Click behaviour is unchanged: a click runs the suggestion.** OSINTsaas fills instead (`:319-354`), but JapanOSINT's tests and established behaviour run it. Say so in the code comment.
   - Motion: each row uses `rowIn(i)` (x -20 → 0 spring, opacity `fadeEase`, delay i × 0.05 s). Key rows by `source|text` (unchanged) so only new rows animate.

3. **More ideas row.** Shown when `sugg.canExpand`; it is the last row.
   - Same row shape, icon `LuSparkles` accent, title "More ideas", sub-label "Ask the model (Tab)".
   - Its accessible name must still match `/More ideas/`; tests depend on it.
   - While expanding, the row is replaced by the banner above. The test `getByRole('button', { name: /Asking the model/ })` needs a button: render the banner's loader line as a disabled `<button aria-busy="true">` named "Asking the model…".

4. **Notes.** These are the existing in-band notes, each as a 12 px muted line inside the card above the footer, `px-4 py-2`:
   - truncation;
   - "could not be fetched";
   - "could not be asked for more ideas";
   - `More ideas: {meta.llm}`.
   - The text is unchanged (tests match it). They must stay in the card: the rule 2 disclosure stays in-band.

5. **Footer.** From `:444-457`: `px-4 py-2`, background `rgb(var(--osint-panel))`.
   - Left: "Use ↑↓ to navigate, Enter to run it" with `kbd` chips. Add ", Tab for more ideas" when `canExpand` (existing text).
   - Right, while expanding: `RunLoader` at 14 px plus "local model", in the loading text colour.

**Container motion.**
- Wrap it in `AnimatePresence`. The card uses `dropdown` (y -10 → 0 spring with a small bounce, opacity 0.3 s ease) and **exits** the same way.
- The 2026-12-10 note says the suggestions had no exit "because an exit would leave stale chips while a new answer renders". That does not apply to a card keyed on visibility: key the card `"suggest"` (stable), not on the query. Rows update inside it.
- Switching frame normal ↔ thinking: `transition: background 150ms, padding 150ms`.

**Recent-searches panel.** `SearchHistoryDropdown`, opened on focus of an empty box.
- Keep every feature:
  - workspace notice;
  - Manage link;
  - clear with confirm;
  - kind pills;
  - author;
  - relative time;
  - result count;
  - re-run routing;
  - paging footer;
  - retention note.
- Restyle to the same card: radius 14, `shadow-2xl`, surface, border.
- Header strip: `p-4`, title "Recent searches" in 14 px medium (`SearchAutocomplete.js:469-470`), then the workspace notice under it in 12 px muted.
- Rows: `px-3 py-2 rounded-xl` (12 px radius), inset 8 px from the card edge (`space-y-1` inside `p-2`); hover background `rgb(var(--osint-panel))`; a 16 px `LuClock` in `#9ca3af` leads each row (`:494-497`). Today's rows are flat `divide-y`; replace `hover:bg-white/5` with the token, which works in light too.
- Motion: unchanged `dropdown` with exit; position `top-full mt-2`.

### 2.4 Request-in-flight effects

Every effect below is triggered by a real event: a submit, a snapshot or the end of a run. None stands in for progress. This is the 2026-12-10 rule 1 list, still in force.

| Effect | Where | Spec | Source |
|---|---|---|---|
| Investigate ring spinner + "Starting…" | in the button, left of label | 16 px ring, 0.8 s linear | `page.js:443-447` |
| Aura bloom | page backdrop | glow from idle to running over 1.4 s ease-in-out (section 2.8) | JapanOSINT `SearchAura.jsx` |
| Starting card (no snapshot yet) | list | loader 20 px + query + three skeleton bars `h-2`, `bg-accent/15`, widths 2/3, 1/2, 5/6, fade in i × 0.1 s, `animate-pulse` | `SkeletonLoader.js:20-26` |
| Active heading pulse | section heading | `LuClock` 20 px in primary + "Active (n)" serif 24 px, whole heading `claude-pulse` (2 s ease-in-out, opacity 1 ↔ 0.5) | `page.js:832-835` |
| Card glyph loader | card header, **fixed 28 × 28 slot at far left** | `RunLoader` (12 glyphs, 400 ms hard swap), 20 px, primary | `SearchCard.js:1177-1189` |
| Phase icon + label + description pulse | card header | `animate-pulse` while non-terminal | `SearchCard.js:1191-1205,1263-1267` |
| Phase description cross-fade | under the query | AnimatePresence `mode="wait"`, key = phase, opacity 0.3 s | `SearchCard.js:1255-1272` |
| Progress bar | header row, right of label | track `w-24 md:w-32 h-2 rounded-full`, light `#e5e7eb`, dark `#2a231e`; fill `#da7756`, width = server `progress_percent`, `transition-all 300ms`; percent 12 px muted. Block fades in and out at 0.15 s easeOut. Hidden below 640 px except the percent | `SearchCard.js:1207-1228` |
| Service status badge hold | services panel | each status shown ≥ 900 ms, 150 ms fade between (already `useHeldValue`) | `SearchCard.js:58-128` |
| Running service loader | service tile, after the name | 14 px glyph loader. JapanOSINT keeps `ClaudeSpinner` for per-request marks (owner's earlier choice) | `SearchCard.js:1591-1593` |
| Synthesis being written | summary band | three skeleton bars `h-3` (light `#fed7aa`, dark `rgba(154,52,18,0.5)`), then a centred row: loader 24 px, "Writing the synthesis" / "from what the services returned…", `LuBot` 24 px | `SearchCard.js:1411-1428` |
| New entity / service | chips, tiles | `chipPop` (scale 0.9 + fade), only for items the server adds mid-run (`initial={false}`) | `EntityReviewPanel` (prior inventory row 15) |

**Run end** (terminal snapshot), in this order:
1. The loader fades out over 0.2 s.
2. The header row slides x 0 → -28 px over 0.3 s easeOut.
3. The progress block fades out over 0.15 s.
4. The pulses stop.
5. The left edge colour changes over 500 ms (`transition-colors duration-500`, already there).
6. The card glides from Active to Completed: `layoutId`, 0.3 s easeOut (already there).
7. The aura relaxes to idle over 1.4 s.

Sources: `SearchCard.js:1171-1174,1178-1188,1207-1215`.

### 2.5 Results list and the investigation card

**Source.** Card `SearchCard.js:1156-1160`; header `:1161-1384`; sections `:1387-1778`; review `:1781-1793`; error `:1796-1803`.

**Card shell.**
- `rounded-xl` (12 px), background `rgb(var(--search-card))`, **no outer border** except the 4 px left edge, `shadow-xl`, `overflow:hidden`.
- Edge colour per phase: keep JapanOSINT's `PHASE_BORDER` keys and map them to the OSINTsaas hues. Inside the skin, `accent` is terra cotta.
  - `queued` gray-500;
  - `image_analyzing` / `followup_analyzing` purple-500;
  - `gpt_analyzing` / `aggregating` / `awaiting_review` accent;
  - `services_assigned` gray-600;
  - `services_launching` blue-500;
  - `agents_working` blue-400;
  - `preliminary_results` / `completed` green-500;
  - `error` red-500;
  - `cancelled` gray-500.
  - JapanOSINT's cyan for launching/working becomes OSINTsaas blue. Cyan stays the app's "live" colour elsewhere.
- Today: `rounded-[10px] border border-l-4 … p-3 shadow-lg` (`SearchCard.jsx:151-152`). Remove `p-3`; padding moves to the header and the sections.
- Error runs keep `border-neon-red/40` as an outline (rule 1: an error card must not look like a success).

**Header** (`:1161-1163`):
- Padding: `pt-6 px-6 pb-4` at ≥640, `pt-4 px-4 pb-3` below.
- Hover background `rgb(var(--search-hover))`, 150 ms. The whole header toggles the card (unchanged).
- Row 1 holds:
  - a 28 px loader slot;
  - phase icon, 20 px (`h-5 w-5`);
  - phase label, 18 px semibold, `ml-1.5`, with the round suffix;
  - the progress block;
  - at the far right, the **action cluster** (below).
- Row 2: query, serif 20 px bold, truncate, with the ` → ` arrow split (keep `QueryTitle`, arrow 16 px).
- Row 3: phase description, 14 px muted (keep `PHASE_DESC` text).
- Row 4: stat pills, `mt-3`, gap 8, `rounded-full px-2 py-1 text-xs font-medium` with a 12 px icon. Tones from `SearchCard.js:1280-1298`:
  - entities purple-100 / purple-700;
  - launched `rgba(218,119,86,0.2)` / `#da7756`;
  - with-data green-100 / green-700;
  - results blue-100 / blue-700;
  - dark variants `-900/30` / `-400`.
- **Every** JapanOSINT pill stays: running, empty, need a key, failed, skipped. Use the same shape. Running uses cyan, empty neutral, need-a-key amber-100 / amber-700, failed red-100 / red-700, skipped gray. Empty, gated and failed must stay distinct (rule 5: empty is not failed, gated is not failed).
- Row 5: timestamps, `mt-2`, 13 px muted: "started …", "finished …", "took …" (unchanged text, UTC).

**Action cluster** (`:1313-1382`):
- Buttons are `px-3 py-1.5` (36 × 30 px), radius 8, 1 px border, 16 px icon, `hover:bg panel`.
- Map, left to right:
  - **Export JSON** (`LuDownload`);
  - **Save search** (`LuBookmark`): filled `#da7756` when saved, if the state is known; otherwise outline;
  - **Star** (`SaveStarButton`);
  - **Pin to case** (`PinToCaseButton`);
  - **Share view** (`LuLink`);
  - **Expand / collapse** chevron.
- Today these sit in the footer (`SearchCard.jsx:273-289`) as labelled small buttons. Move them into the header cluster at ≥768 px as icon buttons. Each keeps its `title` and gets an `aria-label` with today's label text.
- Below 768 px they stay in the footer row as they are now, to avoid a crowded header.
- They show only when finished, except the chevron (unchanged rule).
- The footer's "Pipeline & details" / "Hide pipeline" text toggle stays at every width: it is the one labelled way in.

**Body sections.** Full-bleed strips: `border-t` plus background `rgb(var(--search-strip))`, `px-6` (`px-4` on phones), header `mt-4 mb-2`, body `pt-2 pb-4`. Order:
1. Stage errors / degraded notice. Unchanged content and colours. Placed directly under the header, inside the card padding, not as a strip.
2. Entity review panel. Unchanged, `px-6 pb-6` (`:1781-1793`).
3. **Folded view** (when not expanded):
   - reasoning line;
   - `EntityChips`;
   - `ServiceStrip`;
   - synthesis band.
   - The synthesis band takes the OSINTsaas summary band: gradient `from #fff7ed to #fffbeb` (dark: orange/amber-900 at 10 %). Header "Synthesis": `LuSparkles` 16 px plus 14 px medium in the loading text colour (`#c2410c` / `#fdba74`), sentence case, no mono caps. A 16 px chevron on the right rotates -90° over 200 ms when that band is collapsed (`:1394-1408`). The body is 14 px, line-height 1.625 (`leading-relaxed`), `EntityHighlighter` (unchanged).
4. **Expanded view.** `PipelineView`, unchanged content, inside a strip.
5. **Raw results.** `ResultsPanel`, in a strip; see 2.6.

**Folds.**
- `Fold` gains `transition` and `speed` props:
  - card-level folds (folded ↔ expanded, Raw results) use `sectionFold` (height 0.5 s, opacity 0.7 s);
  - inner collapsibles (`Collapsible` in `RunPanels.jsx:76`, the panels inside the pipeline view) use `innerFold` (0.2 s / 0.6 s).
- Chevrons rotate `-rotate-90` over 200 ms when collapsed (`:1407,1496,1548,1720`).
- Today's 0.28 s fold is shorter than OSINTsaas's; the owner asked for its transitions.

**Hover-reveal tiles.** Service and entity tiles in the pipeline panels. Tile background `rgb(var(--osint-panel))`, hover `#e5e7eb` / `#352d26`, radius 8, `p-2`. The extra detail unfolds with grid-rows over 200 ms on hover (`:1582,1619`); JapanOSINT already has this. Clicking a service scrolls to its result and flashes a 2 px `#da7756` ring with a 2 px offset for 2 s (`:1566-1576`); already there, recolour only.

**List headings** (`page.js:832-835,853-856`):
- Serif 24 px semibold, with a 20 px icon in the primary colour, `mb-4`.
- "Active (n)" pulses; "Completed" uses `LuSearch`.
- The counts render in the heading as "(n)". Keep the existing `search.completedKept` right-hand note in 12 px muted.
- Replace today's mono caps `SectionLabel` on this page.

**Motion.**
- The card container keeps `layout` + `layoutId` (Active → Completed glide).
- Entrance `cardIn`: drop the explicit `duration: 0.25` so `y` uses the default spring, matching the rest.
- Exit: opacity + scale 0.98.

### 2.6 Code-style result section

**Source.** `SearchCard.js:1712-1773`:
- strip header "Results" with `LuChartColumn` and chevron;
- list `space-y-3 max-h-96 overflow-y-auto`;
- each service is a white / `#1a1a1a` block, `rounded-lg p-3`;
- title row: name 14 px medium, plus a confidence pill green-100 / green-700;
- the payload in a `#f8f3ef` / `#1f1f1f` `rounded-lg p-3 overflow-x-auto` box as `<pre class="text-xs whitespace-pre-wrap" style="color:#b85a3a / #da7756"><code>…</code></pre>`, with entity values highlighted as coloured inline pills (`EntityHighlighter.js:49-64,138-145`).

**JapanOSINT.** `ResultsPanel` / `ResultBlock` (`RunPanels.jsx:440-519`) and `CodeBlock` (`ui/CodeBlock.jsx`).
- Add `tone="ember"` to `CodeBlock`. It is the default when rendered inside the search skin; other pages keep today's look.
- **Outer.** Radius 8, background `rgb(var(--search-code-bg))`, no border, `overflow:hidden`.
- **Header strip.** Keep it: it carries the copy button, the language, the line count and the title.
  - Background transparent, bottom border `rgb(var(--search-code-fg) / 0.15)`, `px-3 py-2`.
  - **Remove the three traffic-light dots.** OSINTsaas has none, and they are chrome.
  - Title: 12 px mono in `rgb(var(--search-code-fg))`.
  - Language and line count: 10 px mono muted (text must still match `/json · 3 lines/i`).
  - Copy button: 1 px border `rgb(var(--search-code-fg) / 0.3)`, text code-fg. Keep `aria-label="Copy payload"`.
- **Body.**
  - Line numbers stay, 11 px, at `rgb(var(--search-code-fg) / 0.35)`, separator `rgb(var(--search-code-fg) / 0.12)`.
  - Code: 12 px JetBrains Mono, line-height 1.55, `whitespace-pre-wrap break-all`, `p-3`.
  - **Token colours go monochrome**, as in OSINTsaas: key, string, number, text all `rgb(var(--search-code-fg))`; bool and null the same plus italic; punctuation at 55 % opacity.
  - Value highlights keep their entity colours (pill: `px-1.5 py-0.5 rounded-md border`, entity bg/text/border triple from `EntityHighlighter.js:49-64`). They are what makes an entity pivotable in the payload.
- **Clip disclosure.** Keep the footer text and the "show all" control exactly (rule 2). Style: `border-t`, 10 px mono, text code-fg.
- **Per-result block.** Wrap each `CodeBlock` in OSINTsaas's result block: background white / `#1a1a1a`, radius 8, `p-3`, title row `mb-2`.
  - Title row: service name 14 px medium, then the **outcome** (`Outcome.jsx`, `data-testid="outcome"`) and **provenance** (`data-testid="provenance"`) where OSINTsaas puts its confidence pill.
  - Both keep today's words and colours. Rule 1: `success` is never read; there is no confidence pill.
- **Panel.** `max-h-[36rem]` stays (JapanOSINT shows more than OSINTsaas's 24 rem). The `{n} with a payload` note stays in the header.
- **Flash ring on reveal.** 2 px `#da7756`, offset 2, 2 s.

### 2.7 Transitions between idle, running and results (summary timeline)

| t | Event | What moves |
|---|---|---|
| 0 | page load | hero fade + rise 20 px (0.6 s easeInOut); bar rise 30 px (0.6 s, +0.2 s); templates fade (+0.2 s); empty card fade (0.3 s) |
| focus, empty box | user | recent panel drops (spring y -10, fade 0.3 s) |
| typing (debounce `SUGGEST_DEBOUNCE_MS` 1500) | answer arrives | card drops (spring); rows slide from x -20, 50 ms apart |
| Tab / More ideas / long pause | expand request in flight | frame becomes the 2 px gradient; banner with loader; footer "local model" loader |
| answer | expand answered | banner leaves; new rows slide in |
| Enter / Investigate | submit | dropdowns exit (spring up + fade); button spinner + "Starting…"; aura blooms (1.4 s); hero compresses (0.45 s) |
| first snapshot | server | starting card becomes the full card (layout); loader in slot; pulses on |
| each snapshot | server | phase text cross-fade (0.3 s); bar width (300 ms); new chips pop; status badges hold 900 ms + 150 ms fade |
| terminal | server | loader out (0.2 s); row slides -28 px (0.3 s); progress fades (0.15 s); edge recolours (0.5 s); card glides to Completed (0.3 s); aura relaxes (1.4 s) |
| expand | user | section unfolds: height 0.5 s, opacity 0.7 s; chevron rotates 200 ms |

### 2.8 Aura / background

The OSINTsaas hero is a 135deg peach band (`globals.css:586-596`) with a hard bottom edge. JapanOSINT has a top-lit fade (`SearchAura.jsx`, `SearchAuraBackground.swift`) that lights only during a run on the web, and always on iOS. Merge them:

- **Always on** (idle intensity 0), on web and iOS, like iOS today and the OSINTsaas hero.
  - This reverses the web-only note in `SearchPage.jsx:181-183` ("lights only while an investigation is in flight"). That note predates the owner's request for the OSINTsaas colours and the full-height fade.
  - **Implementers: confirm with the owner in the PR description.** It is one constant (`const aura = 1` vs `busy || active.length`).
- **Light**, two layers in one `background`:
  - `linear-gradient(180deg, rgba(218,119,86, G) 0%, rgba(218,119,86, G*0.35) 30%, transparent 62%)`
  - over `linear-gradient(180deg, #fed7aa 0%, #ffedd5 24%, #fff7ed 44%, rgba(255,247,237,0) 64%)`
  - with `G = 0.06` idle and `0.20` running.
- **Dark**: `linear-gradient(180deg, rgba(218,119,86, G) 0%, rgba(218,119,86, G*0.35) 30%, transparent 62%)` over `linear-gradient(180deg, #2d1f16 0%, #251a14 24%, #1c1410 44%, rgba(28,20,16,0) 64%)`, with `G = 0.14` idle and `0.40` running.
- **Motion.** The 48 s breath stays (`translateY(-2%) scaleY(1.06)` at 50 %). The intensity change animates the opacity over 1.4 s ease-in-out. Implement it as two stacked layers, idle and running, cross-fading their opacity, because CSS cannot transition a `calc()` inside a gradient.
- Reduced motion: no breath, still fade.

---

## 3. Mapping to JapanOSINT files

### Web

| File | Change | Kept |
|---|---|---|
| `client/src/styles/index.css` | add the `[data-skin='search']` token block (1.1); `@keyframes claude-spin` if not using the kit spinner; `.search-ring-spinner` (16 px, 2 px) | all app tokens |
| `client/tailwind.config.js` | `colors.search.{card,strip,hover,code-bg,code-fg,ring}`, `search-fill`, `search-fill-hover`; `fontFamily.serif: ['var(--search-serif)']`; `boxShadow.search-card`, `search-pop` (`0 25px 50px -12px rgba(0,0,0,.25)`), `search-popover` (`0 10px 25px rgba(0,0,0,.15)`) | everything else |
| `client/src/components/ui/kit.jsx` `Page` (82-102) | add a `backdrop` prop rendered as a direct child of the scroll container, outside the spaced body (section 4); add a `skin` prop that sets `data-skin` on the outer div; optional `centered` for the `mx-auto` body | the rest of the API, every other page |
| `client/src/components/search/SearchPage.jsx` | hero header (2.1); bar restyle and sizes (2.2); Review toggle as square plus popover; suggestion **card** replacing the chip row (2.3); centred templates; serif list headings; aura via `Page backdrop`, always on; delete line 184's inline aura | every handler, deep links, keyboard nav, Tab expand, `review`, `canAlert`, `WorkspaceRuns`, notices, test ids |
| `client/src/components/search/SearchSuggestCard.jsx` (new) | the floating card (frame states, banner, rows, More ideas row, notes, footer) | n/a |
| `client/src/components/search/SearchHistoryDropdown.jsx` | card frame and row styling (2.3) | all data, paging, clear, routing |
| `client/src/components/search/SearchCard.jsx` | shell, header padding, sizes, action cluster at ≥768, serif query, strip sections, synthesis band look, `Fold` speeds | every field, `PHASE_DESC`, stage errors, review panel, stream-lost notice, export, RunActions, expanded-state map |
| `client/src/components/search/RunPanels.jsx` | `StatsPills` shape (`rounded-full px-2 py-1 text-xs`, sans), `Collapsible` header (serif 14 px medium, chevron rotate), result block wrapper, `SynthesisSkeleton` colours | all counters and pills, outcome, provenance, reveal and flash |
| `client/src/components/ui/CodeBlock.jsx` | `tone="ember"` (2.6) | copy, clip and show all, highlights, line numbers, language and line count text |
| `client/src/components/search/Fold.jsx` | accept `transition` (section vs inner) | reduced-motion snap, `keepMounted` |
| `client/src/components/search/motionPresets.js` | values per section 2 (defaults, `sectionFold`, `innerFold`) | export names |
| `client/src/components/search/SearchAura.jsx` | two-layer warm gradient, idle and running cross-fade (2.8) | breath, reduced motion, `pointer-events:none` |
| `client/src/components/shell/AppShell.jsx` | phone top bar overlays on `/search` (section 4) | everything else |
| `client/src/i18n/messages.js` | en/ja: `search.subtitle`, `search.starting`, `search.askingModel`, `search.askingModelSub`, `search.pressEnter`, `search.src.history/saved/service/llm`, `search.reviewRounds`, `search.reviewRoundsHint`, `search.turnOn`, `search.turnOff` | all keys |
| tests | update class-agnostic tests only if a role or text moves; add `SearchAura` placement test (section 4) and a suggestion-card test (opens on focus with items, exits on Escape, rows keep `role="option"`) | existing assertions (More ideas, Asking the model, outcome and provenance test ids, Copy payload, json · n lines, example fills only) |

Replaced:
- the chip suggestion row;
- the `Toggle` with label in the bar;
- the traffic-light dots;
- the mono-caps section labels on this page;
- the 0.28 s folds;
- the 0.18 s dropdown tween;
- the run-only aura.

Kept as they are: the data and every field.

---

## 4. Grey strip: root cause and fix

### Web, main cause

`client/src/components/search/SearchPage.jsx:184`:

```jsx
{aura > 0 && <div className="absolute inset-0 -z-10"><SearchAura intensity={aura} /></div>}
```

This element is passed as a **child of `Page`**. `Page` renders children inside its body div, `client/src/components/ui/kit.jsx:96`:

```jsx
<div className={cx('max-w-page p-4 md:p-6 space-y-4', bodyClassName)}>
  {header}
  {children}
```

The chain:
1. `space-y-4` gives every child after the first `margin-top: 1rem` (`.space-y-4 > :not([hidden]) ~ :not([hidden])`).
2. The aura wrapper is the second child, after the `PageHeader`.
3. On an absolutely positioned box with `top:0; bottom:0`, a margin is honoured. The wrapper's top edge therefore sits **16 px below** the top of its containing block, which is the outer scroll container, made `relative isolate` by `SearchPage.jsx:177`.
4. That 16 px band shows the page background `rgb(var(--osint-bg))`, which is grey: `#f5f7fb` light, carbon `#0b0f14` dark.
5. It is most visible because the fade is strongest at 0 %.

**Fix.** Move the backdrop out of the spaced body.

In `client/src/components/ui/kit.jsx`, `Page`:

```jsx
export function Page({ /* … */ backdrop, skin, /* … */ }) {
  // …
  return (
    <div data-skin={skin} className={cx('h-full overflow-auto', backdrop && 'relative isolate', className)}>
      {backdrop && (
        <div aria-hidden="true" className="pointer-events-none absolute inset-x-0 top-0 h-full -z-10">
          {backdrop}
        </div>
      )}
      <div className={cx('max-w-page p-4 md:p-6 space-y-4', bodyClassName)}>
        {header}
        {children}
      </div>
    </div>
  );
}
```

In `SearchPage.jsx`, pass `backdrop={<SearchAura intensity={aura} />}` and `skin="search"`, then delete line 184.

The one-line alternative, if `Page` must not change, is `className="absolute inset-0 -z-10 !mt-0"` on line 184. The `backdrop` prop is preferred: any future child placed before the aura would bring the bug back.

**Regression test** (`client/src/components/search/__tests__/searchAura.test.jsx`): render `SearchPage` with a run active, take the `.search-aura` element, and assert that its wrapper's `parentElement` is the scroll container and not the `.space-y-4` body. jsdom computes no Tailwind, so test the structure, not the pixels.

### Web, second strip, phones only

`client/src/components/shell/AppShell.jsx:171`: the phone top bar (`md:hidden h-11 … border-b border-osint-border bg-osint-surface`) sits **above** `<main>`. On phones the fade therefore starts 44 px down, under an opaque surface-coloured bar.

Fix:
- On `/search` (`location.pathname === '/search'`), give the bar `absolute inset-x-0 top-0 z-20 bg-transparent border-transparent`.
- Make the content column `relative`.
- On that route, give the Search page body a top padding of `calc(2.75rem + 1rem)` below `md`, so the logo bar floats over the aura.

The desktop sidebar is a separate column and does not cover the content.

`client/index.html:35-40` paints `html/body/#root` `#0a0a0a` / `#f5f7fb` before React mounts. That is not a strip once the page renders, because the aura covers the scroll container. No change needed.

### iOS

There is no equivalent bug. The aura is painted with `.ignoresSafeArea()` twice:
- in `ios/JapanOsintApp/Search/SearchAuraBackground.swift:60`;
- on the stacked `ZStack` at `ios/JapanOsintApp/Search/SearchTab.swift:134-140`.

So it runs under the status bar and the large-title navigation bar. At rest the bar is transparent (scroll-edge appearance), and nothing in the app sets an opaque `UINavigationBarAppearance` or `toolbarBackground`; checked by grep.

Two things can still read as a strip:
1. **Once content scrolls**, the system navigation bar takes its standard material, a grey-tinted blur. This is standard behaviour. If the owner wants the warm fade unbroken while scrolled, add `.toolbarBackground(.hidden, for: .navigationBar)` on the `ScrollView` in `SearchTab`. The trade-off is that content scrolls under the title with no backing.
2. **Light mode.** The glow is halved (`SearchAuraBackground.swift:46`), so the top looks pale. Use the section 2.8 light layers.

---

## 5. iOS translation

### 5.1 Tokens

Add a `SearchSkin` to `ios/JapanOsintApp/Search/` (new `SearchSkin.swift`), resolved by `colorScheme`. This keeps SwiftUI's `theme` for meaning colours (`danger`, `success`) and the rest of the app:

```swift
struct SearchSkin {
    let fill = Color(hex: "DA7756"), fillPressed = Color(hex: "C86645"), deep = Color(hex: "BD5D3A")
    let bg, card, strip, elevated, panel, border, text, textMuted, codeBg, codeFg, ringBorder: Color
    let ring = Color(red: 249/255, green: 115/255, blue: 22/255).opacity(0.20)
    static func resolve(_ s: ColorScheme) -> SearchSkin { s == .dark ? .dark : .light }
    static let dark = SearchSkin(bg: Color(hex: "151210"), card: Color(hex: "151210"), strip: Color(hex: "171310"),
        elevated: Color(hex: "1F1B18"), panel: Color(hex: "2A231E"), border: Color(hex: "3D332A"),
        text: Color(hex: "F4F2F1"), textMuted: Color(hex: "B9B3AC"), codeBg: Color(hex: "1F1F1F"),
        codeFg: Color(hex: "DA7756"), ringBorder: Color(hex: "FB923C"))
    static let light = SearchSkin(bg: Color(hex: "FDFDFB"), card: .white, strip: Color(hex: "F9FAFB"),
        elevated: .white, panel: Color(hex: "F9FAFB"), border: Color(hex: "E5E7EB"),
        text: Color(hex: "3D3929"), textMuted: Color(hex: "847A62"), codeBg: Color(hex: "F8F3EF"),
        codeFg: Color(hex: "B85A3A"), ringBorder: Color(hex: "F97316"))
}
```

Pass it through an `EnvironmentKey` (`\.searchSkin`) set once in `SearchTab.body`. On the Search screens, use `skin.fill` where the code uses `theme.accent` today. Keep `theme.danger` and `theme.success` for outcomes and errors.

Headings: `Font.system(.title3, design: .serif).weight(.semibold)`. The system serif is New York, and it falls back to Hiragino Mincho for Japanese. Use it for the query title (20 pt bold), the section headers "Active" / "Completed" (20 pt semibold) and the card section headers (14 pt medium). Body stays SF.

Radii: card 12, bar 16, bar buttons 8, Investigate 10.4 (use 10), dropdown 14 (inner 12), code 8.

Shadows:
- card `.shadow(color: .black.opacity(0.10), radius: 12, y: 10)` plus `.shadow(color: .black.opacity(0.06), radius: 5, y: 4)`; dark at 0.35 / 0.25;
- dropdown `.shadow(color: .black.opacity(0.25), radius: 25, y: 20)`.

### 5.2 Motion curves

| Web | SwiftUI |
|---|---|
| `springDrop` (500 / 25) | `.interpolatingSpring(mass: 1, stiffness: 500, damping: 25)`; or `.spring(response: 0.28, dampingFraction: 0.56)` |
| `fadeEase` 0.3 s `[0.25,0.1,0.35,1]` | `.timingCurve(0.25, 0.1, 0.35, 1, duration: 0.3)` |
| hero / bar 0.6 s easeInOut (+0.2 s) | `.easeInOut(duration: 0.6)`; bar `.easeInOut(duration: 0.6).delay(0.2)` |
| `rowIn(i)` | `.transition(.rowIn)` with `.interpolatingSpring(stiffness: 500, damping: 25).delay(Double(min(i,10)) * 0.05)` (replace the `.easeOut(0.2)` in `FlowChips`, `SearchTab.swift:588`) |
| `dropdown` | `.transition(.opacity.combined(with: .offset(y: -10)))`, animated by the spring above |
| `sectionFold` | height: `.easeInOut(duration: 0.5)` on the container; content `.transition(.opacity.animation(.easeInOut(duration: 0.7)))` |
| `innerFold` | `.easeInOut(duration: 0.2)` / opacity 0.6 |
| `animate-pulse` | `.opacity(dim ? 0.5 : 1)`, `.easeInOut(duration: 1).repeatForever(autoreverses: true)` (2 s period); for SF Symbols keep `.symbolEffect(.pulse)` |
| header slide -28, 0.3 easeOut | removing the 28 pt `RunLoader` frame inside `withAnimation(.easeOut(duration: 0.3))`; the `HStack` closes up (already at `SearchTab.swift:440-466`) |
| layout glide Active → Completed | `matchedGeometryEffect(id: item.id, in: runSpace)` (already there, `SearchTab.swift:313`) |
| aura 1.4 s | unchanged `.easeInOut(duration: 1.4)` |
| status hold 900 ms + 150 ms | unchanged (`ServiceStatusBadge`, `SearchLiveViews.swift:190`) |

Reduce Motion: springs become `.easeOut(duration: 0.15)` opacity only; pulses off; the loader shows a still ✻ (already).

### 5.3 iOS components mapped

| iOS file | Change | Kept |
|---|---|---|
| `Search/SearchTab.swift` 180-186 | **replace `.searchable(placement: .compatDrawer)` with an in-content `SearchQueryBar`** pinned at the top of the scroll content. The system drawer field cannot hold buttons or the bar sizes. `TextField` + `.submitLabel(.search)` + `.onSubmit { run(query) }`; `@FocusState` drives the ring | `onChange(of: query)` debounce and expand logic (188-232), `consumePendingSearch`, toolbar History and Save-alert items (150-176), `onDisappear` |
| new `Search/SearchQueryBar.swift` | `HStack`: magnifier 18 pt, field (body, padding h 20 / v 16, so 56 pt), Review-rounds square (44 × 44, radius 8, `checklist` symbol; filled `skin.fill` plus 12 pt green dot when on; long-press or tap-and-hold shows the explanation in a `.popover`), Investigate (min width 96, height 44, radius 10, `skin.fill`, white `.semibold` 15 pt; busy = `ProgressView().tint(.white)` 16 pt left of "Starting…"). Background `RoundedRectangle(16).fill(skin.panel)`, stroke 1 `skin.border`; focused: stroke `skin.ringBorder` plus `RoundedRectangle(20).stroke(skin.ring, lineWidth: 4).padding(-4)`, `.easeOut(0.15)`. Compact width (< 390 pt): height 52, buttons 40 | the `Toggle("Review entities between rounds")` row (SearchTab 61-63) goes; its state `reviewRounds` drives the square |
| new `Search/SearchSuggestCard.swift` | the floating card: `.overlay(alignment: .top)` under the bar, `offset(y: barHeight + 8)`, `zIndex(10)`, radius 14, `skin.elevated`, 1 pt border, dropdown shadow. Rows: `HStack(spacing: 12)` icon 16 pt (history `clock.arrow.circlepath` grey, saved `bookmark`, service `server.rack`, llm `sparkles` in `skin.fill`), title `.subheadline.weight(.medium)`, sub-label `.caption`; padding h 16 / v 12; selected row `Color(hex:"FFF7ED")` / `Color(red:124/255,green:45/255,blue:18/255).opacity(0.3)`. Thinking frame: 2 pt `LinearGradient(F0EBE8 → F5F0ED)` (dark `5D5048 → 7A6858`) border plus banner (`RunLoader` 24 pt, "Asking the model", `cpu` symbol). More ideas row, notes and footer as on the web (footer keyboard hint hidden on iOS; keep it on macOS) | `FlowChips` becomes unused on this screen (keep the type; `SearchHistoryView` and others may use it, grep first). Suggestions still need `.onTapGesture` = run, AI marking, `suggestNote`, expand rules |
| `Search/SearchTab.swift` 260-294 (empty, examples) | examples centred under the bar, `.claude-badge` look (`skin.fill.opacity(0.1)` fill, 0.2 stroke, 14 pt medium, capsule); empty-state title in serif; `IconTile` tint `skin.fill` | text, tap fills only |
| `Search/SearchTab.swift` 96-116 (headings) | serif 20 pt semibold with 20 pt symbol in `skin.fill`; "Active" pulses | the Active / Completed split |
| `Search/SearchTab.swift` 420-534 (`SearchRunCard`) | card: radius 12, `skin.card`, two-layer shadow, 4 pt leading edge with OSINTsaas phase hues (update `searchPhaseTint` to the 2.5 list), padding 24/24/16 on regular width and 16 on compact; phase label 18 pt semibold; query serif 20 pt bold; stat chips as capsules; progress track 8 pt tall `skin.panel` with `skin.fill` fill (replace `compatThinProgress` here), `.animation(.easeInOut(duration: 0.3), value: pct)` | every field: entities, discovered, service marks and counts, round suffix, error tint, skeleton when no snapshot, context menu |
| `Search/SearchLiveViews.swift` 345-480 (`JSONCodeBlock`) | add `tone: .ember`: background `skin.codeBg`, no traffic dots (lines 359-364), monochrome `skin.codeFg` tokens (in `highlight`: every token colour becomes `codeFg`, punctuation `codeFg.opacity(0.55)`, bool/null italic), line numbers `codeFg.opacity(0.35)`, radius 8, no outer stroke | copy, clip notice, "Show all", line count text |
| `Search/PipelineView.swift` 738 (result blocks), 1144 (`SearchRunDetailView`) | wrap each `JSONCodeBlock` in the result block (white / `1A1A1A`, radius 8, padding 12) with name plus outcome plus provenance in the title row; section headers serif; strips `skin.strip` | outcome / provenance views and wording, the pipeline diagram |
| `Search/SearchAuraBackground.swift` 45-56 | two warm layers per 2.8 (`LinearGradient` stops in hex, light and dark), glow G idle / running as on the web; keep the breath and `.ignoresSafeArea()` | Reduce Motion, hit testing off |
| `Search/SearchHistoryView.swift` | rows: `clock` 16 pt grey leading; card look only where it appears as a list | data and re-run routing |
| `Shared/ScreenKit.swift` 447-458 | keep `chipPop` / `cardIn` / `rowIn`; add `static var dropdown: AnyTransition { .opacity.combined(with: .offset(y: -10)) }` | |

`matchedGeometryEffect` stays the card glide. Do not add `matchedGeometryEffect` between the bar and the suggestion card: they are different shapes. A transition reads better.

---

## 6. Dependencies

| OSINTsaas | Used for | JapanOSINT equivalent | Decision |
|---|---|---|---|
| `framer-motion` ^12.23 | every entrance, exit, stagger, presence, layout group | `motion` ^15.0.2 (`client/package.json`), import `motion/react`: the same library renamed, with the same defaults | use `motion`; add nothing |
| `@heroicons/react` 24/outline | icons | `react-icons/lu` (Lucide) | keep Lucide; glyph map in `docs/osintsaas-search-essence-2026-12-10.md` §1, plus here `LuListChecks`, `LuBot`, `LuBookmark`, `LuServer` |
| `@headlessui/react` | navbar menu transitions only | none needed | not used on the search page |
| `react-hot-toast` | "Search started!" etc. | kit `Toaster` | keep the kit; **do not** add OSINTsaas's success toasts for start / save / export (noise; the card itself shows the start) |
| Tailwind 3.4 | styling | Tailwind 3.4.15 | same; add tokens per section 3 |
| `clsx` / `tailwind-merge` | class joining | kit `cx` | keep `cx` |
| Google favicon service (`SearchCard.js:1606-1611`) | source favicons | none | **not carried**: it sends every source domain to a third party (prior decision) |

iOS: no packages. Everything above is SwiftUI 17+ (`symbolEffect`, `interpolatingSpring`, `UnevenRoundedRectangle` are already in use).

---

## 7. Other OSINTsaas ideas worth carrying (optional, small)

- **History-list stagger.** `history/page.js:190-199`: a list container with `staggerChildren: 0.1` and items y 20 → 0. Apply it to `WorkspaceRuns` rows on first load only, so polling does not re-stagger.
- **Navbar sliding hover pill.** `Navbar.js:115-130`, `globals.css:501-518`: one indicator moves under the hovered link over 150 ms `cubic-bezier(0.4,0,0.2,1)`, background `rgb(254,237,220)` / `rgba(234,88,12,0.15)`. It suits the sidebar `NavItem`s, but the shell lies outside the search scope; list it for a later pass.
- **Empty-state action focuses the input.** `page.js:887-890`. Already ported.
- **Not carried:**
  - the model selector;
  - the image upload modal;
  - the filters popup, which filters nothing in OSINTsaas: its state is never sent;
  - the rotating hero photo background (`HeroImageBackground.js`, 1.5 s cross-fade, 10 s rotation): stock photos, branding, not data.

## 8. Acceptance checklist

- [ ] Aura reaches y = 0 on desktop and phone, in light and dark, idle and running (screenshot each).
- [ ] Bar is 58 px tall at ≥640 px and 52 px below; buttons are 44 / 40 px; the focus ring is 4 px orange at 20 %.
- [ ] The suggestion card drops with a visible small overshoot, rows stagger 50 ms, Escape exits it with the reverse motion, and ↑ ↓ Enter Tab behave as today.
- [ ] Thinking frame and banner appear only while the expand request is in flight.
- [ ] Card shows the loader in the 28 px slot; at the end the row slides 28 px left; the edge colour matches the phase.
- [ ] Raw results render as terra-cotta monochrome on parchment (light) or `#1f1f1f` (dark); copy, clip notice, outcome and provenance are present.
- [ ] Every pill, notice, field and action from before is still on the page (diff the DOM text of a finished run before and after: only styling may differ).
- [ ] `npm run check` passes; iOS builds for iPhone, iPad and macOS (`compatDrawer` removal must not break macOS).
- [ ] Reduced motion: no springs, no pulses, no breath; folds snap; loaders still.
