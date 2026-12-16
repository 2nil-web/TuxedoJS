// tuxedo:permissions ["ssh.connect","ssh.exec","net.wol"]
// Script TuexdoJS permettant de controler si un serveur est allumé ou éteint (inaccessible)
// Propose de l'éteindre, le redémarrer ou l'allumer selon le cas
// Adapte l'allumage selon que l'on se trouve devant (IP publique) ou derrière un proxy WOL (sur un LAN)

const HOST   = "82.64.227.130";        // IP ou hostname du serveur à surveiller (tester avec home.dplalanne.fr)
const PORT   = 22;                     // port SSH à sonder
const USER   = "denis";                 // Utilisateur pouvant faire le shutdown on restart
const KEY_ID = "id_ed25519";           // Clé SSH de connexion à l'utilisateur

const MAC = "00:e0:4c:68:00:22";       // Adresse MAC du serveur à reveiller
const LAN_BROADCAST = "192.168.1.255"; // broadcast du LAN ou se trouve le serveur
const PROXY_HOST = "82.64.227.130";    // IP publique / proxy WoL de la Freebox, identique à HOST
const WOL_PORT = 9;                        // port UDP (9 = standard, parfois 7)
const COUNT = 3;                       // paquets par cible
const GAP_MS = 250;                    // delai entre deux paquets wake on lan

// Icones SVG des boutons
ico_on='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" fill="none" version="1.1" viewBox="0 0 7.68 7.68" xmlns="http://www.w3.org/2000/svg"><path d="M2.305 4.175h.81v1.884c0 .28.344.41.53.2l1.982-2.252a.303.303 0 0 0-.228-.502h-.81V1.621c0-.28-.343-.41-.53-.2L2.078 3.673a.303.303 0 0 0 .227.502" stroke="#2a2" stroke-linecap="round" stroke-linejoin="round" stroke-miterlimit="10" stroke-width=".698"/><path d="m3.84 7.313a3.473 3.473 0 1 0 0-6.946 3.473 3.473 0 0 0 0 6.946" stroke="#222" stroke-linecap="round" stroke-linejoin="round" stroke-miterlimit="10" stroke-width=".7333"/></svg>';
ico_off='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" version="1.1" viewBox="0 0 5.12 5.12" xmlns="http://www.w3.org/2000/svg"><path d="M1.49.62a.3.3 0 0 0-.126.043A2.394 2.394 0 0 0 .252 3.349 2.394 2.394 0 0 0 2.556 5.12 2.39 2.39 0 0 0 3.763.667a.34.34 0 0 0-.467.122.342.342 0 0 0 .123.467 1.706 1.706 0 1 1-1.714-.003A.34.34 0 0 0 1.49.62" fill="#a80000"/><path d="M2.56 0a.34.34 0 0 0-.341.341v1.707a.342.342 0 0 0 .682 0V.341A.34.34 0 0 0 2.56 0" fill="#a80000"/></svg>';
ico_res='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" version="1.1" viewBox="0 0 5.12 5.12" xmlns="http://www.w3.org/2000/svg"><path d="m.16.341.7.7a2.39 2.39 0 0 0-.455 2.744A2.39 2.39 0 0 0 2.856 5.1 2.39 2.39 0 0 0 3.752.667a.341.341 0 0 0-.344.59c.632.367.959 1.094.813 1.812a1.704 1.704 0 0 1-3.203.415 1.7 1.7 0 0 1 .325-1.96l.524.524V.681a.35.35 0 0 0-.342-.34z" fill="#006d00" stroke-width=".34133"/><path d="M2.573 0a.34.34 0 0 0-.341.341v1.707a.342.342 0 0 0 .682 0V.341A.34.34 0 0 0 2.573 0" fill="#a00000" stroke-width=".34133"/></svg>';


var button_on  = { type: "button", id: "POWERON",  label: "Power on",  style: "primary", icon: ico_on };
var button_off = { type: "button", id: "POWEROFF", label: "Power off", style: "primary", icon: ico_off };
var button_res = { type: "button", id: "RESTART",  label: "Restart",   style: "secondary", icon: ico_res };

// Ecran
var screen = {
  v: 1,
  id: "NAS",
  title: "NAS management test",
  layout: { type: "column", gap: "sm", density: "normal" },
  widgets: [
    {
      type: "column",
      children: [
        {
          type: "text",
          id: "MSG",
          text: "Scanning NAS ..."
        },
        {
          type: "row",
          children: []
        }
      ]
    }
  ],
  on: {
    click: [
      { match: "#POWERON",  lang: "js", call: "wol_poweron" },
      { match: "#RESTART",  lang: "js", call: "ssh_restart" },
      { match: "#POWEROFF", lang: "js", call: "ssh_poweroff" }
    ],
  }
};

tux.render(screen);

// --- Detection reseau ---
function ipToInt(ip) {
  var parts = String(ip || "").split(".");
  if (parts.length !== 4) return null;
  var n = 0;
  for (var i = 0; i < 4; i++) {
    var v = parseInt(parts[i], 10);
    if (isNaN(v) || v < 0 || v > 255) return null;
    n = n * 256 + v;
  }
  return n >>> 0;
}

function sameSubnet(address, netmask, other) {
  var a = ipToInt(address);
  var m = ipToInt(netmask);
  var b = ipToInt(other);
  if (a === null || m === null || b === null || m === 0) return false;
  return ((a & m) >>> 0) === ((b & m) >>> 0);
}

function detect() {
  if (!tux.net || typeof tux.net.interfaces !== "function") {
    return {
      mode: "both",
      iface: null,
      reason: "tux.net.interfaces() indisponible dans ce binaire : envoi LAN + proxy."
    };
  }

  var list = [];
  try { list = tux.net.interfaces() || []; } catch (e) {
    return {
      mode: "both",
      iface: null,
      reason: "Lecture des interfaces impossible : envoi LAN + proxy."
    };
  }

  for (var i = 0; i < list.length; i++) {
    var it = list[i] || {};
    if (!it.address || !it.netmask) continue;
    if (sameSubnet(it.address, it.netmask, LAN_BROADCAST)) {
      return {
        mode: "lan",
        iface: it,
        reason: "Interface " + it.address + "/" + it.prefix + " detectee sur le LAN cible : envoi direct (broadcast)."
      };
    }
  }

  if (list.length === 0) {
    return {
      mode: "both",
      iface: null,
      reason: "Aucune interface exploitable : envoi LAN + proxy par securite."
    };
  }

  return {
    mode: "proxy",
    iface: null,
    reason: "Aucune interface locale sur " + LAN_BROADCAST +
            " : le PC est hors du LAN, envoi via la Freebox."
  };
}

function targetsFor(route) {
  if (route.mode === "lan") {
    var host = (route.iface && route.iface.broadcast) ? route.iface.broadcast : LAN_BROADCAST;
    return [{ label: "LAN", host: host }];
  }
  if (route.mode === "proxy") {
    return [{ label: "proxy", host: PROXY_HOST }];
  }
  return [
    { label: "LAN", host: LAN_BROADCAST },
    { label: "proxy", host: PROXY_HOST }
  ];
}

function modeLabel(route) {
  if (route.mode === "lan") return "Derriere la Freebox (LAN detecte)";
  if (route.mode === "proxy") return "Depuis l'exterieur (hors LAN)";
  return "Detection indisponible (LAN + proxy)";
}

function targetsLabel(route) {
  return targetsFor(route).map(function (t) {
    return t.label + " " + t.host + ":" + WOL_PORT;
  }).join(" + ");
}

var ROUTE = detect();

function send_wol() {
  console.log("Powering ON");
  ROUTE = detect();
  console.log(modeLabel(ROUTE));
  console.log("Cible : " + targetsLabel(ROUTE));
  console.log(ROUTE.reason);

  var jobs = [];
  targetsFor(ROUTE).forEach(function (t) {
    for (var i = 0; i < COUNT; i++) jobs.push(t);
  });

  var sent = 0;
  console.log("Envoi en cours...");
  console.log("WOL " + modeLabel(ROUTE) + " -> " + targetsLabel(ROUTE));

  function sendNext() {
    if (sent >= jobs.length) {
      console.log("Termine - " + sent + " paquets envoyes");
      return;
    }

    var target = jobs[sent];
    try {
      var result = tux.net.wakeOnLan(MAC, { host: target.host, port: WOL_PORT });
      sent++;
      console.log("Paquet " + sent + "/" + jobs.length + " -> " + target.label);
      console.log(result.bytes + " octets vers " + result.target + ":" + WOL_PORT + " (MAC " + result.mac + ")");
      console.log("WOL " + MAC + " -> " + target.label + " " + result.target + ":" + WOL_PORT + " (" + result.bytes + " octets)");
    } catch (err) {
      var name = String((err && err.name) || "Error");
      var message = String((err && err.message) || err);
      console.log("Echec");
      console.log(name + " : " + message);
      tux.log("error", name + " : " + message);
      return;
    }

    tux.setTimeout(sendNext, GAP_MS);
  }

  sendNext();
}


async function show_off () {
  screen.widgets[0].children[0].text = "NAS is OFF";
  screen.widgets[0].children[1].children = [ button_on, ];
  tux.render(screen);
}

async function show_on () {
  screen.widgets[0].children[0].text = "NAS is ON";
  screen.widgets[0].children[1].children = [ button_off, button_res ];
  tux.render(screen);
}


async function show_only_msg(msg) {
  console.clear();
//  console.log(JSON.stringify(screen.widgets[0].children[1].children, null, 2));
  console.log(msg);
  screen.widgets[0].children[0].text = msg;
  screen.widgets[0].children[1].children = [];
  tux.render(screen);
}

let powering_off=false;
async function ssh_poweroff() {
  show_only_msg("NAS is POWERING OFF");
  // ssh poweroff
  powering_off=true;
  await ssh_exec("sudo /usr/sbin/poweroff");
  tux.setTimeout(show_off, 2000);
}

let powering_on=false;
async function wol_poweron() {
  show_only_msg("NAS is POWERING ON");
  // sending wake on lan
  powering_on=true;
  await send_wol();
  tux.setTimeout(show_on, 8000);
}

let restarting=false;
async function ssh_restart() {
  show_only_msg("NAS is SHUTTING DOWN before REBOOTING");
  // ssh reboot
  restarting=true;
  await ssh_exec("sudo /usr/sbin/reboot");
  tux.setTimeout(() => { show_only_msg("NAS is NOW REBOOTING"); }, 2000);
  tux.setTimeout(show_on, 8000);
}


function log_error(func, err) {
  const msg = (err && err.name ? err.name + " : " : "") + (err && err.message ? err.message : String(err));
  tux.log("Error "+ func, String(err && err.stack || err));
}

// Return 1 if able to ssh exec cmd else 0
async function ssh_exec(cmd) {
  let conn = null;
  try {
    conn = await tux.ssh.connect({
      host: HOST, port: PORT, user: USER, keyId: KEY_ID, strictHostKeyChecking: "no"
    });

    const r = await conn.exec(cmd);
    const out = ((r.stdout || "") + (r.stderr ? "\n[stderr]\n" + r.stderr : "")).trim();
    if (out) tux.log("Info ssh_exec", out);
    return 1;
  } catch (err) {
    log_error("ssh_exec", err);
    return 0;
  } finally {
    try { if (conn) conn.close(); } catch (_e) {}
  }
}

// Renvoie 1 si le serveur est allumé (accessible) 0 sinon
async function is_server_on() {
  //const t0 = Date.now();
  let conn = null;
  try {
    //console.log("Entrée is_server_on sur try");
    conn = await tux.ssh.connect({
      host: HOST, port: PORT, user: USER, keyId: KEY_ID, strictHostKeyChecking: "no", timeoutMs: 2000
    });
    //const t1 = Date.now(); console.log(`Durée connect: ${(t1 - t0).toFixed(2)} ms`);

    //console.log("Sortie is_server_on sur try");
    conn.close();
    return 1;
  } catch (err) {
    // Si onpase ici c'est que le serveur est éteint ou inaccessible.
    //const t1 = Date.now(); console.log(`Durée connect: ${(t1 - t0).toFixed(2)} ms`);
    //log_error("Sortie is_server_on sur erreur", err);
    return 0;
  } finally {
    //const t1 = Date.now(); console.log(`Durée connect: ${(t1 - t0).toFixed(2)} ms`);
    //console.log("Sortie is_server_on sur finally");
    try { if (conn) conn.close(); } catch (_e) {}
  }
}

let prec_nas_on=-1;
let update_running=false;
async function update_nas_state() {
  if (update_running) return;
  update_running=true;
//  console.log("Entrée dans update_nas_state");

  // On attend plus avant de rescanner le serveur qui s'éteint
  if (powering_off) {
    tux.setTimeout(update_nas_state, 6000);
    powering_off=false;
  } else {
    try {
      const nas_on = await is_server_on();
      //console.log(`Server state is ${nas_on}, previous is ${prec_nas_on}`);

      if (prec_nas_on != nas_on) {
        console.log("Server state changed");
        prec_nas_on=nas_on;

        if (nas_on == 1) {
          show_on();
          restarting=false;
          powering_on=false;
        } else if (powering_on) {
            prec_nas_on=-1;
            show_only_msg("NAS is POWERING ON");
        } else if (restarting) {
            prec_nas_on=-1;
            show_only_msg("NAS is RESTARTING");
        } else {
          show_off();
        }
      }

  //    console.log("Sortie update_nas_state sur try");
    } catch (erreur) {
  //    console.log("Sortie sur update_nas_state catch, erreur lors du traitement :", erreur);
    } finally {
  //    console.log("Sortie sur update_nas_state finally, on planifie le prochain appel");
      update_running=false;
//      console.log("On planifie le prochain appel uniquement une fois le précédent fini");
      tux.setTimeout(update_nas_state, 1000);
    }
  }

  update_running=false;
}

console.clear();
update_nas_state();
