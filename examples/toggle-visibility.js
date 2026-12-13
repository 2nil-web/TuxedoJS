// TuxedoJS - Exemple : basculer la visibilité d'un bouton.
// Aucune permission nécessaire.
// Ce fichier est identique dans les dépôts Android et PC.

let visible = true;

function render() {
  const widgets = [
    {
      type: "text",
      text: "Cliquez sur le bouton ci-dessous pour afficher ou masquer l'autre bouton.",
      style: "muted"
    },
    {
      type: "button",
      id: "toggle",
      label: "Bascule sa visibilité",
      style: "primary"
    }
  ];

  if (visible) {
    widgets.push({
      type: "button",
      id: "target",
      label: "Ma visibilité",
      style: "outline"
    });
  }

  widgets.push({
    type: "text",
    id: "status",
    text: "État : " + (visible ? "visible" : "invisible"),
    style: "subtitle"
  });

  tux.render({
    v: 1,
    spec: "tuxedo-ui/1",
    id: "toggle-visibility",
    title: "Bascule de visibilité",
    layout: { type: "column", gap: "sm", density: "normal" },
    state: { visible: visible },
    widgets: widgets,
    on: {
      click: [
        { match: "#toggle", lang: "js", call: "toggleVisibility" }
      ]
    }
  });
}

function toggleVisibility() {
  visible = !visible;
  render();
}

render();
