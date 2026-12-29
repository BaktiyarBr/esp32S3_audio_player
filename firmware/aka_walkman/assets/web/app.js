"use strict";
// The pages of the player. Names come from the card and from tags, so they only
// ever go into the page as text, never as markup.

const main = document.getElementById("main");

function el(tag, props, ...children) {
  const node = document.createElement(tag);
  Object.assign(node, props || {});
  node.append(...children.filter((child) => child !== null && child !== undefined));
  return node;
}

function say(text) {
  document.getElementById("message").textContent = text;
}

async function call(url, options) {
  const response = await fetch(url, options);
  const data = await response.json().catch(() => ({}));
  if (!response.ok) {
    throw new Error(data.error || "error " + response.status);
  }
  return data;
}

function post(url, data) {
  return call(url, { method: "POST", body: JSON.stringify(data) });
}

// Asks for the password with a small request, so that the browser has it before
// a large body is sent.
function sign() {
  return post("/api/auth", {});
}

async function run(action, done) {
  try {
    say("Working…");
    await action();
    say(done || "");
  } catch (error) {
    say(error.message);
  }
}

function button(label, onclick) {
  return el("button", { type: "button", onclick }, label);
}

function row(...cells) {
  return el("tr", null, ...cells.map((cell) => el("td", null, cell)));
}

function size(bytes) {
  const units = ["B", "kB", "MB", "GB", "TB"];
  let value = bytes;
  let unit = 0;
  while (value >= 1000 && unit < units.length - 1) {
    value /= 1000;
    unit += 1;
  }
  return value.toFixed(unit ? 1 : 0) + " " + units[unit];
}

function clock(ms) {
  const s = Math.floor(ms / 1000);
  return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
}

function access(mode) {
  const notice = document.getElementById("notice");
  notice.hidden = mode !== "readonly";
  notice.textContent =
    "Read only. To change anything, make a password on the player: Settings, Web password.";
}

// ---- now playing ----

async function dashboard() {
  const table = el("table");
  main.append(el("h1", null, "Now playing"), table);
  const show = async () => {
    try {
      const s = await call("/api/status");
      const p = s.playing;
      const sys = s.system;
      const battery = s.battery.percent < 0 ? "unknown" : s.battery.percent + " %";
      access(s.access);
      table.replaceChildren(
        row("State", p.state),
        row("Title", p.title || "-"),
        row("Artist", p.artist || "-"),
        row("Album", p.album || "-"),
        row("Format", p.format || "-"),
        row("Position", clock(p.position_ms) + " / " + clock(p.duration_ms)),
        row("Battery", battery + ", " + s.battery.state),
        row("Firmware", sys.version),
        row("Up", clock(sys.uptime_s * 1000)),
        row("Card", sys.card ? size(sys.card.free) + " free of " + size(sys.card.total) : "no card"),
        row("Memory", size(sys.heap_internal) + " internal, " + size(sys.heap_psram) + " PSRAM"),
      );
      say("");
    } catch (error) {
      say(error.message);
    }
    setTimeout(show, 3000);
  };
  await show();
}

// ---- settings ----

function field(info, value) {
  if (info.secret) {
    return el("input", { type: "password", autocomplete: "new-password", placeholder: value });
  }
  if (info.type === "bool") {
    return el("input", { type: "checkbox", checked: value !== 0 });
  }
  if (info.type === "int") {
    return el("input", { type: "number", min: info.min, max: info.max, value });
  }
  return el("input", { type: "text", maxLength: info.max, value });
}

function fieldValue(info, input) {
  if (info.type === "bool" && !info.secret) {
    return input.checked ? 1 : 0;
  }
  if (info.type === "int" && !info.secret) {
    return Number(input.value);
  }
  return input.value;
}

async function settings() {
  const [values, infos] = await Promise.all([call("/api/settings"), call("/api/settings/info")]);
  const fields = infos.map((info) => ({ info, input: field(info, values[info.key]) }));
  const table = el("table", null, ...fields.map((f) => row(f.info.key, f.input)));
  const save = () =>
    run(async () => {
      const changed = {};
      for (const { info, input } of fields) {
        const value = fieldValue(info, input);
        if (info.secret ? value !== "" : value !== values[info.key]) {
          changed[info.key] = value;
        }
      }
      await post("/api/settings", changed);
      Object.assign(values, changed);
    }, "Saved");
  main.append(el("h1", null, "Settings"), table, button("Save", save));
  if (values.web_password === "***") {
    // An empty field means "unchanged", so removing it has a button of its own.
    const remove = () =>
      run(async () => {
        await post("/api/settings", { web_password: "" });
        location.reload();
      }, "Web password removed");
    main.append(button("Remove web password", () => confirm("Remove the web password?") && remove()));
  }
}

// ---- equaliser ----

async function equaliser() {
  const eq = await call("/api/eq");
  const send = (change) =>
    run(async () => {
      await post("/api/eq", change);
    });
  const redraw = async () => {
    main.replaceChildren();
    await equaliser();
  };
  const on = el("input", { type: "checkbox", checked: eq.enabled });
  on.onchange = () => send({ enabled: on.checked });
  const preset = el("select", null, ...eq.presets.map((name, i) => el("option", { value: i }, name)));
  preset.value = eq.preset;
  preset.onchange = () => send({ preset: Number(preset.value) }).then(redraw);
  const bands = eq.bands.map((band, i) => {
    const label = el("output", null, band.gain_db.toFixed(1) + " dB");
    const gain = el("input", { type: "range", min: -12, max: 12, step: 0.5, value: band.gain_db });
    gain.oninput = () => (label.textContent = Number(gain.value).toFixed(1) + " dB");
    gain.onchange = () => send({ band: i, gain_db: Number(gain.value) });
    const hz = el("input", { type: "number", min: 20, max: 20000, value: band.hz });
    hz.onchange = () => send({ band: i, hz: Number(hz.value) });
    const q = el("input", { type: "number", min: 0.3, max: 4, step: 0.1, value: band.q });
    q.onchange = () => send({ band: i, q: Number(q.value) });
    return row(hz, gain, label, q);
  });
  main.append(
    el("h1", null, "Equaliser"),
    el("p", null, el("label", null, on, " On")),
    el("p", null, "Preset ", preset),
    el("table", null, row("Hz", "Gain", "", "Q"), ...bands),
  );
}

// ---- files ----

const encodePath = (path) => path.split("/").map(encodeURIComponent).join("/");
const join = (folder, name) => folder.replace(/\/$/, "") + "/" + name;

// Sends one file with its progress; `bar` is a <progress>.
function send(url, file, bar) {
  return new Promise((resolve, reject) => {
    const request = new XMLHttpRequest();
    request.open("PUT", url);
    request.upload.onprogress = (event) => {
      bar.max = event.total;
      bar.value = event.loaded;
    };
    request.onload = () => {
      if (request.status < 300) {
        resolve();
        return;
      }
      let text = "error " + request.status;
      try {
        text = JSON.parse(request.responseText).error || text;
      } catch (error) {
        // not JSON: the status says it
      }
      reject(new Error(text));
    };
    request.onerror = () => reject(new Error("connection lost"));
    request.send(file);
  });
}

async function files() {
  const folder = new URLSearchParams(location.search).get("path") || "/";
  const data = await call("/api/files/list?path=" + encodeURIComponent(folder));
  const reload = async () => {
    main.replaceChildren();
    await files();
  };
  const change = (url, body) =>
    run(async () => {
      await post(url, body);
      await reload();
    });
  const entry = (item) => {
    const path = join(folder, item.name);
    const name = item.dir
      ? el("a", { href: "/files?path=" + encodeURIComponent(path) }, item.name + "/")
      : el("a", { href: "/dav" + encodePath(path), download: item.name }, item.name);
    const rename = button("Rename", () => {
      const to = prompt("New name", item.name);
      if (to && to !== item.name) {
        change("/api/files/rename", { from: path, to: join(folder, to) });
      }
    });
    const remove = button("Delete", () => {
      const what = item.dir ? "the folder and everything in it: " : "";
      if (confirm("Delete " + what + item.name + "?")) {
        change("/api/files/delete", { path });
      }
    });
    const cells = row(name, item.dir ? "" : size(item.size));
    cells.append(el("td", { className: "act" }, rename, remove));
    return cells;
  };
  const sorted = data.entries.sort((a, b) => b.dir - a.dir || a.name.localeCompare(b.name));
  const picker = el("input", { type: "file", multiple: true });
  const bar = el("progress", { value: 0, max: 1 });
  const upload = () =>
    run(async () => {
      await sign();
      for (const file of picker.files) {
        say("Sending " + file.name);
        await send("/api/files/upload" + encodePath(join(folder, file.name)), file, bar);
      }
      await reload();
    }, "Sent");
  const create = button("New folder", () => {
    const name = prompt("Folder name");
    if (name) {
      change("/api/files/mkdir", { path: join(folder, name) });
    }
  });
  const up = folder === "/"
    ? null
    : el("a", { href: "/files?path=" + encodeURIComponent(folder.replace(/\/[^/]*$/, "") || "/") }, "Up");
  main.append(
    el("h1", null, "Files " + data.path),
    el("p", null, size(data.free) + " free of " + size(data.total)),
    el("p", null, picker, button("Upload", upload), create),
    bar,
    el("p", null, up),
    el("table", null, ...sorted.map(entry)),
  );
}

// ---- update ----

async function update() {
  const image = el("input", { type: "file", accept: ".bin" });
  const signature = el("input", { type: "file", accept: ".sig" });
  const bar = el("progress", { value: 0, max: 100 });
  const follow = async () => {
    let state;
    try {
      state = await call("/api/update");
    } catch (error) {
      say("The player is restarting.");
      return;
    }
    bar.max = 100;
    bar.value = state.percent;
    say(state.state === "installing" ? "Installing…" : state.result);
    if (state.state === "installing") {
      setTimeout(follow, 1000);
    }
  };
  const start = async () => {
    if (!image.files.length || !signature.files.length) {
      say("Choose both files.");
      return;
    }
    try {
      await sign();
      say("Sending…");
      await send("/api/update/aka_walkman.bin", image.files[0], bar);
      await send("/api/update/aka_walkman.sig", signature.files[0], bar);
      await post("/api/update", {});
      await follow();
    } catch (error) {
      say(error.message);
    }
  };
  main.append(
    el("h1", null, "Firmware update"),
    el("p", null, "Image (aka_walkman.bin) ", image),
    el("p", null, "Signature (aka_walkman.sig) ", signature),
    el("p", null, "Music stops while the update is installed."),
    button("Install", start),
    bar,
  );
}

const PAGES = { "/": dashboard, "/settings": settings, "/eq": equaliser, "/files": files, "/update": update };

for (const link of document.querySelectorAll("nav a")) {
  if (link.getAttribute("href") === location.pathname) {
    link.setAttribute("aria-current", "page");
  }
}

(PAGES[location.pathname] || dashboard)().catch((error) => say(error.message));
call("/api/status").then((status) => access(status.access)).catch(() => {});
