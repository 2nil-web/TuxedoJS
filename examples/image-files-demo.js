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
  title: "Images depuis fichiers (.svg/.png/.jpg)",
  layout: { type: "column", gap: "md" },
  widgets: [
    { type: "text", text: `SVG:${file1})` },
    { type: "image", id: "svg", src: base + "SmartTuxHelloVect.svg", width: 220, height: 90 },

    { type: "text", text: `SVG:${file2})` },
    { type: "text", text: "(Problème possible avec <text> sous FLTK)", style: "muted" },
    { type: "image", id: "svgText", src: base + "SmartTuxHelloText.svg", width: 220, height: 90, alt: "SVG texte (fichier)" },

    { type: "text", text: `PNG:${file3}` },
    { type: "image", id: "png", src: base + "SmartTux.png", width: 220, height: 90, alt: "Logo PNG (fichier)" },

    { type: "text", text: `JPEG:${file4}` },
    { type: "image", id: "jpg", src: base + "SmartTux.jpg", width: 220, height: 90, alt: "Logo JPEG (fichier)" }
  ]
});
