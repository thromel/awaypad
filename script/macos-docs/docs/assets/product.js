// Keep published links to headings on the old guide working.
function navigate() {
  const id = location.hash.slice(1) || 'overview';
  if (/^[a-z0-9-]+$/.test(id) && !document.getElementById(id)) {
    location.replace('macos-native.html#' + id);
    return;
  }
  for (const link of document.querySelectorAll('nav a[href^="#"]')) {
    if (link.hash === '#' + id) link.setAttribute('aria-current', 'location');
    else link.removeAttribute('aria-current');
  }
}
navigate();
window.addEventListener('hashchange', navigate);
