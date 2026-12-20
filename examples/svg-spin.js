// tuxedo:permissions []
// TuxedoJS - exemple : faire tourner un SVG sur lui-meme.
// Aucune permission necessaire (ui/timers implicites).
//
// Principe : on regenere le SVG avec une rotation autour de son centre
// (transform="rotate(angle cx cy)") puis on met a jour le widget image.

const SCREEN = "svg-spin";
let angle = 0;
let timerId = null;

function svgDataUri(deg) {
  const svg = `<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="180" height="180" viewBox="0 0 180 180">
  <!-- cadran fixe -->
  <circle cx="90" cy="90" r="82" fill="#f8fafc" stroke="#cbd5e1" stroke-width="4"/>
  <circle cx="90" cy="90" r="72" fill="none" stroke="#e2e8f0" stroke-width="2"/>
  <line x1="90" y1="14" x2="90" y2="28" stroke="#64748b" stroke-width="3"/>
  <line x1="90" y1="152" x2="90" y2="166" stroke="#64748b" stroke-width="3"/>
  <line x1="14" y1="90" x2="28" y2="90" stroke="#64748b" stroke-width="3"/>
  <line x1="152" y1="90" x2="166" y2="90" stroke="#64748b" stroke-width="3"/>

  <!-- partie tournante -->
  <g transform="rotate(${deg} 90 90)">
    <polygon points="90,28 100,90 90,104 80,90" fill="#ef4444"/>
    <polygon points="90,152 100,90 90,104 80,90" fill="#334155"/>
    <circle cx="90" cy="90" r="10" fill="#111827"/>
    <circle cx="90" cy="90" r="4" fill="#f8fafc"/>
  </g>
</svg>`;
  return "data:image/svg+xml;utf8," + encodeURIComponent(svg);
}

function render() {
  tux.render({
    v: 1,
    spec: "tuxedo-ui/1",
    id: SCREEN,
    title: "SVG qui tourne",
    layout: { type: "column", gap: "md", density: "normal" },
    widgets: [
      { type: "text", text: "Aiguille SVG en rotation", style: "title" },
      {
        type: "text",
        text: "Le SVG est regenere a chaque tick avec rotate(angle, cx, cy).",
        style: "muted"
      },
      {
        type: "image",
        id: "compass",
        src: svgDataUri(angle),
        width: 180,
        alt: "Aiguille en rotation"
      },
      { type: "text", id: "angleText", text: "Angle : 0 deg", style: "subtitle" },
      { type: "button", id: "toggle", label: "Pause", style: "outline" },
      { type: "button", id: "reset", label: "Remettre a 0", style: "secondary" }
    ],
    on: {
      click: [
        { match: "#toggle", lang: "js", call: "toggle" },
        { match: "#reset", lang: "js", call: "resetAngle" }
      ]
    }
  });
}

function start() {
  if (timerId !== null) return;
  timerId = tux.setInterval(function () {
    angle = (angle + 6) % 360;
    tux.setWidget(SCREEN, "compass", { src: svgDataUri(angle), width: 180, alt: "Aiguille en rotation" });
    tux.setWidget(SCREEN, "angleText", { text: "Angle : " + angle + " deg" });
  }, 60);
}

function toggle() {
  if (timerId !== null) {
    tux.clearInterval(timerId);
    timerId = null;
    tux.setWidget(SCREEN, "toggle", { label: "Reprendre" });
  } else {
    start();
    tux.setWidget(SCREEN, "toggle", { label: "Pause" });
  }
}

function resetAngle() {
  angle = 0;
  tux.setWidget(SCREEN, "compass", { src: svgDataUri(angle), width: 180, alt: "Aiguille en rotation" });
  tux.setWidget(SCREEN, "angleText", { text: "Angle : 0 deg" });
}

render();
start();
