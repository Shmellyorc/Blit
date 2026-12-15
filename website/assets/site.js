const one = (q, root = document) => root.querySelector(q);
const all = (q) => [...document.querySelectorAll(q)];

for (const button of all(".copy")) {
  button.hidden = false;
  button.addEventListener("click", async () => {
    const block = one("code", button.closest(".listing"));
    const feedback = one("span", button);
    try {
      await navigator.clipboard.writeText(block.textContent);
      feedback.textContent = "Copied";
    } catch {
      const range = document.createRange();
      range.selectNodeContents(block);
      getSelection().removeAllRanges();
      getSelection().addRange(range);
      feedback.textContent = "Selected";
    }
    setTimeout(() => {
      feedback.textContent = "";
    }, 2000);
  });
}

const menus = all("header details");
document.addEventListener("click", (e) => {
  for (const menu of menus) if (!menu.contains(e.target)) menu.open = false;
});
const narrow = matchMedia("(max-width: 800px)");
function adapt() {
  for (const panel of all(".contents,.onpage")) panel.open = !narrow.matches;
}
adapt();
narrow.addEventListener("change", adapt);
for (const group of all("[data-group]")) {
  const key = "blit:" + group.dataset.group;
  try {
    if (sessionStorage.getItem(key) === "open") group.open = true;
    group.addEventListener("toggle", () =>
      sessionStorage.setItem(key, group.open ? "open" : "closed"),
    );
  } catch {
    /* Navigation works with storage disabled. */
  }
}
const active = one(".contents .selected");
if (active) {
  const nav = active.closest("nav");
  if (active.offsetTop > nav.offsetHeight)
    nav.scrollTop = active.offsetTop - nav.offsetHeight / 2;
}
const jumps = all(".onpage a");
if (jumps.length) {
  const headings = jumps.map((a) => document.getElementById(a.hash.slice(1)));
  let ticking = false;
  function track() {
    ticking = false;
    const current = headings.findLastIndex(
      (h) => h && h.getBoundingClientRect().top < 130,
    );
    jumps.forEach((a, i) => {
      if (i === current) a.setAttribute("aria-current", "location");
      else a.removeAttribute("aria-current");
    });
  }
  addEventListener(
    "scroll",
    () => {
      if (!ticking) requestAnimationFrame(track);
      ticking = true;
    },
    { passive: true },
  );
  track();
}

const dialog = one("dialog");
const input = one("input", dialog);
const results = one(".results");
const statusText = one("[role=status]", dialog);
let index;
async function openSearch(e) {
  e.preventDefault();
  if (!dialog.open) dialog.showModal();
  input.focus();
  if (!index) {
    statusText.textContent = "Loading the local index…";
    try {
      const res = await fetch(
        "/search-" + document.body.dataset.version + ".json",
      );
      if (!res.ok) throw Error();
      index = (await res.json()).map(([name, url, body]) => ({
        name,
        url,
        body,
        key: name.toLowerCase(),
        text: (name + " " + url + " " + body).toLowerCase(),
      }));
    } catch {
      statusText.textContent =
        "Search unavailable. Browse the Docs or Stdlib index.";
      return;
    }
  }
  search();
}
const phrases = {
  "free memory": "free",
  "load a map": "tilemap.load",
  "mode 7": "blit.mode7",
  "array sort": "array.sort",
  "publishing profiles": "publishing profiles",
};
function search() {
  if (!index) return;
  const raw = input.value.trim().toLowerCase();
  const query = phrases[raw] || raw;
  results.replaceChildren();
  if (!query) {
    statusText.textContent = "Try math.clamp, mode 7 or BL5001";
    return;
  }
  const words = query
    .split(/\s+/)
    .filter((t) => !["the", "a", "how", "to", "in"].includes(t));
  const hits = [];
  for (const row of index) {
    if (!words.every((w) => row.text.includes(w))) continue;
    let score =
      row.key === query
        ? 100
        : row.key.endsWith("· " + query)
          ? 95
          : row.key.startsWith(query)
            ? 80
            : row.key.includes(query)
              ? 70
              : row.text.includes(query)
                ? 30
                : 0;
    if (row.url.endsWith("#" + query)) score += 15;
    score += words.filter((w) => row.key.includes(w)).length * 5;
    hits.push({ row, score });
  }
  hits.sort((a, b) => b.score - a.score);
  statusText.textContent = hits.length
    ? "Top matches · Blit " + document.body.dataset.version
    : "No matches. Try a shorter term.";
  for (const { row } of hits.slice(0, 20)) {
    const a = document.createElement("a");
    a.href = row.url;
    a.onclick = () => dialog.close();
    const start = Math.max(0, row.body.toLowerCase().indexOf(words[0]) - 45);
    for (const [tag, label] of [
      ["strong", row.name],
      ["small", row.body.slice(start, start + 155)],
    ]) {
      const el = document.createElement(tag);
      let pos = 0;
      const lower = label.toLowerCase();
      for (let i = 0; i < label.length; i++) {
        const term = words.find((w) => lower.startsWith(w, i));
        if (!term) continue;
        const mark = document.createElement("mark");
        mark.textContent = label.slice(i, i + term.length);
        el.append(label.slice(pos, i), mark);
        pos = i + term.length;
        i = pos - 1;
      }
      el.append(label.slice(pos));
      a.append(el);
    }
    results.append(a);
  }
}
for (const a of all('.find,a[href="/search/"]'))
  a.addEventListener("click", openSearch);
input.addEventListener("input", search);
document.addEventListener("keydown", (e) => {
  if (!dialog.open) {
    if (e.key === "/" && !e.ctrlKey && !e.metaKey) openSearch(e);
    if (e.key === "Escape")
      for (const menu of menus)
        if (menu.open) {
          menu.open = false;
          one("summary", menu).focus();
        }
    return;
  }
  const current = document.activeElement;
  if (e.key === "Enter" && current === input)
    results.firstElementChild?.click();
  if (e.key === "ArrowDown" || e.key === "ArrowUp") {
    e.preventDefault();
    const next =
      e.key === "ArrowDown"
        ? current === input
          ? results.firstElementChild
          : current.nextElementSibling
        : current.previousElementSibling;
    if (next?.matches("a")) next.focus();
    else input.focus();
  }
});
if (location.pathname === "/search/") openSearch({ preventDefault() {} });

// Leave every platform available, even when client hints are missing or blocked.
async function recommendDownload() {
  const home = one("[data-download]");
  if (!home && !one(".platforms")) return;
  const hints = navigator.userAgentData;
  if (hints?.mobile || /Android|iPhone|iPad|iPod|CrOS|Mobile/i.test(navigator.userAgent)) return;
  const platform = hints?.platform || navigator.platform;
  if (/Mac/i.test(platform) && navigator.maxTouchPoints > 1) return;
  const os = /^Win/i.test(platform) ? "windows" :
    /^Linux/i.test(platform) ? "linux" : /^Mac/i.test(platform) ? "macos" : null;
  if (!os) return;
  const card = one("#" + os + ".platform");
  const files = home ? JSON.parse(home.dataset.download)[os] :
    Object.fromEntries(all("#" + os + " [data-cpu]").map((a) => [a.dataset.cpu, a.href]));
  if (!files || !Object.keys(files).length) return;
  const label = { windows: "Windows", linux: "Linux", macos: "macOS" }[os];
  card?.classList.add("recommended");
  let cpu;
  if (files.universal) {
    cpu = "universal";
  } else if (hints?.getHighEntropyValues) {
    try {
      const { architecture, bitness } = await hints.getHighEntropyValues(["architecture", "bitness"]);
      if (bitness === "64") {
        if (architecture === "x86") cpu = "x64";
        if (architecture === "arm") cpu = "arm64";
      }
    } catch {
      // The visitor can choose the architecture on Downloads.
    }
  }
  const match = cpu && files[cpu];
  const title = match ? label + " " + { x64: "x64", arm64: "ARM64", universal: "Universal" }[cpu] : label;
  if (home) {
    home.href = match || "/downloads/#" + os;
    one("span", home).textContent = match ? title : "Get " + label;
    home.setAttribute("aria-label", (match ? "Download Blit for " : "Choose an SDK for ") + title);
    home.title = home.getAttribute("aria-label");
  } else {
    const recommendation = document.createElement("p");
    recommendation.className = "recommendation";
    recommendation.textContent = match ? "Recommended · " + { x64: "x64", arm64: "ARM64", universal: "Universal" }[cpu] : "Choose your architecture";
    card.prepend(recommendation);
    if (match) one('[data-cpu="' + cpu + '"]', card).classList.add("recommended");
  }
}
recommendDownload();
