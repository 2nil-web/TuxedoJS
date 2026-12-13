
//import * as os from 'os';

ico_on='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" fill="none" version="1.1" viewBox="0 0 7.68 7.68" xmlns="http://www.w3.org/2000/svg"><path d="M2.305 4.175h.81v1.884c0 .28.344.41.53.2l1.982-2.252a.303.303 0 0 0-.228-.502h-.81V1.621c0-.28-.343-.41-.53-.2L2.078 3.673a.303.303 0 0 0 .227.502" stroke="#2a2" stroke-linecap="round" stroke-linejoin="round" stroke-miterlimit="10" stroke-width=".698"/><path d="m3.84 7.313a3.473 3.473 0 1 0 0-6.946 3.473 3.473 0 0 0 0 6.946" stroke="#222" stroke-linecap="round" stroke-linejoin="round" stroke-miterlimit="10" stroke-width=".7333"/></svg>';
ico_off='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" version="1.1" viewBox="0 0 5.12 5.12" xmlns="http://www.w3.org/2000/svg"><path d="M1.49.62a.3.3 0 0 0-.126.043A2.394 2.394 0 0 0 .252 3.349 2.394 2.394 0 0 0 2.556 5.12 2.39 2.39 0 0 0 3.763.667a.34.34 0 0 0-.467.122.342.342 0 0 0 .123.467 1.706 1.706 0 1 1-1.714-.003A.34.34 0 0 0 1.49.62" fill="#a80000"/><path d="M2.56 0a.34.34 0 0 0-.341.341v1.707a.342.342 0 0 0 .682 0V.341A.34.34 0 0 0 2.56 0" fill="#a80000"/></svg>';
ico_res='<?xml version="1.0" encoding="UTF-8"?><svg width="256" height="256" version="1.1" viewBox="0 0 5.12 5.12" xmlns="http://www.w3.org/2000/svg"><path d="m.16.341.7.7a2.39 2.39 0 0 0-.455 2.744A2.39 2.39 0 0 0 2.856 5.1 2.39 2.39 0 0 0 3.752.667a.341.341 0 0 0-.344.59c.632.367.959 1.094.813 1.812a1.704 1.704 0 0 1-3.203.415 1.7 1.7 0 0 1 .325-1.96l.524.524V.681a.35.35 0 0 0-.342-.34z" fill="#006d00" stroke-width=".34133"/><path d="M2.573 0a.34.34 0 0 0-.341.341v1.707a.342.342 0 0 0 .682 0V.341A.34.34 0 0 0 2.573 0" fill="#a00000" stroke-width=".34133"/></svg>'

function get_nas_state () {
  return "on";
}

function but_push(but, lab, id, ico="", sty="primary") {
  but.push({ type: "button", style: sty, label: lab, id: id, icon: ico });
}

function render() {
  var msg="Scanning NAS ...";
  const buttons = [];
tux.log("Start in render");
  switch (nas_state) {
    case "on":
      {
        msg="NAS is ON";
        but_push(buttons, "Power off", "POWEROFF", ico_off);
        but_push(buttons, "Restart", "RESTART", ico_res, "secondary");
      }
      break;
    case "off":
      {
        msg="NAS is OFF";
        but_push(buttons, "Power on", "POWERON", ico_on);
      }
      break;
    default:
        but_push(buttons, "Power on", "POWERON", ico_on);
      break;
  }

  tux.render({
    v: 1,
    id: "NAS",
    title: "NAS management",
    mode: "replace",
    widgets: [
      {
        type: "column",
        children: [
          {
            type: "text",
            text: msg
          },
          {
            type: "row",
            children: buttons
          }
        ]
      }
    ],
    on: {
      click: [
        { match: "#POWERON", lang: "js", call: "poweron" },
        { match: "#RESTART", lang: "js", call: "restart" },
        { match: "#POWEROFF", lang: "js", call: "poweroff" }
      ],
      mount: { code: "tux.log('info', 'écran monté');" }
    }
  });
tux.log("End in render");
}

function poweron() {
  tux.log("Powering ON");
}

function poweroff() {
  tux.log("Powering OFF");
}

function restart() {
  tux.log("Restarting");
}


async function main() {
  render();
  /*
  tux.log("Starting main");
  var prec_nas_state="";

  for(;;) {
    var nas_state=get_nas_state();

    if (prec_nas_state != nas_state) {
      tux.log("Start rendering");
      render();
      tux.log("End rendering");
      prec_nas_state=nas_state;
    }

    await os.sleepAsync(2000); // Pause de 2 secondes
    tux.log("Waiting 2 secs");
  }*/
}

