// tuxedo:permissions []
// Démo: chargement d'images depuis des fichiers locaux (PC) et affichage en colonnes

function obj(path_sfx, msg="") {
  return { type: "image", src: "C:/Users/dplal/.config/tuxjs/scripts/icons/SmartTux" + path_sfx, width: 200, alt: `Fichier '${path_sfx}'\n${msg}` };
}

tux.render({
  title: "Affichage vertical\nd'images svg,png,jpg",
  type: "column",
  children: [ obj("HelloVect.svg"), obj("HelloText.svg", "Problème possible avec la balise SVG '<text>' sous FLTK."), obj(".png"), obj(".jpg"), ]
});

console.clear();
