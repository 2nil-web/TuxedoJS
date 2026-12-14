// tuxedo:permissions []
// Exemple complet des possibilités d'IHM TuxedoJS.
// Utilise le schéma TuxedoUI v1 supporté par le runtime (text, input, select,
// checkbox, button, table, kv, progress, image/svg via image src data, row/column).

function svgDataUri(svg) {
  return "data:image/svg+xml;utf8," + encodeURIComponent(svg);
}

// SVG portable (sans <text>, mieux supporte par le rendu FLTK/nanosvg sur PC).
const logoSvg = svgDataUri(`<svg xmlns="http://www.w3.org/2000/svg" width="220" height="90" viewBox="0 0 220 90">
  <rect x="2" y="2" rx="14" ry="14" width="216" height="86" fill="#f3f4f6" stroke="#111827" stroke-width="2"/>
  <circle cx="45" cy="45" r="20" fill="#2563eb"/>
  <path d="M37 45l6 6 12-14" fill="none" stroke="#ffffff" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>
  <rect x="78" y="28" width="112" height="10" rx="3" fill="#111827"/>
  <rect x="78" y="48" width="74" height="8" rx="3" fill="#6b7280"/>
  <rect x="158" y="48" width="32" height="8" rx="3" fill="#2563eb"/>
</svg>`);


// PNG 1x1 transparent? No: small valid PNG (red dot) encoded as base64 data URI.
const pngLogo = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAYAAACqaXHeAAAACXBIWXMAAAsT" +
  "AAALEwEAmpwYAAAAH0lEQVR4nO3BMQEAAADCoPVPbQwfoAAAAAAAAAC+BmZgAAGvS2WfAAAAAElFTkSuQmCC";
// Small JPEG sample (base64 data URI)
const jpgLogo = "data:image/jpeg;base64,/9j/4AAQSkZJRgABAQEAYABgAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQE" +
  "BQoHBwYIDAoMDAsKCwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkFBQkUDQsNFBQU" +
  "FBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wAARCAA8ADwDASIAAhEBAxEB" +
  "/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEG" +
  "E1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZn" +
  "aGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi" +
  "4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcF" +
  "BAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNE" +
  "RUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6" +
  "wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD9k9T+IHhzTdQSxvZpY7hk" +
  "WRfLid1KMwUMHC7ScnoWxwSOhro7bxj4fuLmO2hvVllkYIiLC5LMegA2549q8w+O2kxWnibRNTkj/wBJksmsZG27" +
  "Qfs8skg4GcjdI3OOc1zfhXxrcaHe21vf3s1zYSuqSRTuzOhYgB1bJb5c5wTngZ4HNexhsXy01CpJXW3XTTT1fU+Q" +
  "xuXOpVlVpRdnt01u3r6Loj6Gjv7WWJpUnjZFJVirgkEHBBA6EGpVdGGQykdiDmvk5tZ8eeBE8vT7m+1K1RA/2UXc" +
  "m+OQkkmMsxwSM8g5IOCRzUelfGTxpBv/ALQW01NUYMnlxG3cjsSrE8E9QQR+Vd/16H2lf8Px/wAjh/s+pfR2/D8P" +
  "8z6kor5Atf2hdUjjkS90m1lnw2x4p2iQHHDKSrHjnPGe3HNS2n7SOlvOttqOjXNpIyB2aGRZ0XIGSAQpC+/NejHF" +
  "0pb/AIH/ACPOrYDEQ1t+H+Z9E0V4Lpf7QPg25KtqEN/pyltu9oVmA/4HGTj8QK9P0TxX4f1+2+0aVqVveRbdxEUg" +
  "LKD03KeV/A1rCrTqaRdzhrYTEUFeS07nQUUVoecFFFFABRRRQB//2Q==";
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
    { type: "text", text: "Images (formats)", style: "subtitle" },
    { type: "text", text: "SVG (data URI)", style: "muted" },
    { type: "image", id: "logoSvg", alt: "Logo SVG", src: logoSvg, width: 220, height: 90 },
    { type: "text", text: "PNG (data:image/png;base64,...)", style: "muted" },
    { type: "image", id: "logoPng", alt: "Exemple PNG base64", src: pngLogo, width: 64, height: 64 },
    { type: "text", text: "JPEG (data:image/jpeg;base64,...)", style: "muted" },
    { type: "image", id: "logoJpg", alt: "Exemple JPEG base64", src: jpgLogo, width: 64, height: 64 }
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
