# AGENTS.md — SaludAIR Dashboard

## 1. Read-me-first

**Read this whole file before doing anything. If the chat was reset, check [Current status](#12-current-status) and continue with the next unchecked task. Talk to the user in Spanish.**

- UI text: Spanish. Code, comments, commits, docs: English.
- `CLAUDE.md` only points here. This file is the source of truth.
- One phase at a time. End each phase with `npm run test` + `npm run build` passing, this file updated, a commit `phase N: …`, a 3–5 line Spanish summary, then **stop and wait for "continúa"**.

---

## 2. Project summary

SaludAIR is a low-cost wearable PM2.5 monitor for people with asthma in Mexicali / Valle de Mexicali (chemistry course project at CETYS). Team: Ángel Amaya, Román Meza, Clío Parra, Raúl Solís.

**Hardware:** Plantower PMS5003 (UART; PM1.0/PM2.5/PM10 by laser scattering) + ESP32 DevKit V1 + RGB LED (green / amber / red) + rechargeable battery; optional temperature/humidity sensor.

The proposal planned a mobile app. We build a **web dashboard (installable PWA)** instead. It must:

- connect to the device and show the current reading and exposure level,
- fire alerts that never trigger on a single isolated reading,
- store history locally and show it in simple charts,
- explain what PM2.5 is and the prototype's limitations,
- measure and document how well the prototype works — a core feature (§8).

**Not a medical device.** It doesn't diagnose asthma or predict crises; it reports approximate exposure to support simple decisions (reduce outdoor activity, move away from a source). Exact disclaimer, shown on **Live** and **Info**:

> "SaludAIR es un prototipo educativo. Sus lecturas son aproximadas y no sustituyen la indicación de un profesional de salud ni las estaciones oficiales de monitoreo."

Requirements from the proposal: works without internet (device → browser directly); shows lost connection and stale readings; alerts use an average plus minimum persistence; user can review recent readings; simple language, color always paired with text; data stored locally, no medical information requested.

---

## 3. Scope

**v1:** Web Bluetooth (primary), Web Serial over USB (desktop bench tests), Simulator, live view, alerts, sessions with tags, history charts, validation module, CSV/JSON export, settings, info page, PWA (offline + installable).

**Not in v1:** native app, accounts, backend, sending data anywhere, geolocation, medical data, gas sensors (CO/NO₂), crisis prediction, writing settings to the device over BLE RX (future idea).

---

## 4. Stack and platform realities

- Vite + React + TypeScript (strict), Tailwind CSS (v4, `@tailwindcss/vite`) — current stable versions.
- Chart.js via react-chartjs-2 + `chartjs-plugin-annotation` (threshold bands) + built-in decimation (LTTB) for long sessions. Time axis needs a date adapter (`chartjs-adapter-date-fns`) — decimation only works on linear/time axes with `parsing: false`.
- IndexedDB via Dexie, schema version + migrations from day one.
- `vite-plugin-pwa`: service worker, offline app shell, installable manifest.
- Web Bluetooth, Web Serial and Simulator behind one `DeviceSource` interface.
- Vitest for pure logic; Playwright for E2E using the Simulator.
- React Router (hash router, so static hosting on GitHub Pages works without rewrites).
- Static deploy (GitHub Pages / Vercel) over HTTPS.

**Platform realities (handle all):**

- Web Bluetooth: Chrome/Edge desktop and Chrome on Android. Not Safari/iOS → clear message + Simulator and CSV import.
- Web Serial: desktop Chrome/Edge only. Hide it where unsupported.
- "Works without internet" = app loads offline after the first visit → PWA caching. Test with the network off.
- Android notifications require `ServiceWorkerRegistration.showNotification()` (`new Notification()` fails there). Also use `navigator.vibrate` and an in-page banner + optional sound.
- Screen off / background tab can suspend the page and drop BLE on Android. During an active session: request a Screen Wake Lock, warn the user to keep the page open, record any gap as a disconnection, auto-reconnect to the same `BluetoothDevice` when visible again. After a full reload the user must pick the device again (browser rule) — make that one tap.
- Background tabs throttle timers → never rely on `setInterval` for timing; compute everything from packet timestamps.
- No runtime external requests: fonts are system/self-hosted, no CDNs, no analytics.

---

## 5. Data contract (device → dashboard)

Full detail for firmware teammates: `docs/firmware-contract.md` (written in Phase 5). Constants live in `src/config/device.ts`.

**BLE (Nordic UART Service layout):**

| Item | Value |
|---|---|
| Service | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` |
| TX notify (device → dashboard) | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` |
| RX write (reserved, unused in v1) | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` |
| Device name prefix | `SaludAIR` |
| MTU | firmware requests ≥ 64 |

One UTF-8 line per packet, `\n`-terminated, same format over BLE and USB serial, every 2 s:

```
v1,<seq>,<uptime_s>,<pm1>,<pm25>,<pm10>,<pm25_avg>,<lvl>,<rh>,<temp>,<bat_mv>
```

| Field | Meaning |
|---|---|
| `v1` | Protocol version; unknown version → visible error |
| `seq` | +1 per packet, resets to 0 on boot |
| `uptime_s` | Seconds since device power-on (drives warm-up, detects reboots) |
| `pm1`, `pm25`, `pm10` | PMS5003 atmospheric values, µg/m³ |
| `pm25_avg` | Device moving average of the last 10 sensor readings (drives the LED) |
| `lvl` | Level the LED shows: 0 Bajo, 1 Precaución, 2 Elevado |
| `rh`, `temp` | Optional; empty if no sensor |
| `bat_mv` | Battery mV; empty if not measured |

Example: `v1,1842,3684,9,14,18,13.6,0,41.2,27.8,3910`

Rules:

- ESP32 has no RTC → dashboard timestamps each packet on arrival. Store UTC epoch ms; display in `America/Tijuana`.
- Parser handles partial BLE chunks (buffer until `\n`), empty optional fields, out-of-range values and garbage lines — count them as "líneas inválidas", never crash.
- `seq` or `uptime_s` going backwards = device reboot: new boot segment, not packet loss.
- Packet loss = missing `seq` values within a boot segment.
- UUIDs, interval and packet spec in `src/config/`. `docs/firmware-contract.md`: format, example, UUIDs, interval, LED thresholds (same as §8.2), Arduino-style pseudocode for building the line.

---

## 6. Data handling rules

- Raw readings are **never modified**. Corrections (e.g. calibration factor) are applied at read time; every chart/export states raw vs corrected.
- Each session stores a **snapshot of the settings** used (thresholds, windows, persistence, correction factor, approved yes/no), so old results stay reproducible.
- Volume ≈ 1,800 packets/hour. Batch IndexedDB writes (every 5–10 s) and decimate charts for long sessions.

---

## 7. Project layout notes (Phase 0)

- `src/config/defaults.ts` — `Settings` type, `DEFAULT_SETTINGS`, `mergeSettings` (stored ⊕ defaults, ignores junk), `validateSettings`.
- `src/config/device.ts` — BLE UUIDs, serial baud, packet field list, plausible field ranges, display timezone.
- `src/db/schema.ts` — Dexie DB; `SCHEMA_VERSIONS` array: append a new entry to migrate, never edit an old one. Extra tables beyond the prompt: `linkEvents` (disconnect/reconnect gaps) and `referenceDatasets` (import metadata).
- `src/db/settingsRepo.ts` — load/save/reset settings (single row id `current`).
- `src/i18n/es.ts` — all UI strings. `src/routes.ts` — route paths. `src/AppRoutes.tsx` — routes (HashRouter in `main.tsx`, MemoryRouter in tests).
- `src/pwa.ts` — service worker registration (prod only); `scripts/gen-icons.mjs` regenerates PNG icons from the same design as `public/icons/icon.svg`.
- `.claude/launch.json` — `preview` (port 4173) and `dev` (5173) for the browser pane. Note: the preview build registers a service worker; after a rebuild, reload (or unregister the SW) to see changes.
- UI kit: `components/ui.tsx` (Card, Eyebrow, Chip, EmptyState, StatTile), `components/icons.tsx` (stroke icon set), `LevelBadge` (+ `LEVEL_STYLES`, `LevelGlyph`), `LevelScale` (3-segment scale from configured thresholds), `ThemeToggle`. Design tokens in `src/index.css` (CSS vars + Tailwind `@theme inline`). Reuse these instead of new ad-hoc styles.
- Live page already renders the real "disconnected / no data" layout (big 1-min value, 5-min badge, scale, connection card, stat tiles, trend card); Phase 3 wires data into it. Settings/Info/Live read `DEFAULT_SETTINGS` until Phase 4 adds the settings store (marked `TODO(phase 4)`).
- Toolchain at setup: Node 24, Vite 8, React 19, TS 6, Tailwind 4, Vitest 5, Dexie 4, react-router 8, vite-plugin-pwa 2.

---

## 8. Measurement methodology (implement exactly; all numbers configurable in Settings)

Defaults live in `src/config/defaults.ts`. Never hard-code thresholds/windows in components.

### 8.1 Signal handling

- **Warm-up:** readings with `uptime_s < 30` are flagged "Calentando sensor…" and excluded from stats and alerts. (Depends on sensor power-on, not browser connection.)
- **Time-based rolling means** of raw pm25, computed from packet timestamps:
  - 1-min mean → big number on Live ("Ahora, promedio 1 min")
  - 5-min mean → level badge and alerts ("Nivel, promedio 5 min")
  - 1-h mean → reference comparison
- A window is **complete** with ≥ 75 % of expected samples. Before the 5-min window is complete but with ≥ 1 min of valid data → show level marked **"estimado"**; with less → **"datos insuficientes"**.
- Label both values clearly so 40 next to a "Precaución" badge doesn't look like a bug.

### 8.2 Exposure levels (provisional)

| Level | 5-min mean PM2.5 | Color + text |
|---|---|---|
| Bajo | < 15 µg/m³ | green, "Bajo" |
| Precaución | 15 – < 35 µg/m³ | amber, "Precaución" |
| Elevado | ≥ 35 µg/m³ | red, "Elevado" |

15 µg/m³ = WHO 2021 24-h guideline; 35 µg/m³ = hourly episode threshold used by the Imperial County community network (both cited in the proposal). Orientative exposure indicators, **not** the official Índice AIRE Y SALUD; the team must review NOM-172-SEMARNAT-2023 and get professor approval. Show **"umbrales provisionales"** until a Settings toggle marks them approved.

The LED reacts faster (10-reading average) than the dashboard level (5-min average). Explain on Info so users aren't confused when they differ briefly.

### 8.3 Alert logic (pure, fully tested state machine)

- **Fire** when the 5-min mean stays ≥ a level threshold for ≥ 2 min continuously.
- **Escalate immediately** (Precaución → Elevado) once Elevado's condition (≥ 35 for ≥ 2 min) is met.
- **De-escalate / clear one level at a time** when the 5-min mean stays < that level's threshold × 0.9 for ≥ 2 min (hysteresis).
- **Cooldown** 10 min before notifying the same level again.
- **Pause** during warm-up and while stale/disconnected; resume without firing on old data.
- Store each alert: start, end, peak, level, session.

### 8.4 Data-quality flags (always visible in a status bar)

| Flag | Condition |
|---|---|
| Desconectado | no link |
| Lectura desactualizada | connected but no packet for > 10 s |
| Pérdida de paquetes | % missing seq per session |
| Humedad alta | RH > 80 %: "la lectura puede estar sobreestimada" (Plantower overreads at high humidity) |
| Calentando sensor | `uptime_s < 30` |
| Reinicio del dispositivo | boot segment changed |
| Batería baja | `bat_mv` below a configurable value |

### 8.5 Validation module (dedicated page, guided step by step)

Every test is a session with a test type. Results export to CSV for the written report.

| Test | Procedure | Metrics |
|---|---|---|
| Environments | Sessions tagged interior / exterior / fuente controlada (no people exposed to smoke) / recorrido | mean, median, max, P95, SD, minutes in each level, # alerts |
| Repeatability | Stationary, same spot, ≥ 10 min, ≥ 3 runs | mean, SD and CV % per run and across runs (CV inflates at very low concentrations → always show SD too) |
| Reference comparison | Import CSV `timestamp,pm25` from an official station or nearby monitor; co-locate if possible | see below |
| Battery | Full charge, run until device stops | runtime from `uptime_s` and first→last packet, mV curve |
| BLE range & reconnect | 1 m steps away from device; BT off/on | packet loss % per distance, # disconnects, mean reconnect time |
| LED vs dashboard | Any session | % of packets where device `lvl` ≠ level computed from `pm25_avg` with dashboard thresholds |

**Reference import:** preview before saving; ask the file's timezone (default `America/Tijuana`) and whether hourly timestamps mark start or end of the hour; reject unparseable rows with a count. Align device and reference to hourly means (≥ 75 % completeness; allow 10-min alignment if the reference has finer resolution). Compute n, mean device, mean reference, bias, MAE, RMSE, Pearson r, R², linear fit (slope, intercept). Scatter plot with 1:1 line and fit line. If n < 10 → "muestra insuficiente para conclusiones". Offer the fit as optional correction factor (off by default; see §6).

### 8.6 Session summary (shown + exported for every session)

Duration, valid-data %, mean / median / max / P95, time-weighted average, minutes and % per level, # alerts, packet loss %, # disconnects, # reboots, battery start/end, RH mean/max, tags, settings snapshot.

**Exports:** CSV with a metadata header (session, dates, units, raw/corrected, settings snapshot) + per-reading rows; JSON for full backup/restore of all data.

---

## 9. Pages, simulator, structure, testing

### Pages

- **En vivo** — big 1-min value, level badge (5-min, color + text), time since last update, status bar (§8.4), 10-min sparkline with threshold bands, battery, RH, connect button (BLE / USB / Simulador), start/stop session with tags, disclaimer.
- **Sesiones** — list with filters by tag/test type; detail with time-series chart (threshold bands, alert markers, gaps shown as gaps), summary, export.
- **Validación** — tests in §8.5, guided, with results and export.
- **Configuración** — thresholds, windows, persistence, hysteresis, cooldown, staleness timeout, warm-up, RH and battery limits, approval toggle, correction factor, export/import backup, reset data (with confirmation).
- **Información** — what PM2.5 is, what each level means, LED vs dashboard timing, limitations (calibration, humidity, airflow, placement — don't cover the air inlet), sources from the proposal.

Design: calm, readable at a glance on laptop and Android phone. Responsive, light/dark, WCAG AA, color never the only signal, keyboard navigable. Not a generic template.

### Simulator

Emits the exact §5 line format (exercises the real parser). Baseline 8–12 µg/m³ with noise, spikes 40–80, RH drift, random dropped seq, a reboot event, warm-up from `uptime_s = 0`, slowly falling `bat_mv`, occasional garbage lines. Scenarios: limpio / tráfico / fuente controlada / humedad alta / desconexión / reinicio. Speed-up ×1, ×10, ×60 via simulated timestamps.

### Structure

```
src/
  device/      DeviceSource interface, bleSource, serialSource, simulatorSource, lineParser
  core/        averaging, levels, alerts, quality, stats, validation, referenceAlign (pure + tested)
  db/          Dexie schema + migrations: sessions, readings, alerts, referenceData, settings
  config/      defaults (thresholds, windows, UUIDs, interval)
  pages/       Live, Sessions, SessionDetail, Validation, Settings, Info
  components/  LevelBadge, BigReading, StatusBar, TimeSeriesChart, ScatterChart, StatCard
  i18n/        es.ts (every UI string)
docs/
  firmware-contract.md
  manual-test-checklist.md
firmware/
  PlatformIO project (ESP32 DevKit V1, see §12 firmware map below)
```

### Testing

- **Unit (Vitest)**, written first for `src/core` and the parser: partial chunks, garbage lines, reboot detection, loss %, window completeness, "estimado" level, alert fire/escalate/clear/cooldown, single spike never alerts, stats vs hand-computed fixtures, reference alignment with timezone and start/end-of-hour.
- **E2E (Playwright)** with Simulator: connect → session → alert → stop → summary → export downloads.
- **Manual:** real BLE/USB, Android, offline, notifications → `docs/manual-test-checklist.md`, mark what was checked.

---

## 10. Commands

| Task | Command |
|---|---|
| Install | `npm install` |
| Dev server | `npm run dev` |
| Unit tests | `npm run test` |
| Unit tests (watch) | `npm run test:watch` |
| Type check | `npm run typecheck` |
| Lint | `npm run lint` |
| E2E (Playwright, installed Chrome) | `npm run test:e2e` |
| Contrast check | `npm run check:contrast` |
| Build | `npm run build` (GitHub Pages: `BASE_PATH=/<repo>/ npm run build`) |
| Preview build | `npm run preview` |
| Screenshots | `SCREENSHOTS=1 npx playwright test screenshots` |
| Deploy | push to `main` → `.github/workflows/deploy.yml` (GitHub Pages) |

---

## 11. Working rules for agents

1. Read AGENTS.md first; work on the next unchecked task unless told otherwise.
2. One phase at a time; end each phase with tests + build passing, AGENTS.md updated, a commit, a short Spanish summary, then wait for "continúa".
3. Business logic only in `src/core` as pure, tested functions; components only render.
4. No hard-coded thresholds, windows, UUIDs or UI strings outside `src/config/` and `src/i18n/`.
5. Raw data is never modified; sessions keep a settings snapshot.
6. No data leaves the browser; no external requests at runtime.
7. Color always paired with text; disclaimer on Live and Info.
8. Use the relevant skills on each phase (see Skills per phase below).
9. Decision changed → update AGENTS.md + Decision log; never diverge silently.
10. Blocked on a team decision → add to Open questions, keep going with the Simulator.

**Skills per phase** (Claude Code `anthropic-skills:*`; if missing, use the closest one):

| Phase | Skills |
|---|---|
| 0 | context-engineering, planning-and-task-breakdown, incremental-implementation |
| 1–2 | test-driven-development, api-and-interface-design, incremental-implementation |
| 3–4 | frontend-ui-engineering, dataviz, test-driven-development |
| 5 | security-and-hardening, debugging-and-error-recovery, documentation-and-adrs |
| 6 | dataviz, test-driven-development |
| 7 | frontend-ui-engineering, code-simplification, code-review-and-quality |
| 8 | browser testing (built-in browser pane; no Playwright skill exists — use Playwright directly), shipping-and-launch, ci-cd-and-automation |

---

## 12. Current status

- [x] **Phase 0 Setup** (2026-11-08): tooling, strict TS, Tailwind, routing, i18n, settings defaults, Dexie schema v1, PWA skeleton, CI-ready scripts
- [x] **Phase 1 Data layer** (2026-11-08): line parser + tests, DeviceSource, Simulator
- [x] **Phase 2 Core logic** (2026-11-08): averages, levels, alert state machine, quality flags, stats + tests
- [x] **Phase 3 Live page** + notifications (service worker), wake lock (2026-11-08)
- [x] **Phase 4 Sessions** (2026-11-08): persistence, list, detail, charts, CSV/JSON export, backup/restore
- [x] **Phase 5 Real device** (2026-11-08, code done; **not yet tested with real hardware**): Web Bluetooth, Web Serial, reconnect, browser-support messages, docs/firmware-contract.md
- [x] **Phase 6 Validation page** (2026-11-08): all tests, reference import, scatter, metrics export
- [x] **Phase 7 Info page and polish** (2026-11-08): responsive, dark mode, empty states, accessibility pass, offline check
- [x] **Phase 8** (2026-11-08): E2E tests, deploy config, README for teammates, manual checklist, screenshots

**Definition of done (spec §12) — status 2026-12-01:**
- [x] Works end-to-end with the Simulator.
- [ ] Works with a real ESP32 over BLE (desktop + Android) and USB — verified 2026-11-10 (desktop Chrome, emulated sensor) and **2026-12-01 over USB with the real PMS5003 wired** ("Conectado" / "Datos en orden", live readings every 2 s). **BLE path blocked this session**: Windows Bluetooth radio is off again (all `Bluetooth`-class PnP devices show status `Unknown`, not `OK`) — same issue as 2026-11-10; needs the user to re-enable it in Windows Settings before BLE can be retested. **Android not yet exercised** (see `docs/manual-test-checklist.md`).
- [x] Loads and works with the network off after the first visit (verified on the production build).
- [x] A single spike never triggers an alert (unit-tested in `core/alerts.test.ts`).
- [x] Disconnected / stale / packet loss / reboot / high humidity / warm-up states are visible.
- [x] Every session and validation test exports to CSV with metrics and settings snapshot.
- [x] `npm run test`, `npm run test:e2e` and `npm run build` pass.
- [x] Checked in a real browser, screenshots in `docs/screenshots/` (Live, Session detail, Validation; desktop + mobile).
- [x] Deployed over HTTPS: **https://lexangel05.github.io/saludair/** (repo https://github.com/LexAngel05/saludair, public; GitHub Pages source = GitHub Actions; every push to `main` redeploys).

**Next tasks (all phases done; remaining work needs people/hardware):**
1. ~~Create the GitHub repo and deploy~~ — done 2026-11-08 (see Definition of done). Push to `main` only when the user asks.
2. ~~Hardware team implements `docs/firmware-contract.md`~~ — firmware written and flashed 2026-11-10; ~~connect from the dashboard over BLE on desktop~~ — done and verified same day. ~~Sensor still emulated~~ — **real PMS5003 wired and verified 2026-12-01** (`HAS_PMS5003=1`, UART2 real frame parsing implemented). Next: re-enable Windows Bluetooth and retest BLE with the real sensor; same test over Android; run the rest of `docs/manual-test-checklist.md`.
3. Run the real validation tests and fill in the report; resolve Open questions (thresholds after NOM-172 review → toggle "Umbrales aprobados").
4. Optional: `npm audit` review of dev dependencies; 320 px / tablet and screen-reader passes.
5. Dashboard: Live page now shows a giant "DATOS SIMULADOS" banner whenever `live.kind === 'simulator'` (`components/SimDataBanner.tsx`), so simulated readings can never be mistaken for the real device; it disappears the instant a real BLE/USB connection is used instead. Done 2026-12-01.

**Phase 8 notes:**
- `playwright.config.ts` builds + previews on port 4174 and uses the installed Chrome (`channel: 'chrome'`; set `PW_CHANNEL=chromium` after `npx playwright install chromium` on CI). Service workers blocked in E2E.
- `e2e/session-flow.spec.ts` — Simulator "Tráfico" ×60 → session → alert banner → stop → detail → CSV download content checks; clean air stays quiet; every page loads.
- `e2e/screenshots.spec.ts` — `SCREENSHOTS=1` regenerates `docs/screenshots/*.png`.
- `.github/workflows/deploy.yml` — lint, unit tests, contrast, build with `BASE_PATH=/<repo>/`, deploy to Pages (E2E not run in CI: needs Chrome; add `npx playwright install --with-deps chromium` + `PW_CHANNEL=chromium` to enable).

**Polish notes (Phase 7):**
- Info page: what PM2.5 is, levels (scale + meanings, provisional/approved chip), LED vs dashboard timing, how to wear it (don't cover the inlet), limitations (calibration, humidity, airflow/placement, not medical, no gases), privacy, sources (WHO 2021 + Imperial County are the ones cited in the proposal; NOM-172 and PMS5003 datasheet as technical references), team credit.
- Code splitting: all pages except Live are `React.lazy`; Live lazy-loads `TimeSeriesChart` (Chart.js). Main chunk 408 kB (129 kB gzip); no size warning. All chunks are precached by the SW.
- `npm run check:contrast` — computes WCAG ratios for every text/background token pair in light and dark (fails < 4.5). Fixed light `--ink-faint` (was 4.0).
- Offline verified on the production build: after first visit, stopping the server → app loads, Simulator connects, chart chunk and lazy pages load from the SW cache, no console errors.

**Validation map (Phase 6):**
- `core/referenceAlign.ts` — `zonedToUtc` (Intl-based, DST-aware, no library), `parseReferenceCsv` (`,`/`;`, decimal comma with `;`, header auto-detect, `YYYY-MM-DD HH:mm`, `DD/MM/YYYY HH:mm`, ISO with Z/offset, `24:00`; end-of-interval stamps shifted back by the detected resolution; rejects counted), `alignToBins` (≥ 75 % completeness on both sides; hourly or 10-min), `compareMetrics` (n, means, bias = mean(device − ref), MAE, RMSE, Pearson r, R², OLS **device = slope × reference + intercept**, `sufficient` = n ≥ 10), `correctionFromFit` (inverts the fit → corrected = (raw − b)/m).
- `core/validation.ts` — `repeatability` (per run + across run means), `batteryResult`, `reconnectTimes`, `bleRangeRows`, `ledMismatch`.
- `core/exportCsv.ts#metricsCsv` — generic results CSV with `#` metadata.
- `db/referenceRepo.ts` — reference datasets + rows.
- UI: `pages/ValidationPage.tsx` (WAI-ARIA tabs), `components/validation/shared.tsx` (`useTestSessions`, `StartTestPanel` starts a session with `testType`/`testParams`, `TestLayout`, `DataTable`, `ExportButton`), `components/validation/tests.tsx`, `components/validation/ReferenceTest.tsx`; charts `ScatterChart` (x = reference, y = device, 1:1 + fit lines, HTML legend) and `SimpleLineChart` (battery mV).
- "Guardar como factor de corrección" stores slope/intercept but leaves `correction.enabled` as it was (off by default), per spec.

**Device map (Phase 5):**
- `device/bleSource.ts` — chooser filtered by `namePrefix` + NUS service; TX notifications decoded with a streaming `TextDecoder` (multi-byte chars split across notifications are safe); unexpected drop → `reconnecting`, retry same device with backoff 1 s → 30 s, immediate retry on `visibilitychange` visible; user disconnect never retries. Errors mapped to `DeviceError` codes (cancelled chooser = `user-cancelled`, not shown).
- `device/serialSource.ts` — Web Serial 115200 baud, read loop with streaming decoder; unplug → `reconnecting`, re-plug of the same port → reopen.
- `platform/support.ts` — `detectSupport()` → ble / serial / ios / secure. `ConnectionCard` hides USB where unsupported and explains iOS / non-Chrome / non-HTTPS.
- `docs/firmware-contract.md` — for the hardware team: transport, line format, ranges, empty optional fields, reboot/seq rules, LED thresholds, Arduino pseudocode, self-test.

**Firmware map (2026-11-10, updated 2026-12-01; outside the 8 web phases — hardware track):**
- **Real PMS5003 wired and verified 2026-12-01.** `HAS_PMS5003` flipped to `1`; `pmsPoll()` reads UART2 (9600 8N1, RX=GPIO32/TX=GPIO33, auto-swaps pins if no frame arrives within 4 s in case TX/RX are crossed), reassembles the 32-byte frame (`0x42 0x4D` + len=28 + 13 data words + checksum), verifies the checksum, and takes the atmospheric PM1/PM2.5/PM10 words (bytes 10–15). `pmsFresh()` gates `readPm()`: no valid frame for 5 s → the loop sends nothing that tick (dashboard shows "Lectura desactualizada" instead of fake zeros) rather than silently reporting stale data as current.
- Diagnosed a "sensor reads all zero" scare: frames were well-formed (checksum OK, 0 bad frames) but PM1/PM2.5/PM10 stayed at 0 for 90+ seconds, well past the 30 s warm-up. Added a temporary `PMS_RAW_DEBUG` build flag (`PLATFORMIO_BUILD_FLAGS=-DPMS_RAW_DEBUG pio run -t upload`) that also prints the raw CF=1 words and the `cnt0.3um` particle count. That count was nonzero and varying (41–59 per 0.1 L) — proof the laser and fan are both working and genuinely detecting particles; the PM mass concentration rounds to 0 µg/m³ at that low a particle count, which is a legitimate "very clean air" reading, not a wiring or parsing bug. Left the debug block in `main.cpp` (opt-in only, zero cost unless that flag is passed) for future hardware debugging.
- COM port shifted from COM4 to **COM6** between sessions (CH340 ports renumber across USB replugs/reboots) — `platformio.ini` updated; re-check with `pio device list` if a future upload fails to find the port.
- Verified over USB Serial from the dashboard: "Conectado" / "Datos en orden", live 0 µg/m³ readings updating every 2 s, matching the serial monitor. **BLE not retested this session** — Windows' Bluetooth radio was off (`Get-PnpDevice | Where FriendlyName -match Bluetooth` showed every Bluetooth-class entry as status `Unknown`, not `OK`); same symptom as 2026-11-10. Needs the user to re-enable it in Windows Settings → Bluetooth & devices.
- `firmware/` — PlatformIO project, `env:esp32dev` (ESP32 DevKit V1, board `esp32dev`, framework `arduino`). Detected on this dev machine as a CH340 USB-serial bridge; `platformio.ini` pins `upload_port`/`monitor_port` to `COM4` — change per machine.
- `firmware/src/main.cpp` — implements `docs/firmware-contract.md` exactly: one `v1,...` line every 2 s over USB serial and BLE NUS (`NimBLE-Arduino` ^2.5.2; **2.x required** — 1.x uses the old `ble_gap_conn_desc*` callback API, not `NimBLEConnInfo&`). Device name `SaludAIR-<4 hex from MAC>` so the dashboard's prefix filter (`SaludAIR`) finds it; advertising restarts on disconnect.
- **Sensor is emulated** (`readPm()`): no PMS5003 wired yet, so it generates a plausible baseline (~5–18 µg/m³) with drift and occasional multi-reading spikes (none in the first boot minute, so warm-up/first readings look clean). Flip `HAS_PMS5003` to `1` and replace `readPm()`'s body with a real UART2 frame read when the sensor is wired — the 10-reading average, LED levels, and packet framing downstream don't change. `HAS_RH_SENSOR` / `HAS_BATTERY_ADC` are the same kind of flag for the optional fields (both `0` for now → `rh`/`temp`/`bat_mv` sent empty, per contract).
- Debug/boot logs are printed with a leading `#` (contract rule: the dashboard and any serial-port reader ignore those as invalid lines, never as data) — see boot sequence, BLE connect/disconnect events.
- Onboard LED (GPIO2) blinks faster as `lvl` rises — bench-visible level indicator until the real RGB LED is wired.
- Bug found and fixed the same day: `NimBLEAdvertising::setName()` silently fails (returns false, no exception) when the main advertising packet has no room left — the 128-bit service UUID (18 bytes) + flags (3 bytes) already leave only ~10 of the legacy 31-byte budget, less than the name needs. Confirmed with a raw `bleak` scan from Python: `local_name` came back `None` even though the service UUID was visible. Fix: `advertising->enableScanResponse(true)` before `setName()`, which routes the name into the scan response packet (its own 31-byte budget) instead. Re-scanning confirmed `local_name = SaludAIR-5020`. Takeaway for next time: a 128-bit custom service UUID essentially mandates scan-response advertising if a name is also needed.
- Verified 2026-11-10: built and flashed over USB (chip `ESP32-D0WD-V3`, MAC `20:50:0d:00:d9:90`); serial monitor shows the boot log then `v1,0,0,...` lines incrementing `seq`/`uptime_s` every 2 s, lvl `0` (Bajo) at baseline. **Paired from the dashboard over Web Bluetooth and verified live** (desktop Chrome, `npm run dev`): picked `SaludAIR-5020` in the chooser, En vivo showed "Conectado" / "Datos en orden" and the 1-min value updating every ~2 s. **Not yet verified:** Android.
- First PlatformIO run downloaded ~300–500 MB (toolchain + framework); from one network that CDN was a single non-anycast server in Germany (~20–30 KB/s, hours); from the home network it was ~7 MB/s (minutes). If a future machine hits the slow case, ask before switching the registry (a faster community mirror exists but is a third-party source — got flagged by the auto-mode classifier last time and needs explicit approval).

**Sessions map (Phase 4):**
- `state/recorder.ts` — `SessionRecorder(db, events)`; readings buffered and `bulkAdd`ed every `dbFlushIntervalMs` (+ on pagehide/hidden via `state/recorderInstance.ts`); alert episodes (one row per episode, level = highest, peak) and link events written as they happen through a serialized write queue. Settings snapshot = `structuredClone(settings)` at start. Wake lock now tied to an active session.
- `db/sessionsRepo.ts` — create/end/get bundle/list/delete, `exportBackup`, `restoreBackup` (atomic replace), `resetAllData` (keeps settings).
- `core/exportCsv.ts` — `sessionCsv` (`#` metadata header incl. settings snapshot JSON + summary, then rows; `pm25_raw` always present, `pm25_value` raw or corrected), `csvEscape` (RFC 4180 + formula-injection guard), `localIso` (America/Tijuana). Downloads add a UTF-8 BOM for Excel.
- `core/backup.ts` — backup JSON format + `parseBackup` validation (rejects other apps, newer schema, bad shape).
- `core/series.ts` — readings → chart series with null gaps (> 3 intervals).
- Pages: Sessions (filters by tag/test type), SessionDetail (raw/corrected toggle only if the snapshot had correction enabled; chart with alert spans; summary; level time; alerts; snapshot JSON; delete with confirm), Settings (form in human units → validated → saved; backup export/import with confirm; reset data with confirm; blocked while recording).

**Live map (Phase 3):**
- `core/liveEngine.ts` — pure: `addPacket` → alert events (5-min mean from packet timestamps; alerts use the mean once it is at least "estimado"), `pause(t)` on link loss, `snapshot({now, link, …})` → short/level/hour means, flags, alert state, 10-min trend with null gaps. Keeps ~1 h in memory.
- `core/decimate.ts` — LTTB per gap-free segment (gaps preserved). Chart.js Decimation plugin NOT used.
- `state/liveStore.ts` — singleton `liveStore` (`useLive()` hook): connect(source) / connectSimulator / setSimSpeed / disconnect, alert delivery (system notification via SW registration → vibrate → optional WebAudio chime; banner always). Listeners for the recorder: `onPacket`, `onAlert`, `onLink`. 1 s refresh is display-only.
- `state/settings.tsx` — `SettingsProvider` / `useSettings()` (Dexie-backed); `AppLayout` pushes settings into `liveStore`.
- `platform/notify.ts`, `platform/useWakeLock.ts` (currently held while connected; Phase 4 switches it to "during a session").
- `charts/TimeSeriesChart.tsx` — linear time axis (no date adapter needed), level bands with text labels, dashed alert spans, tooltip; `charts/useChartTheme.ts` reads CSS tokens and reacts to theme changes.

**Core map (Phase 2)** — all pure, all tested:
- `core/averaging.ts` — `windowMean(readings, endT, windowMs, s)` over (end − window, end], warm-up excluded, `complete` at ≥ 75 % of expected samples, `coveredMs` = count × interval; `rollingMeans` (O(n) two-pointer); `applyCorrection` (read-time only).
- `core/levels.ts` — `classifyLevel`, `levelFromWindow` → `{level, quality: complete | estimated | insufficient}` (estimated when ≥ `minEstimateDataMs` of valid data).
- `core/alerts.ts` — `stepAlert(state, {t, mean5|null}, s)` → events `raise{level, notify}` / `lower` / `end{episode}`. Episode = continuous active period; level = highest reached; peak = max 5-min mean. Null input or a gap > staleTimeoutMs resets timers (pause); active alert is kept during pauses. After lowering a level, that level's clear timer restarts (one level at a time).
- `core/quality.ts` — `computeQualityFlags` (order: disconnected, stale, packet-loss, high-humidity, warmup, reboot, low-battery), `isAlertPaused`.
- `core/stats.ts` — `percentile` (type 7), `describeValues` (sample SD, CV %), `timeWeightedAverage` (gaps > 3 intervals weigh one interval), `summarizeSession` (§8.6; minutes per level from the rolling 5-min level, unclassified time reported separately; `corrected` flag).
- Live 1-min/5-min means use **raw** pm25 (spec §8.1); the correction factor applies to session stats/charts/exports only when the viewer selects "corregido".

**Data layer map (Phase 1):**
- `device/lineParser.ts` — `parseLine` (never throws; reasons: empty, unknown-version, field-count, not-a-number, not-an-integer, out-of-range) and `LineBuffer` (chunk reassembly, overflow guard).
- `core/sequence.ts` — boot segments, reboots, duplicates, loss (`lossPercent`). Missing seq during a link gap counts as loss (per §5 definition); disconnects are counted separately.
- `device/types.ts` — `DeviceSource` interface (`connect/disconnect/now/setListener`, `state`), `DeviceError` codes. `now()` is the source clock: simulated time for the Simulator — use it (not `Date.now()`) for staleness/"time since last packet".
- `device/simulator.ts` — pure seeded generator, scenarios limpio / trafico / fuente-controlada / humedad-alta / desconexion / reinicio; tuning in `config/simulator.ts`. Chunks lines into 20-byte pieces like BLE.
- `device/simulatorSource.ts` — timer-driven `DeviceSource`, `setSpeed(1|10|60)`.
- `device/deviceStream.ts` — source → LineBuffer → parseLine → trackSequence → `StreamPacket` events; `stats` with invalid-line counts by reason and last unknown version.

---

## 13. Session notes

- 2026-11-08 — Phase 0 done: Vite+React+TS strict, Tailwind v4, hash routing with 6 placeholder pages, `i18n/es.ts`, `config/` (defaults, device, levels), Dexie schema v1 with tables + settings repo, PWA skeleton (manifest + generated SW), Vitest setup with config/db/routing tests (19 passing), lint + build passing, checked in browser (desktop + mobile, dark mode, SW registered, offline-ready banner). — Next: Phase 1.
- 2026-11-08 — Visual pass (skill used: frontend-ui-engineering): Manrope font, new tokens, header + bottom nav redesign, theme toggle, UI kit components, Live layout in disconnected state, Validation test cards, Settings current-values list, Info level legend. Checked in browser light/dark, desktop/mobile. — Next: Phase 1.
- 2026-11-08 — User asked to keep advancing through phases without waiting for "continúa" between them ("hay que avanzar hasta donde se pueda"); still commit + update this file per phase. Hardware-dependent checks (real BLE/USB, Android) go to the manual checklist.
- 2026-11-08 — Phase 1 done (skill: test-driven-development; tests written first, seen failing, then implemented). 69 tests passing. Note: `erasableSyntaxOnly` forbids constructor parameter properties — declare fields explicitly. — Next: Phase 2.
- 2026-11-08 — Phase 2 done (skill: test-driven-development; alerts/quality/stats tests seen failing first; averaging/levels tests written alongside). 121 tests passing. — Next: Phase 3.
- 2026-11-08 — Phase 3 done (skills: dataviz for the trend chart — single series, no legend, bands labelled with text, gaps as gaps, tooltip; frontend-ui-engineering). 130 tests. Verified in browser with Simulator "Tráfico" ×60: Elevado alert banner fired, then cleared via hysteresis; no console errors. Wake lock not available in the preview pane (fallback message shown) — check on Android. — Next: Phase 4.
- 2026-11-08 — Phase 4 done (skills: test-driven-development for CSV/backup/recorder — red first; frontend-ui-engineering). 147 tests. Browser check: Simulator → session with tag → stop → detail with chart, alert span, summary; no console errors. Bug found in the browser and fixed with a reproduction test: alert still open at stop was saved with peak 0. — Next: Phase 5.
- 2026-11-08 — Phase 5 code done (skill: test-driven-development for BleSource — red first with a fake Bluetooth; SerialSource tests written alongside). 155 tests. Browser: BLE + USB buttons visible in Chrome; **real ESP32 not tested** (no hardware yet) → manual checklist. Found & fixed: implicit-return `useEffect` in AppLayout crashed the page in dev ("destroy is not a function") — always use braces in effects. — Next: Phase 6.
- 2026-11-08 — Phase 6 done (skills: test-driven-development — referenceAlign/validation tests red first, hand-computed fixtures incl. PST/PDT; dataviz for the scatter: ≥ 2 series → legend, 1:1 reference line dashed/recessive). 171 tests. Browser: injected a synthetic 12 h reference session + hourly dataset via Vite dynamic import → page recovered device = 1.400 × ref + 2.00, n = 12, r = 1.000; saved correction 0.714 / −1.43. Synthetic data removed afterwards. Not yet exercised in the browser: CSV file picker (needs a real file), the other five tests with recorded sessions (logic covered by unit tests). — Next: Phase 7.
- 2026-11-08 — Phase 7 done (skills: frontend-ui-engineering — accessibility/responsive checklist; dataviz guidance kept for charts). Checked: mobile 375 px (no horizontal scroll), light + dark, offline with server stopped, contrast script. Not checked: 320 px and tablet widths explicitly, screen reader pass. — Next: Phase 8.
- 2026-11-08 — Phase 8 done (no Playwright skill exists — used Playwright directly; frontend-ui-engineering for the final fixes). E2E 3/3 passing against the production build; screenshots generated and reviewed; fixed "Simulador (Simulador)" duplicate label. Not done (needs user/team): GitHub repo + deploy, real hardware tests. — Next: see "Next tasks" above.
- 2026-11-08 — Published (user approved): created public repo LexAngel05/saludair in the browser, pushed `main`, set Pages source to GitHub Actions; first workflow run green (lint, tests, contrast, build, deploy). Live site checked: HTTPS, Web Bluetooth available, SW scope `/saludair/`, manifest/icons 200, Simulator + chart work, no console errors. — Next: hardware testing with the checklist (Android over the HTTPS URL).
- 2026-12-01 — Firmware (hardware track): user wired the real PMS5003 to the ESP32 and reported "ya está conectado" + an audible fan; asked to configure/test it with PlatformIO and make sure the dashboard never shows simulated data as if it were real. Found `platformio.ini`/`main.cpp` already mid-edit (uncommitted) with `HAS_PMS5003=1` and a real UART2 reader — built clean, updated `upload_port`/`monitor_port` from the stale COM4 to the now-detected COM6, flashed, and verified over raw serial: valid `v1,...` lines every 2 s. Investigated an all-zero PM reading (see firmware map above) and confirmed via a temporary raw-data debug build that it's a legitimate clean-air reading, not a fault. Added `components/SimDataBanner.tsx` + `es.sim.bannerTitle/bannerBody` so the Live page shows a large "DATOS SIMULADOS" warning whenever `live.kind === 'simulator'`, gone the instant a real device connects — 171 tests, typecheck, lint, build all pass. Verified in the browser: simulator → giant banner visible; USB-connected real ESP32 → banner absent, "Conectado"/"Datos en orden", live updates. BLE retest blocked by Windows Bluetooth being off again — asked the user to re-enable it. — Next: retest BLE once Bluetooth is back on; Android.
- 2026-11-10 — Firmware (hardware track, not a numbered web phase): user has a real ESP32 DevKit V1 (USB-C, CH340 bridge) wired up but no PMS5003 yet — asked for PlatformIO setup + firmware that emulates the sensor until it's wired, with everything logged over serial. Detected on `COM4`; set up `firmware/` (PlatformIO, `env:esp32dev`), wrote `firmware/src/main.cpp` implementing `docs/firmware-contract.md` (NUS BLE + USB serial, identical `v1,...` line, emulated PMS5003, `#`-prefixed debug logs, onboard-LED level indicator). First build hit two issues, both fixed: (1) official PlatformIO registry download was ~20–30 KB/s from this network — a single non-anycast server in Germany, not a general connectivity problem (confirmed: 3.6 MB/s to Cloudflare at the same time) — asked the user before trying a faster third-party mirror (`pioarduino` fork, auto-mode had already blocked that edit as untrusted); user chose to keep the official registry and retry from home, where it ran at ~7 MB/s; (2) pinned `NimBLE-Arduino @ ^1.4.1` resolved to 1.4.x, whose callback API (`ble_gap_conn_desc*`) doesn't match the 2.x API (`NimBLEConnInfo&`) the code was written against — repinned to `^2.5.2`. Built and flashed; serial monitor confirms boot logs + `v1,0,0,...` lines every 2 s, lvl 0 at baseline. Windows' Bluetooth radio was off (adapter present but disabled) — the chooser showed no devices at all until the user turned it on in Windows Settings. Then the chooser still didn't show the device: a raw `bleak` BLE scan (Python) confirmed the ESP32 was advertising its service UUID but with `local_name = None` — `NimBLEAdvertising::setName()` had silently failed because the 128-bit service UUID already used most of the 31-byte legacy advertising budget. Fixed by enabling scan-response advertising (`enableScanResponse(true)`) before `setName()`, which gives the name its own packet; re-scan confirmed `local_name = SaludAIR-5020`. Reflashed, then paired from the dashboard in Chrome (via the browser-automation tool, with the user doing the native chooser selection): **En vivo** showed "Conectado" / "Datos en orden", live 1-min value updating every ~2 s (10 → 18 µg/m³ across one check). Main goal met: real ESP32 → Web Bluetooth → dashboard, no dashboard code changes needed (Phase 5 already covered it). — Next: same test on Android; wire the real PMS5003 and flip `HAS_PMS5003`.

---

## 14. Decision log

| Date | Decision | Why |
|---|---|---|
| 2026-11-08 | Dashboard/PWA instead of native app | One codebase for laptop + Android, installable, no app-store process |
| 2026-11-08 | Web Bluetooth + Web Serial + Simulator behind one `DeviceSource` | BLE for wearable use, USB for bench tests, Simulator for development/tests without hardware |
| 2026-11-08 | NUS UUIDs + `v1` CSV line with `uptime_s` | Standard UART-over-BLE layout; text line is easy to debug on serial monitor; uptime drives warm-up and reboot detection |
| 2026-11-08 | Provisional 15 / 35 µg/m³ on 5-min mean | WHO 2021 24-h guideline and Imperial County episode threshold, pending NOM-172 review + professor approval |
| 2026-11-08 | Raw data immutable + settings snapshot per session | Reproducible results after settings change |
| 2026-11-08 | HashRouter instead of BrowserRouter | Works on GitHub Pages without 404 rewrites; also simplifies offline SW navigation |
| 2026-11-08 | Tailwind v4 via `@tailwindcss/vite` (no tailwind.config) | Current stable; tokens defined in CSS `@theme` |
| 2026-11-08 | ~~System font stack~~ → Manrope Variable self-hosted via `@fontsource-variable/manrope` (bundled, precached as woff2) | User asked for a more attractive UI; bundled font keeps "no external requests" and works offline |
| 2026-11-08 | Visual system: teal brand, cards 16px / controls 10px / chips full radius, one soft header glow, level glyphs (circle / triangle / square) + text | Calm, not template-looking; level never conveyed by color alone |
| 2026-11-08 | Theme toggle (auto / claro / oscuro) added early, stored in localStorage (`saludair-theme`) with a pre-paint script in `index.html` | Per-device UI preference, not app data |
| 2026-11-08 | Own LTTB decimation (`core/decimate.ts`) instead of Chart.js Decimation; linear time axis (no date adapter) | Plugin can't guarantee null gaps survive; fewer dependencies |
| 2026-11-08 | Alerts use the 5-min mean once it is "estimado" (≥ 1 min valid data), not only when complete | Alerts become available ~3 min after warm-up; persistence (2 min) still prevents single-spike alerts |
| 2026-11-08 | Live means use raw pm25; correction factor applies only to session stats/charts/exports when "Corregido" is selected | Spec §8.1 defines Live means on raw values; §6 corrections at read time |
| 2026-11-08 | Reference fit is device = m·reference + b (EPA convention); correction offered as its inverse (raw − b)/m, saved but left disabled | Standard sensor-evaluation practice; spec says correction off by default |
| 2026-11-08 | Missing seq during a BLE gap counts as packet loss; disconnects counted separately | Spec §5 defines loss as missing seq within a boot segment |
| 2026-11-08 | Settings stored as a single Dexie row (`settings` table, id `current`) merged over defaults | Adding new settings later doesn't need a migration |
| 2026-11-10 | Firmware emulates PMS5003 readings behind `HAS_PMS5003` until the sensor is wired | Lets the team test real BLE/USB + the dashboard end-to-end before hardware is ready, with no behavior change once the real sensor is swapped in |
| 2026-11-10 | Firmware uses `NimBLE-Arduino @ ^2.5.2`, not 1.x | 2.x's `NimBLEConnInfo&`-based callbacks are the current API; 1.x (`ble_gap_conn_desc*`) is legacy and was about to be deprecated in the library itself |
| 2026-11-10 | Stayed on PlatformIO's official registry instead of a faster third-party mirror when the download was slow | Mirror is a third-party source (auto-mode flagged the edit as untrusted); user chose to keep the official source and just retry on a better network |
| 2026-11-10 | Firmware enables BLE scan-response advertising (`enableScanResponse(true)`) | A 128-bit custom service UUID alone almost fills the 31-byte legacy advertising packet; the device name (required for the dashboard's `namePrefix` chooser filter) needs its own scan-response packet or `setName()` silently fails |

---

## 15. Open questions

- Final thresholds after NOM-172-SEMARNAT-2023 review and professor approval
- Temp/humidity sensor: yes/no, which one?
- Will the ESP32 measure battery voltage (divider on an ADC pin)?
- Which reference data, and can we co-locate the device with it?
- Is 2 s between packets OK for battery life, or 5 s?
- Which phone(s) will we test on (Android model / Chrome version)?
- ~~Deploy target~~ — decided 2026-11-08: GitHub Pages, repo `LexAngel05/saludair` (public), `BASE_PATH=/saludair/` set by the workflow.
