// tuxedo:permissions []
// Démo: chargement d'images depuis des fichiers locaux (PC).
// Placez ce script dans examples/ et lancez-le depuis le dossier .5-TuxedoJS-for-PC
// pour que les chemins relatifs "examples/assets/..." fonctionnent.

//const base = "assets/";
const base = "C:/Users/dplal/.config/tuxjs/scripts/icons/";
const file1="SmartTuxHelloVect.svg";
const file2="SmartTuxHelloText.svg";
const file3="SmartTux.png";
const file4="SmartTux.jpg";

tux.render({
  v: 1,
  id: "image-files-demo",
  title: "Images chargées depuis fichiers (.svg/.png/.jpg)",
  layout: { type: "column", gap: "md" },
  widgets: [
    { type: "image", id: "svg", src: base + file1, width: 220, height: 90, alt: `Fichier SVG\n${file1}` },

    { type: "image", id: "svgText", src: base + file2, width: 220, height: 90, alt: `Fichier SVG\n${file1}\n(Problème possible avec <text> sous FLTK.)` },

    { type: "image", id: "png", src: base + file3, width: 220, height: 90, alt: `Fichier PNG\n${file3}` },

    { type: "image", id: "jpg", src: base + file4, width: 220, height: 90, alt: `Fichier JPEG\n${file4}` }
  ]
});
