// One place to ask whether the tab is hidden. A hidden tab's polls skip the
// request (nobody can read the answer) and pick up on the next tick once the
// tab is visible again.
export function isDocumentHidden() {
  return typeof document !== 'undefined' && document.visibilityState === 'hidden';
}
