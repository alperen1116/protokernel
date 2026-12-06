/* protokernel site: latest release lookup, screenshot tabs, copy buttons, scroll reveal */
(function () {
  "use strict";
  var REPO = "alperen1116/protokernel";

  // latest release from GitHub (falls back to the static text when offline / rate limited)
  var verEl = document.getElementById("ver");
  if (verEl && window.fetch) {
    fetch("https://api.github.com/repos/" + REPO + "/releases/latest")
      .then(function (r) { return r.ok ? r.json() : Promise.reject(); })
      .then(function (j) { if (j && j.tag_name) verEl.textContent = "Latest release: " + j.tag_name; })
      .catch(function () {});
  }

  // screenshot tabs
  var tabs = document.querySelectorAll(".tabs button"), img = document.getElementById("shot-img"), cap = document.getElementById("shot-cap");
  var shots = {
    desktop: ["img/desktop.png", "The Neutron desktop: menu bar, dock, desktop icons and a terminal running Neutron Shell."],
    software: ["img/software.png", "Software: installs packages from local .npk files - no network needed."],
    files: ["img/files.png", "Files: folders and files shown as icons."]
  };
  function show(k) {
    if (!shots[k] || !img) return;
    img.src = shots[k][0]; cap.textContent = shots[k][1];
    tabs.forEach(function (b) { b.setAttribute("aria-selected", b.dataset.shot === k ? "true" : "false"); });
  }
  tabs.forEach(function (b) { b.addEventListener("click", function () { show(b.dataset.shot); }); });
  show("desktop");

  // copy buttons
  document.querySelectorAll(".copy").forEach(function (b) {
    b.addEventListener("click", function () {
      var text = b.parentNode.querySelector("pre").innerText.replace(/^\$ /gm, "");
      var done = function () { var o = b.textContent; b.textContent = "Copied!"; setTimeout(function () { b.textContent = o; }, 1400); };
      if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(text).then(done, done);
      else { var t = document.createElement("textarea"); t.value = text; document.body.appendChild(t); t.select(); try { document.execCommand("copy"); } catch (e) {} document.body.removeChild(t); done(); }
    });
  });

  // reveal on scroll
  var els = document.querySelectorAll(".reveal");
  if ("IntersectionObserver" in window) {
    var io = new IntersectionObserver(function (es) { es.forEach(function (e) { if (e.isIntersecting) { e.target.classList.add("in"); io.unobserve(e.target); } }); }, { threshold: .12 });
    els.forEach(function (e) { io.observe(e); });
  } else els.forEach(function (e) { e.classList.add("in"); });
})();
