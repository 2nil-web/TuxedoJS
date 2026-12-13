// TuxedoJS - Exemple : setWidget sur un élément imbriqué dans des children.
// Aucune permission nécessaire.
// Ce fichier est identique dans les dépôts Android et PC.

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "nested-demo",
  title: "setWidget imbriqué",
  layout: { type: "column", gap: "sm", density: "normal" },
  widgets: [
    {
      type: "column",
      children: [
        {
          type: "row",
          children: [
            { type: "text", id: "deep-label", text: "Avant", style: "subtitle" },
            { type: "button", id: "go", label: "Changer", style: "primary" }
          ]
        }
      ]
    }
  ],
  on: {
    click: [{ match: "#go", lang: "js", call: "change" }]
  }
});

function change() {
  // L'ID suffit : setWidget retrouve le widget même s'il est dans des children imbriqués.
  tux.setWidget("nested-demo", "deep-label", { text: "Après (mis à jour)" });
}
