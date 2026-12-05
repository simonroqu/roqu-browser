function report(name, what) { new Image().src = "/result?" + name + "=" + encodeURIComponent(what); }
function wire(name) {
  document.addEventListener("click", e => {
    const b = e.target.closest("button,a"); if (b) report(name, b.dataset.r || b.textContent.trim());
  }, true);
}
