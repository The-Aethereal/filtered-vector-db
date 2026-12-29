// The page. No framework and no build step. Everything a visitor owns stays in localStorage.
const $ = (id) => document.getElementById(id);
const EXAMPLES = ["teaching robots to pick up objects", "predicting floods and storms", "music written by computers",
  "how diseases spread through a city", "finding security holes in software", "why traffic jams happen"];
const MONTHS = ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"];
const WAYS = {
  pre: ["Check every match", "measure all papers that pass the filter"],
  post: ["Search, then filter", "ignore the filter, then drop what fails it"],
  strict: ["Step only on matches", "follow links only to papers that pass"],
  permissive: ["Step on everything, keep matches", "walk through any paper, keep those that pass"],
};
const number = (n) => n.toLocaleString("en");
const time = (ms) => (ms < 1 ? ms.toFixed(2) : ms < 10 ? ms.toFixed(1) : Math.round(ms)) + " ms";

/** el("p", {class: "x"}, "text", child): text is always inserted as text, never as HTML. */
function el(tag, props = {}, ...children) {
  const node = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (k.startsWith("on")) node.addEventListener(k.slice(2), v);
    else if (v !== null && v !== undefined && v !== false) node.setAttribute(k, v === true ? "" : v);
  }
  node.append(...children.filter((c) => c !== null && c !== undefined));
  return node;
}

// ---- what this browser remembers ----
const KEY = "paper-search-1";
const today = (d = new Date()) => `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, "0")}-${String(d.getDate()).padStart(2, "0")}`;
const fresh = () => ({ saved: [], follows: [], steps: {}, first: null, last: null, hidden: false });
let mine = fresh();
try {
  const old = JSON.parse(localStorage.getItem(KEY)) ?? {};
  const list = (x) => (Array.isArray(x) ? x : []);
  const date = (x) => (/^\d{4}-\d\d-\d\d$/.test(x) ? x : null);
  mine = {  // take only what has the right form: older versions or other software may have written it
    saved: list(old.saved).filter((p) => p && typeof p.arxiv_id === "string" && typeof p.title === "string" && typeof p.abstract === "string"),
    follows: list(old.follows).filter((t) => t && typeof t.text === "string" && t.text).slice(0, 5),
    steps: Object.fromEntries(Object.entries(old.steps ?? {}).filter(([, d]) => date(d))),
    first: date(old.first), last: date(old.last), hidden: old.hidden === true,
  };
} catch { /* private mode or damaged data: start fresh */ }
function keep() {
  try { localStorage.setItem(KEY, JSON.stringify(mine)); } catch { /* still works until the page is closed */ }
}

// ---- talking to the server ----
class Problem extends Error {}
async function api(path, body, signal) {
  // On a bad connection an answer can stop halfway. Asking again is safe because the site only reads; a visit would count twice.
  const waits = path === "visit" ? [20] : [6, 15];
  for (const [i, seconds] of waits.entries()) {
    const timeout = AbortSignal.timeout(seconds * 1000);
    let response, data;
    try {
      response = await fetch("api/" + path, {
        method: body ? "POST" : "GET", headers: body ? { "Content-Type": "application/json" } : {},
        body: body && JSON.stringify(body), signal: signal ? AbortSignal.any([signal, timeout]) : timeout,
      });
      data = await response.json().catch((e) => { if (e instanceof SyntaxError) return null; throw e; });
    } catch (e) {
      if (signal?.aborted) throw e;
      if (i + 1 < waits.length && navigator.onLine !== false) continue;
      throw new Problem(navigator.onLine === false ? "You seem to be offline. Check your connection and try again."
        : "The server did not answer. Please try again in a moment.");
    }
    if (!response.ok || !data) throw new Problem(data?.error?.message ?? "Something went wrong. Please try again.");
    return data;
  }
}

// ---- one paper ----
const address = (p) => "https://arxiv.org/abs/" + encodeURI(p.arxiv_id);
function card(p, { match = false, because = null } = {}) {
  const summary = el("p", { class: "summary short", id: "s" + p.id }, p.abstract);
  const more = el("button", { type: "button", "aria-expanded": "false", "aria-controls": summary.id, onclick() {
    const short = summary.classList.toggle("short");
    more.setAttribute("aria-expanded", String(!short)); more.textContent = short ? "Read summary" : "Show less";
  } }, "Read summary");
  const save = el("button", { type: "button", "data-save": p.arxiv_id, onclick: () => toggleSaved(p) });
  paintSave(save);
  let strength = null;
  if (match) {
    const fill = el("b");
    fill.style.width = Math.max(4, Math.min(100, p.similarity * 100)) + "%";
    strength = el("span", { class: "match" }, el("i", { "aria-hidden": "true" }, fill), `${Math.round(Math.max(0, p.similarity) * 100)} % match`);
  }
  const exact = match && p.exact ? el("span", { class: "exact" }, "contains your words") : null;
  return el("li", { class: "paper" },
    el("h3", {}, el("a", { href: address(p), rel: "noopener" }, p.title)),
    el("p", { class: "meta" }, strength, exact, el("span", {}, p.topic), el("span", {}, `${MONTHS[p.month - 1] ?? ""} ${p.year}`.trim()),
      because && el("span", {}, "from “" + because + "”")),
    summary,
    el("div", { class: "actions" }, save, more,
      el("button", { type: "button", onclick: () => go({ like: p.arxiv_id, title: p.title }) }, "More like this")));
}
const isSaved = (id) => mine.saved.some((s) => s.arxiv_id === id);
function paintSave(b) {
  const on = isSaved(b.dataset.save);
  b.setAttribute("aria-pressed", String(on)); b.textContent = on ? "Saved" : "Save";
}
function toggleSaved(p) {
  if (isSaved(p.arxiv_id)) mine.saved = mine.saved.filter((s) => s.arxiv_id !== p.arxiv_id);
  else {
    const { id, arxiv_id, title, abstract, topic, category, year, month } = p;
    mine.saved.unshift({ id, arxiv_id, title, abstract, topic, category, year, month });
    done("save");
  }
  keep(); document.querySelectorAll("[data-save]").forEach(paintSave); showSaved();
}

// ---- searching ----
let info = null, now = null, running = null;
const filters = (q) => ({ ...(q.topic ? { categories: [q.topic] } : {}), ...(q.from ? { year_from: +q.from } : {}), ...(q.to ? { year_to: +q.to } : {}) });
const question = (q) => (q.like !== undefined ? { like: q.number } : { text: q.text });
const topicName = (code) => info?.categories.find((c) => c.code === code)?.name ?? code;

function describe(q) {
  const about = q.like !== undefined ? `Papers like “${q.title ?? "this one"}”` : `“${q.text}”`;
  const where = [q.topic && topicName(q.topic), q.from && q.to ? `${q.from} to ${q.to}` : q.from ? `since ${q.from}` : q.to ? `up to ${q.to}` : ""].filter(Boolean);
  return where.length ? `${about} in ${where.join(", ")}` : about;
}
/** Runs a search and puts it in the address bar, after the #, which browsers do not send to servers. */
function go(q) {
  const full = { topic: $("topic").value, from: $("from").value, to: $("to").value, ...q };
  const p = new URLSearchParams();
  for (const k of ["text", "like", "topic", "from", "to"]) if (full[k] !== undefined && full[k] !== "") p.set(k === "text" ? "q" : k, full[k]);
  if (location.hash.slice(1) !== p.toString()) history.pushState({ title: q.title }, "", "#" + p);
  run(full);
}
function fromAddress() {
  const p = new URLSearchParams(location.hash.slice(1));
  if (!p.has("q") && !p.has("like")) return null;
  const known = (id, v) => ([...$(id).options].some((o) => o.value === v) ? v : "");  // ignore what the menus do not have
  const q = { topic: known("topic", p.get("topic")), from: known("from", p.get("from")), to: known("to", p.get("to")) };
  if (p.has("like")) q.like = p.get("like"); else q.text = p.get("q").slice(0, 300);
  if (!q.like && !q.text?.trim()) return null;
  if (history.state?.title) q.title = history.state.title;
  return q;
}
async function run(q) {
  running?.abort();
  const mineNow = running = new AbortController();
  now = q;
  $("text").value = q.text ?? "";
  for (const k of ["topic", "from", "to"]) { $(k).value = q[k] ?? ""; $(k).classList.toggle("on", Boolean($(k).value)); }
  const title = $("found-title");
  title.textContent = describe(q); $("found").hidden = false;
  $("why").hidden = $("compare").hidden = $("follow").hidden = true;
  $("status").textContent = "Searching…";
  $("results").replaceChildren(...Array.from({ length: 3 }, () => el("li", { class: "paper ghost", "aria-hidden": "true" }, el("h3"), el("p"))));
  title.focus({ preventScroll: true });
  $("found").scrollIntoView({ block: "start" });
  try {
    if (q.like !== undefined) {  // links hold the arXiv id: our own numbers change with the collection
      const p = await api("find/" + encodeURI(q.like), null, mineNow.signal);
      q.number = p.id; q.title = p.title;
      if (running === mineNow) title.textContent = describe(q);
    }
    const r = await api("search", { ...question(q), ...filters(q) }, mineNow.signal);
    if (running !== mineNow) return;
    show(q, r);
    done("search"); if (q.topic || q.from || q.to) done("narrow");
  } catch (e) {
    if (mineNow.signal.aborted) return;
    $("status").textContent = "";
    $("results").replaceChildren(el("li", { class: "problem", role: "alert" }, el("p", {}, e instanceof Problem ? e.message : "Something went wrong. Please try again."),
      el("button", { type: "button", class: "secondary", onclick: () => run(q) }, "Try again")));
    if (!(e instanceof Problem)) console.error(e);
  }
}
function show(q, r) {
  $("results").replaceChildren(...r.results.map((p) => card(p, { match: true })));
  if (!r.results.length) {
    $("status").textContent = "";
    const narrowed = q.topic || q.from || q.to;
    $("results").replaceChildren(el("li", { class: "problem" },
      el("p", {}, narrowed ? "No paper here passes this filter." : "None of these words appear in the papers here. Try other words, or one of the examples."),
      narrowed && el("button", { type: "button", class: "secondary", onclick() { $("topic").value = $("from").value = $("to").value = ""; go(q.like === undefined ? { text: q.text } : { like: q.like, title: q.title }); } }, "Search without the filter")));
    return;
  }
  const best = Math.max(...r.results.map((p) => p.similarity));
  $("status").textContent = `${r.results.length} closest papers.` + (r.how === "words" ? " Matched by words, because the language model is not installed on this server."
    : best < 0.35 ? " None is a strong match: this collection may not cover the subject." : "");
  explain(q, r.stats);
  const f = $("follow");
  f.hidden = q.like !== undefined;
  const on = () => mine.follows.some((t) => t.text === q.text);
  const paint = () => { f.textContent = on() ? "Following" : "Follow this search"; f.setAttribute("aria-pressed", String(on())); };
  f.onclick = () => { on() ? unfollow(q.text) : follow(q.text); paint(); };
  paint();
}
function explain(q, s) {
  const share = s.passing === s.total ? `all ${number(s.total)} papers` : `the ${number(s.passing)} of ${number(s.total)} papers that pass your filter`;
  const way = WAYS[s.strategy];
  const compare = el("button", { type: "button", class: "secondary", onclick: () => compareAll(q, compare) }, "Compare all four ways");
  const filtered = q.topic || q.from || q.to;
  $("why").replaceChildren(el("p", {}, el("b", {}, `Found in ${time(s.ms)}.`), filtered
    ? ` To search ${share}, the planner chose “${way[0]}” and measured ${number(s.distances)}.`
    : ` It walked the map and measured ${number(s.distances)} papers instead of ${share}.`), compare);
  $("why").hidden = false;
}
async function compareAll(q, button) {
  const box = $("compare");
  button.disabled = true; button.textContent = "Comparing…";
  try {
    const r = await api("compare", { ...question(q), ...filters(q) }, running?.signal);
    if (now !== q) return;
    const auto = r.runs.find((x) => x.asked === "auto"), fixed = r.runs.filter((x) => x.asked !== "auto");
    const most = Math.max(...fixed.map((x) => x.ms)), exact = fixed.find((x) => x.asked === "pre");
    const rows = fixed.sort((a, b) => a.ms - b.ms).map((x) => {
      const bar = el("span"); bar.style.width = Math.max(1, (100 * x.ms) / most) + "%";
      const chosen = x.asked === auto.strategy;
      return el("tr", { class: chosen && "chosen" }, el("th", { scope: "row" }, WAYS[x.asked][0] + (chosen ? " (chosen)" : ""), el("small", {}, x.fell_back ? "came up short, so it checked every match" : WAYS[x.asked][1])),
        el("td", { class: "bar", "aria-hidden": "true" }, bar), el("td", { class: "num" }, time(x.ms)), el("td", { class: "num" }, `${number(x.distances)} measured`),
        el("td", { class: "num" }, `${x.found} of ${x.of} right`));
    });
    const gain = exact.ms / auto.ms, extra = fixed.find((x) => x.asked === "post").distances / auto.distances;
    box.replaceChildren(el("h3", {}, "The same question, answered four ways"),
      el("p", {}, auto.strategy === "pre" && extra >= 1.5
        ? `Few papers pass, so the planner checked them all. To search first and filter afterwards takes ${extra >= 10 ? Math.round(extra) : extra.toFixed(1)} times as many measurements.`
        : auto.strategy !== "pre" && gain >= 1.5 ? `The planner's choice was ${gain >= 10 ? Math.round(gain) : gain.toFixed(1)} times as fast as checking every match.`
        : "So few papers pass this filter that checking them all is already fast. Try it with no filter to see a difference."),
      el("table", {}, el("thead", {}, el("tr", {}, ...["Way", "", "Time", "Papers measured", "True top 10 found"].map((h) => el("th", { scope: "col" }, h)))), el("tbody", {}, ...rows)));
    box.hidden = false; button.hidden = true;
  } catch (e) {
    if (now !== q) return;
    box.replaceChildren(el("p", { role: "alert" }, e.message)); box.hidden = false;
    button.disabled = false; button.textContent = "Compare all four ways";
  }
}

// ---- follows, and the daily five ----
function follow(text) {
  mine.follows = [{ text }, ...mine.follows.filter((t) => t.text !== text)].slice(0, 5);
  keep(); done("follow"); showToday();
}
function unfollow(text) { mine.follows = mine.follows.filter((t) => t.text !== text); keep(); showToday(); }
async function showToday() {
  const box = $("today");
  box.hidden = !mine.follows.length;
  if (box.hidden) return;
  $("topics").replaceChildren(...mine.follows.map((t) => el("li", {}, t.text, el("button", { type: "button", "aria-label": "Stop following " + t.text, onclick: () => unfollow(t.text) }, "×"))));
  const tomorrow = new Date(); tomorrow.setDate(tomorrow.getDate() + 1);
  $("today-about").textContent = `Picked from the papers here for what you follow. They change every day: the next five come on ${tomorrow.toLocaleDateString("en", { weekday: "long" })}.`;
  try {
    const r = await api("daily", { date: today(), topics: mine.follows.map((t) => ({ text: t.text })) });
    $("today-list").replaceChildren(...r.papers.map((p) => card(p, { because: p.because })));
  } catch (e) { $("today-list").replaceChildren(el("li", { class: "problem" }, e.message)); }
}

// ---- reading list ----
function showSaved() {
  $("saved").hidden = !mine.saved.length;
  $("saved-title").textContent = `Your reading list (${mine.saved.length})`;
  $("saved-list").replaceChildren(...mine.saved.map((p) => card(p)));
}
function bibliography() {
  const clean = (s) => s.replace(/[{}\\]/g, "").replace(/([&%$#_])/g, "\\$1");
  return mine.saved.map((p) => `@misc{arxiv_${p.arxiv_id.replace(/\W/g, "_")},\n  title = {{${clean(p.title)}}},\n  year = {${p.year}},\n  eprint = {${p.arxiv_id}},\n  archivePrefix = {arXiv},\n  primaryClass = {${p.category}},\n  url = {${address(p)}}\n}\n`).join("\n");
}

// ---- getting started ----
const STEPS = [["search", "Run a search", "Click an example or type an idea."], ["narrow", "Narrow it", "Pick a topic or a year and see the results change."],
  ["save", "Save a paper", "It goes to a reading list in this browser."], ["follow", "Follow a search", "Get five papers a day from it."],
  ["back", "See tomorrow's five", "A different set is waiting each day."]];
function done(step) {
  if (mine.steps[step]) return;
  mine.steps[step] = today(); keep(); showSteps();
}
function showSteps() {
  const n = STEPS.filter(([k]) => mine.steps[k]).length;
  $("start").hidden = mine.hidden;
  $("start-bar").value = n; $("start-count").textContent = n === 5 ? "All done. Thank you for coming back." : `${n} of 5`;
  const next = STEPS.find(([k]) => !mine.steps[k])?.[0];
  $("steps").replaceChildren(...STEPS.map(([k, title, text]) => el("li", { class: mine.steps[k] ? "done" : k === next ? "next" : null },
    el("b", {}, title), mine.steps[k] && el("span", { class: "visually-hidden" }, "Done. "), el("small", {}, text))));
}
/** One anonymous word a day: see "What is recorded about you" on the page. */
function countVisit() {
  const day = today();
  if (mine.last === day) return;
  const yesterday = new Date(); yesterday.setDate(yesterday.getDate() - 1);
  const kind = !mine.first ? "new" : mine.first === today(yesterday) ? "next_day" : "later";
  if (mine.first && mine.follows.length) done("back");
  mine.first ??= day; mine.last = day; keep();
  if (navigator.doNotTrack === "1" || navigator.globalPrivacyControl) return;
  api("visit", { kind }).catch(() => {});
}

// ---- the map ----
async function drawMap() {
  const canvas = $("map"), tip = $("map-tip"), data = await (await fetch("map.json")).json();
  let points = [], near = -1;
  const paint = () => {
    const w = canvas.clientWidth, h = canvas.clientHeight, r = devicePixelRatio || 1, css = getComputedStyle(document.documentElement);
    if (!w) return;
    canvas.width = w * r; canvas.height = h * r;
    const c = canvas.getContext("2d"), colors = data.groups.map((_, i) => css.getPropertyValue("--g" + i).trim());
    c.scale(r, r);
    points = data.papers.map(([, x, y]) => [10 + x * (w - 20), 10 + y * (h - 20)]);
    if (near >= 0) {  // links to the nearest dots, the way the search steps between papers
      const [x, y] = points[near];
      const order = points.map((p, i) => [Math.hypot(p[0] - x, p[1] - y), i]).sort((a, b) => a[0] - b[0]).slice(1, 9);
      c.strokeStyle = css.getPropertyValue("--mark"); c.lineWidth = 1.4;
      for (const [, i] of order) { c.beginPath(); c.moveTo(x, y); c.lineTo(...points[i]); c.stroke(); }
    }
    data.papers.forEach((p, i) => {
      c.globalAlpha = i === near ? 1 : 0.72; c.fillStyle = i === near ? css.getPropertyValue("--mark") : colors[p[3]];
      c.beginPath(); c.arc(...points[i], i === near ? 6 : w < 420 ? 2.1 : 2.7, 0, 7); c.fill();
    });
  };
  const nearest = (e) => {
    const b = canvas.getBoundingClientRect(), x = e.clientX - b.left, y = e.clientY - b.top;
    let best = -1, d = 22;
    points.forEach((p, i) => { const q = Math.hypot(p[0] - x, p[1] - y); if (q < d) { d = q; best = i; } });
    return best;
  };
  const point = (i) => {
    if (i === near) return;
    near = i; paint(); tip.hidden = i < 0;
    if (i < 0) return;
    tip.textContent = data.papers[i][4];
    const [x, y] = points[i];
    tip.style.left = Math.min(Math.max(0, x - 60), Math.max(0, canvas.clientWidth - tip.offsetWidth)) + "px";
    tip.style.top = (y > canvas.clientHeight / 2 ? y - tip.offsetHeight - 14 : y + 14) + "px";
  };
  canvas.addEventListener("pointermove", (e) => e.pointerType === "mouse" && point(nearest(e)));
  canvas.addEventListener("pointerleave", () => point(-1));
  canvas.addEventListener("click", (e) => {
    const i = nearest(e);
    if (i < 0) return;
    point(i);
    const [arxiv, , , , title] = data.papers[i];
    go({ like: arxiv, title });
  });
  $("map-key").replaceChildren(...data.groups.map((g, i) => { const dot = el("i"); dot.style.background = `var(--g${i})`; return el("span", {}, dot, g); }));
  new ResizeObserver(paint).observe(canvas);
  matchMedia("(prefers-color-scheme: dark)").addEventListener("change", paint);
}

// ---- start ----
$("form").addEventListener("submit", (e) => {
  e.preventDefault();
  const text = $("text").value.trim();
  if (text) go({ text }); else if (now?.like !== undefined) go({ like: now.like, title: now.title }); else $("text").focus();
});
for (const id of ["topic", "from", "to"]) $(id).addEventListener("change", () => {
  if (id !== "topic" && $("from").value && $("to").value && +$("from").value > +$("to").value) $(id === "from" ? "to" : "from").value = $(id).value;
  $(id).classList.toggle("on", Boolean($(id).value));
  const text = $("text").value.trim();
  if (text) go({ text }); else if (now?.like !== undefined) go({ like: now.like, title: now.title });
});
$("examples").replaceChildren(...EXAMPLES.map((text) => el("li", {}, el("button", { type: "button", onclick: () => go({ text }) }, text))));
$("start-hide").addEventListener("click", () => { mine.hidden = true; keep(); showSteps(); });
$("forget").addEventListener("click", (e) => {
  try { localStorage.removeItem(KEY); } catch { /* nothing stored */ }
  mine = { ...fresh(), first: today(), last: today() };  // not counted as a new visitor again on this page
  e.target.replaceWith("Deleted.");
  showSteps(); showSaved(); showToday(); document.querySelectorAll("[data-save]").forEach(paintSave);
});
$("export").addEventListener("click", () => {
  const url = URL.createObjectURL(new Blob([bibliography()], { type: "application/x-bibtex" }));
  el("a", { href: url, download: "reading-list.bib" }).click();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
});
addEventListener("popstate", () => { const q = fromAddress(); if (q) run(q); else openPart(); });
addEventListener("keydown", (e) => {
  if (e.key === "/" && !e.ctrlKey && !e.metaKey && !e.altKey && !/^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement.tagName)) { e.preventDefault(); $("text").focus(); }
});
function openPart() {
  const d = /^#[a-z]+$/.test(location.hash) && document.querySelector("details" + location.hash);
  if (d) { d.open = true; d.scrollIntoView(); }
}
document.querySelectorAll('nav a[href^="#"]').forEach((a) => a.addEventListener("click", () => { $(a.hash.slice(1)).open = true; }));

showSteps(); showSaved(); countVisit(); showToday();
drawMap().catch(() => { document.querySelector(".map").hidden = true; });
try {
  info = await api("info");
  $("count").textContent = number(info.papers);
  document.querySelectorAll(".count").forEach((n) => { n.textContent = number(info.papers); });
  $("years").textContent = `${info.first_year} to ${info.last_year}`;
  $("topic").append(...info.categories.filter((c) => c.papers >= 20).sort((a, b) => a.name.localeCompare(b.name)).map((c) => el("option", { value: c.code }, `${c.name} (${number(c.papers)})`)));
  for (let y = info.last_year; y >= info.first_year; --y) { $("from").append(el("option", { value: y }, "" + y)); $("to").append(el("option", { value: y }, "" + y)); }
} catch { /* the search itself will say what is wrong */ }
const first = fromAddress();
if (first) run(first); else openPart();
