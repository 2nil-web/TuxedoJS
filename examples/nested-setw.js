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
  // L'id suffit, même imbriqué dans des children.
  tux.setWidget("nested-demo", "deep-label", { text: "Après (mis à jour)" });
}
