// tuxedo:permissions []
// TuxedoJS (PC) - exemple : champ commun `grow` (mise en page).
// Aucune permission necessaire.
//
// Sens protocole : grow=true permet a l'element d'absorber l'espace restant
// dans une ligne (equivalent conceptuel de flex-grow en CSS).
// Ce n'est PAS un retour a la ligne / pas "seul sur la ligne".
//
// NOTE :
// Le champ `grow` est parse ; le rendu row/flow l'applique desormais sur PC
// (TuxedoJS/TuxedoSSH). Sur Android, le layout est surtout vertical ;
// `grow` est pris en compte pour certains widgets (boutons/champs).

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "grow-demo",
  title: "Demo grow",
  layout: { type: "row", gap: "sm", density: "normal" },
  widgets: [
    { type: "text", text: "Exemple du champ `grow`", style: "title" },
    {
      type: "text",
      text: "Intention : le champ de recherche prend l'espace restant, le bouton garde sa taille.",
      style: "muted"
    },

    // Sur une meme ligne (row) :
    // - "q" a grow:true => absorbe l'espace libre restant
    // - "go" n'a pas grow => garde sa largeur naturelle
    {
      type: "input",
      id: "q",
      label: "Recherche",
      placeholder: "Tapez ici...",
      grow: true
    },
    {
      type: "button",
      id: "go",
      label: "OK",
      style: "primary"
    },

    { type: "divider" },
    { type: "text", id: "result", text: "Resultat : (aucune recherche)", style: "subtitle" }
  ],
  on: {
    click: [
      {
        match: "#go",
        lang: "js",
        code: "var q = (ctx.values && (ctx.values['grow-demo/q'] || ctx.values['q'])) || ''; ctx.setWidget('result', { text: 'Resultat : ' + (q ? q : '(vide)') });"
      }
    ],
    mount: { lang: "js", code: "tux.log('info', 'grow-demo monte');" }
  }
});