// TuxedoJS - Exemple : mise à jour périodique d'un libellé et d'un bouton.
// Aucune permission nécessaire.
// Ce fichier est identique dans les dépôts Android et PC.

let n = 1;

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "ticker",
  title: "Mise à jour périodique",
  layout: { type: "column", gap: "sm", density: "normal" },
  state: { n: 1 },
  widgets: [
    { type: "text", id: "label", text: "Libellé n°1", style: "title" },
    { type: "button", id: "btn", label: "Bouton n°1", style: "primary" }
  ]
});

tux.setInterval(function () {
  n++;
  tux.setWidget("ticker", "label", { text: "Libellé n°" + n });
  tux.setWidget("ticker", "btn", { label: "Bouton n°" + n });
}, 2000);
