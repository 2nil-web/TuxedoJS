// tuxedo:permissions []
// TuxedoJS (PC) - exemple : champ commun `class` + selecteurs de handlers.
// Aucune permission necessaire.
//
// `class` est une liste de jetons separes par des espaces (comme en HTML),
// mais ce n'est PAS du CSS : les jetons inconnus sont ignores visuellement.
// Utilite concrete : cibler des widgets dans les handlers via `match: ".token"`.
//
// Selecteurs `match` supportes :
//   "*"        -> n'importe quelle cible
//   "#id"      -> widget avec cet id
//   ".token"   -> widget dont `class` contient ce token
//   "button"   -> widget de ce type

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "class-demo",
  title: "Demo class / selecteurs",
  layout: { type: "flow", gap: "md", density: "normal" },
  widgets: [
    { type: "text", text: "Exemple du champ `class`", style: "title" },
    {
      type: "text",
      text: "Les boutons partagent des classes. Les handlers utilisent .action, .danger et #save.",
      style: "muted"
    },
    { type: "text", id: "status", text: "Statut : pret", style: "subtitle" },

    { type: "button", id: "save",   label: "Enregistrer", class: "action primary" },
    { type: "button", id: "export", label: "Exporter",    class: "action" },
    { type: "button", id: "delete", label: "Supprimer",   class: "action danger" }
  ],
  on: {
    click: [
      {
        // Cible uniquement les widgets ayant le token "danger" dans class.
        match: ".danger",
        lang: "js",
        code: "ctx.setWidget('status', { text: 'Statut : action dangereuse (' + event.widget + ')', style: 'warning' });"
      },
      {
        // Cible tous les widgets ayant le token "action".
        match: ".action",
        lang: "js",
        code: "tux.log('info', 'handler .action declenche par ' + event.widget);"
      },
      {
        // Cible un id precis.
        match: "#save",
        lang: "js",
        code: "ctx.setWidget('status', { text: 'Statut : sauvegarde demandee', style: 'success' });"
      },
      {
        // Cible par type de widget (ici tout bouton).
        match: "button",
        lang: "js",
        code: "tux.log('debug', 'handler type=button pour ' + event.widget);"
      }
    ],
    mount: { lang: "js", code: "tux.log('info', 'class-demo monte');" }
  }
});