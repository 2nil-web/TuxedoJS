
tux.render({
  id: "scr",
  title: "Progress example",
  widgets: [ { type: "progress", id: "my_progress", value: 0, text: "Progress" } ]
});

var val=0, step=10, lim_max=100, lim_min=0;
async function run_progress() {
  tux.setWidget("scr", "my_progress",  { value: val/100 });
  val += step;
  if (val >= lim_max) step=-step;
  if (val <= lim_min) step=-step;
}

async function main() {
  tux.setInterval(run_progress, 100);
}

