// TuxedoJS - moniteur SSH (exemple).
// Meme script Android/PC. Adaptez host/user/keyId.
// La cle doit etre importee dans TuxedoJS (magasin .config/tuxjs/keys) ; seul son id est utilise.

// tuxedo:permissions ["ssh.connect", "ssh.exec", "ssh.shell"]

const HOST = "192.168.1.10";
const USER = "root";
const KEY_ID = "id_ed25519"; // nom du fichier de cle importe dans .config/tuxjs/keys

tux.render({
  v: 1,
  spec: "tuxedo-ui/1",
  id: "monitor",
  title: "Moniteur SSH",
  layout: { type: "column", gap: "sm", density: "compact" },
  state: { connected: false },
  widgets: [
    { type: "text", id: "host", text: "Connexion...", style: "subtitle" },
    { type: "text", id: "out", text: "", style: "code" },
    { type: "progress", id: "progress", label: "Etat", text: "connexion" },
    { type: "button", id: "stop", label: "Arreter", style: "danger" }
  ],
  on: {
    click: { match: "#stop", lang: "js", call: "stop" },
    unmount: { lang: "js", code: "cleanup();" }
  }
});

let ssh = null;
let shell = null;

async function main() {
  try {
    ssh = await tux.ssh.connect({
      host: HOST,
      port: 22,
      user: USER,
      keyId: KEY_ID,
      // password: "...", // mot de passe ou passphrase de cle (optionnel)
      strictHostKeyChecking: "accept-new" // "yes" (strict) | "accept-new"/true tofu | false/"no" ignore
    });
    tux.setWidget("monitor", "host", {
      text: "Connecte a " + ssh.profile.user + "@" + ssh.profile.host
    });
    tux.setWidget("monitor", "progress", { value: 1, text: "connecte" });

    shell = await ssh.shell({ cols: 100, rows: 30 });
    tux.ssh.attach(shell);

    shell.onData(chunk => {
      const old = String(tux.ui.values("monitor").out || "");
      const next = (old + chunk).slice(-8000);
      tux.setWidget("monitor", "out", { text: next });
    });

    shell.on("close", () => {
      tux.setWidget("monitor", "host", { text: "Shell ferme" });
      tux.setWidget("monitor", "progress", { value: 0, text: "ferme" });
    });

    shell.write("while true; do date '+%H:%M:%S'; uptime; sleep 5; done\n");
  } catch (err) {
    tux.setWidget("monitor", "host", {
      text: "Erreur SSH : " + err.name + " - " + err.message
    });
    tux.setWidget("monitor", "progress", { value: 0, text: "erreur" });
    tux.log("error", String(err && err.stack || err));
  }
}

function stop(ctx) {
  cleanup();
  ctx.setWidget("host", { text: "Arrete" });
  ctx.setWidget("progress", { value: 0, text: "arrete" });
  ctx.state.connected = false;
}

function cleanup() {
  try { if (shell) shell.close(); } catch (e) { /* ignore */ }
  try { if (ssh) ssh.close(); } catch (e) { /* ignore */ }
  shell = null;
  ssh = null;
  tux.ssh.detach();
}
