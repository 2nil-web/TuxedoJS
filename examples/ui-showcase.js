// tuxedo:permissions []
// Exemple complet des possibilités d'IHM TuxedoJS.
// Utilise le schéma TuxedoUI v1 supporté par le runtime (text, input, select,
// checkbox, button, table, kv, progress, image/svg via image src data, row/column).

function svgDataUri(svg) {
  return "data:image/svg+xml;utf8," + encodeURIComponent(svg);
}

//const logoSvg = svgDataUri(' \
const logoSvg = ' \
<svg xmlns="http://www.w3.org/2000/svg" width="220" height="90"> \
<rect x="2" y="2" rx="14" ry="14" width="216" height="86" fill="#f3f4f6" stroke="#111827" stroke-width="2"/> \
<circle cx="45" cy="45" r="20" fill="#2563eb"/> \
<text x="78" y="52" font-size="28" font-family="sans-serif" fill="#111827">TuxedoJS</text> \
</svg> \
';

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
    { type: "text", text: "Image (SVG)", style: "subtitle" },
    { type: "image", id: "logo", alt: "Logo TuxedoJS", src: logoSvg, width: 220, height: 90 }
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
