// TuxedoJS - Exemple : visibilité responsive avec les champs protocole show/hide.
// Aucune permission nécessaire.
// Ce fichier est identique dans les dépôts Android et PC.
//
// Le protocole TuxedoUI n'a pas de propriété booléenne "visible".
// Il utilise :
// - show : point de rupture minimal à partir duquel l'élément est visible
//          ("md" = visible en md et au-dessus)
// - hide : point de rupture maximal jusqu'auquel l'élément est visible
//
// Breakpoints : xs < 480, sm < 768, md < 1024, lg < 1280, xl >= 1280.

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "visibility-demo",
  title: "Visibilité show/hide",
  layout: { type: "column", gap: "sm", density: "normal" },
  widgets: [
    {
      type: "text",
      text: "Redimensionnez la fenêtre pour voir les éléments apparaître/disparaître.",
      style: "muted"
    },
    {
      type: "text",
      id: "always",
      text: "Toujours visible (pas de show/hide).",
      style: "subtitle"
    },
    {
      type: "text",
      id: "only-small",
      text: "Visible seulement sur petit écran (hide: sm).",
      style: "normal",
      hide: "sm"
    },
    {
      type: "text",
      id: "from-md",
      text: "Visible à partir de md (show: md).",
      style: "normal",
      show: "md"
    },
    {
      type: "button",
      id: "mobile-action",
      label: "Action mobile (hide: sm)",
      style: "outline",
      hide: "sm"
    },
    {
      type: "button",
      id: "desktop-action",
      label: "Action bureau (show: md)",
      style: "primary",
      show: "md"
    }
  ]
});
