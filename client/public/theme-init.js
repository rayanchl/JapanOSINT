// Apply the stored theme synchronously before first paint to avoid a flash.
// A file, not an inline script, so `script-src 'self'` allows it
// (docs/deploy/reverse-proxy.md).
(function () {
  try {
    var t = localStorage.getItem('osint:theme');
    if (t !== 'light' && t !== 'dark') {
      t = window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches
        ? 'light' : 'dark';
    }
    document.documentElement.setAttribute('data-theme', t);
  } catch (e) {
    document.documentElement.setAttribute('data-theme', 'dark');
  }
})();
