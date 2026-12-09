# Client fix after merging main
Fixed (set-state-in-effect -> reset-during-render with previous prop in state, or answer stored with the key it answers; apostrophes escaped; unused import/directive removed):
- AlertInboxPage DeliveriesPanel (useEffect import + keyed answer), CollectorTtlsTab (row draft, rows), ReportTemplateTab (draft), StationMergesTab (rows/page), SourcePicker (draft from value; suggestions keyed by query), ErrorBoundary (unused disable).
- SourceDetailPage: a 200 with no registry block crashed (reading 'name'), found by the smoke; now shows an error notice.
- New test file client/src/components/__tests__/mergeFixes.test.jsx (SourcePicker, DeliveriesPanel); the three console tabs already had tests in adminWriters.test.jsx.
Auth: refresh key osint:auth:refresh is only read and deleted (legacy migration); no write of a refresh token to local/sessionStorage; auth/__tests__ cover the cookie exchange (auth.test.js) and not_a_member (tenantRejected.test.js).
Results: eslint 0 errors 0 warnings, vitest 38 files / 267 tests, vite build ok, Playwright 25 routes x (503, empty-200): no loops, no TypeErrors (admin tabs clicked).
No eslint-disable added; one removed.
