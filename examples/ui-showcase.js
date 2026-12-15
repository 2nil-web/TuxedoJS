// tuxedo:permissions []
// Exemple complet des possibilités d'IHM TuxedoJS.
// Utilise le schéma TuxedoUI v1 supporté par le runtime (text, input, select,
// checkbox, button, table, kv, progress, image/svg via image src data, row/column).

function svgDataUri(svg) {
  return "data:image/svg+xml;utf8," + encodeURIComponent(svg);
}

// SVG portable (sans <text>, mieux supporte par le rendu FLTK/nanosvg sur PC).
const logoSvg = svgDataUri(`<?xml version="1.0" encoding="UTF-8"?><svg width="220" height="90" version="1.1" xmlns="http://www.w3.org/2000/svg"><rect x="2" y="2" width="216" height="86" rx="14" ry="14" fill="#f3f4f6" stroke="#111827" stroke-width="2"/><circle cx="45" cy="45" r="20" fill="#2563eb"/><text x="78" y="52" fill="#0000ff" font-family="sans-serif" font-size="28">TuxedoJS</text></svg>`);


// PNG 1x1 transparent? No: small valid PNG (red dot) encoded as base64 data URI.
const pngLogo = "data:image/png;base64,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";
// Small JPEG sample (base64 data URI)
const jpgLogo = "data:image/jpeg;base64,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";

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "showcase",
  title: "Vitrine IHM TuxedoJS",
  layout: { type: "column", gap: "md", density: "normal" },
  state: { count: 0, progress: 10, last: "aucune action" },
  widgets: [
    { type: "text", text: "Vitrine des composants TuxedoJS", style: "title" },
    { type: "text", id: "status", text: "Prêt.", style: "muted" },

    { type: "divider" },
    { type: "text", text: "Saisie", style: "subtitle" },
    { type: "input", id: "name", label: "Nom", placeholder: "Tapez votre nom", default: "" },
    { type: "input", id: "secret", label: "Secret", placeholder: "Texte masqué", secret: true, default: "" },
    { type: "input", id: "readonly", label: "Lecture seule", default: "Valeur non modifiable" },

    { type: "divider" },
    { type: "text", text: "Choix", style: "subtitle" },
    { type: "checkbox", id: "enabled", label: "Activer l'option", default: true },
    { type: "select", id: "choice", label: "Liste", default: "A",
      options: [
        { label: "Option A", value: "A" },
        { label: "Option B", value: "B" },
        { label: "Option C", value: "C" }
      ]
    },

    { type: "divider" },
    { type: "text", text: "Actions", style: "subtitle" },
    { type: "row", children: [
      { type: "button", id: "helloBtn", label: "Dire bonjour", style: "primary" },
      { type: "button", id: "countBtn", label: "Compter (+1)", style: "secondary" },
      { type: "button", id: "resetBtn", label: "Réinitialiser", style: "outline" },
      { type: "button", id: "dangerBtn", label: "Action dangereuse", style: "danger", confirm: "Confirmer cette action ?" }
    ]},

    { type: "divider" },
    { type: "text", id: "counter", text: "Compteur : 0", style: "subtitle" },
    { type: "progress", id: "progress", label: "Progression", value: 10, max: 100 },

    { type: "divider" },
    { type: "text", text: "Tableau / KV", style: "subtitle" },
    { type: "kv", id: "kv", items: [
      ["Nom", "(vide)"],
      ["Option active", "oui"],
      ["Choix", "A"]
    ]},
    { type: "table", id: "table", columns: ["Champ", "Valeur"], rows: [
      ["Dernière action", "aucune action"],
      ["Plateforme", "pc"],
      ["Heure", ""]
    ]},

    { type: "divider" },
    { type: "text", text: "SVG: ", style: "muted" },
    { type: "image", id: "logoSvg", src: logoSvg, width: 256, height:256 },
    { type: "text", text: "PNG: ", style: "muted" },
    { type: "image", id: "logoPng", src: pngLogo, width: 256, height: 256 },
    { type: "text", text: "JPEG: ", style: "muted" },
    { type: "image", id: "logoJpg", src: jpgLogo, width: 256, height: 256 }
  ],
  on: {
    click: [
      { match: "#helloBtn", lang: "js", call: "onHello" },
      { match: "#countBtn", lang: "js", call: "onCount" },
      { match: "#resetBtn", lang: "js", call: "onReset" },
      { match: "#dangerBtn", lang: "js", call: "onDanger" }
    ],
    input: [
      { match: "#name", lang: "js", call: "onChanged" }
    ],
    change: [
      { match: "#enabled", lang: "js", call: "onChanged" },
      { match: "#choice", lang: "js", call: "onChanged" }
    ],
    mount: { lang: "js", call: "onMount" }
  }
});

function refresh(ctx, message) {
  const v = ctx.values || {};
  const name = v.name || "(vide)";
  const enabled = v.enabled ? "oui" : "non";
  const choice = v.choice || "A";
  const when = new Date().toLocaleTimeString();
  ctx.state.last = message;
  ctx.setWidget("status", { text: message });
  ctx.setWidget("counter", { text: "Compteur : " + (ctx.state.count || 0) });
  ctx.setWidget("progress", { value: ctx.state.progress || 0, max: 100, label: "Progression" });
  ctx.setWidget("kv", { items: [["Nom", name], ["Option active", enabled], ["Choix", choice]] });
  ctx.setWidget("table", {
    columns: ["Champ", "Valeur"],
    rows: [
      ["Dernière action", message],
      ["Nom saisi", name],
      ["Secret saisi", v.secret ? "(renseigné)" : "(vide)"],
      ["Heure", when]
    ]
  });
}

function onMount(ctx) {
  tux.log("info", "Vitrine IHM chargée");
  refresh(ctx, "Interface chargée.");
}

function onHello(ctx) {
  const name = (ctx.values && ctx.values.name) ? ctx.values.name : "monde";
  tux.log("info", "Bonjour " + name);
  refresh(ctx, "Bonjour " + name + " !");
}

function onCount(ctx) {
  ctx.state.count = (ctx.state.count || 0) + 1;
  ctx.state.progress = Math.min(100, (ctx.state.progress || 0) + 10);
  refresh(ctx, "Clic numéro " + ctx.state.count);
}

function onReset(ctx) {
  ctx.state.count = 0;
  ctx.state.progress = 10;
  refresh(ctx, "Réinitialisé.");
}

function onDanger(ctx) {
  tux.log("warn", "Action dangereuse confirmée");
  refresh(ctx, "Action confirmée.");
}

function onChanged(ctx) {
  refresh(ctx, "Valeurs mises à jour.");
}

function main() {
  tux.log("info", "main() appelée (la vitrine est déjà affichée).");
}
