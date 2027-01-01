// Strona wokół maszyny: konsola, paczki i mała przeglądarka stron, które podaje program w soos.
"use strict";
const $ = id => document.getElementById(id);
const file = id => Uint8Array.from(atob($(id).textContent), c => c.charCodeAt(0));
const memory = file("memory"), code = new WebAssembly.Module(file("machine.wasm")), key = $("key").textContent.trim();
// Paczka z podpisem to podpis, a za nim zwykła paczka. W domu podpisu nie ma.
const SIGNATURE = 1452;
const signed1 = file("site1"), signed2 = file("site2"), shop1 = file("shop");
const shop2 = (() => {
    const line = new TextEncoder().encode("deploy shop 2 port:443 folder:/data\n"), program = shop1.subarray(shop1.indexOf(10) + 1);
    const all = new Uint8Array(line.length + program.length);
    all.set(line); all.set(program, line.length);
    return all;
})();
const fake = signed2.slice();
fake[fake.length >> 1] ^= 1;

let server = false, machine = null, accepted = [];

// ---------- konsola ----------
let lines = [""], column = 0, escape = "", drawn = true;
function print(text) {
    for (const c of text) {
        const last = lines.length - 1, line = lines[last];
        if (escape) { escape += c; if (/[a-z]/i.test(c)) { if (escape === "\x1b[K") lines[last] = line.slice(0, column); escape = ""; } }
        else if (c === "\x1b") escape = c;
        else if (c === "\r") column = 0;
        else if (c === "\b") column = Math.max(0, column - 1);
        else if (c === "\n") { lines.push(""); column = 0; if (lines.length > 2000) lines.splice(0, 500); said(line); }
        else { lines[last] = line.slice(0, column) + c + line.slice(column + 1); column++; }
    }
    if (drawn) { drawn = false; requestAnimationFrame(draw); }
}
function draw() {
    drawn = true;
    const box = $("text"), follow = box.scrollHeight - box.scrollTop - box.clientHeight < 40, last = lines[lines.length - 1];
    const cursor = document.createElement("b");
    cursor.textContent = last[column] || " ";
    box.replaceChildren([...lines.slice(0, -1), ""].join("\n") + last.slice(0, column), cursor, last.slice(column + 1));
    if (follow) box.scrollTop = box.scrollHeight;
}
// Gotowy wiersz konsoli, także taki, który program wypisał nad wierszem "soos> ". Strona odgaduje z niego, co podpowiedzieć i kiedy program zaczął słuchać.
let asked = "";
function said(line) {
    const question = line.match(/^Zgoda: (approve \S+), odmowa: (reject \S+)/);
    if (question) { asked = question[1].slice(8); keys(); }
    else if (asked && new RegExp(`^(soos> )?(approve|reject) ${asked}$`).test(line)) { asked = ""; keys(); }
    const listens = line.match(/^\S+ \| Sowa: server at http:\/\/localhost:(\d+)/);
    if (listens) { site.port = Number(listens[1]); open("/"); }
}
function keys() {
    const list = server ? [] : [...(asked ? ["approve " + asked, "reject " + asked] : []), "help", "apps", "journal", "undo site", "off"];
    $("keys").hidden = server;
    $("keys").replaceChildren(...list.map((text, i) => {
        const b = document.createElement("button");
        b.textContent = text;
        if (asked && i === 0) b.className = "now";
        b.onclick = () => machine.type(text + "\r");
        return b;
    }));
}
$("screen").onclick = () => { if (!String(getSelection())) $("input").focus({ preventScroll: true }); };
$("input").oninput = e => { machine.type(e.target.value.replace(/\n/g, "\r")); e.target.value = ""; };
$("input").onkeydown = e => {
    if (e.key === "Backspace") { machine.type("\x7f"); e.preventDefault(); }
};

// ---------- praca maszyny ----------
// Maszyna liczy po kilkanaście milisekund, a między porcjami przeglądarka rysuje i słucha człowieka.
const soon = new MessageChannel();
let turn = 0;
soon.port1.onmessage = e => work(e.data);
function work(mine) {
    if (mine !== turn) return;
    let busy;
    try { busy = machine.step(12); }
    catch (e) { print("\r\nMaszyna się zatrzymała: " + e.message + "\r\n"); return; }
    if (machine.off) { print("\r\nSystem jest wyłączony.\r\n"); return; }
    if (busy) soon.port2.postMessage(mine); else setTimeout(work, 10, mine);
}
function start() {
    lines = [""]; column = 0; escape = ""; asked = "";
    site = { port: 80, path: "/" };
    $("view").hidden = true; $("nothing").hidden = false; $("url").value = "";
    keys();
    machine = new Machine({ module: code, memory, key: server ? key : "", text: print });
    machine.mail.push(...accepted);
    turn++;
    soon.port2.postMessage(turn);
}
function mode(isServer) {
    server = isServer; accepted = []; sending = false;
    $("home").setAttribute("aria-pressed", !server); $("server").setAttribute("aria-pressed", server);
    $("title").textContent = server ? "Serwer 10.0.0.2" : "Komputer w domu";
    $("restart").textContent = server ? "Wyłącz i włącz" : "Zacznij od nowa";
    $("sendTitle").textContent = server ? "Wyślij nową wersję" : "Skrzynka na paczki";
    $("sendText").textContent = server
        ? "Serwer nie ma logowania, a jego klawiatura nie działa. Zmienia go tylko paczka z podpisem właściciela."
        : "Włóż program. soos pokaże, jakich praw chce, i poczeka na twoją zgodę w konsoli.";
    $("nothing").textContent = server ? "Serwer działa, ale nie ma jeszcze strony. Wyślij wersję 1." : "Tu otworzy się strona z programu. Włóż stronę WWW i wpisz approve site.";
    $("answer").hidden = true;
    packages(); start();
}

// ---------- paczki ----------
let sending = false;
function packages() {
    const list = server
        ? [["Wersja 1", "z podpisem", () => send(signed1)], ["Wersja 2", "z podpisem", () => send(signed2)], ["Podróbka", "wersja 2 z jednym zmienionym bitem", () => send(fake)]]
        : [["Strona WWW", "chce słuchać na porcie 80", () => put(signed1.subarray(SIGNATURE))], ["Strona WWW, wersja 2", "te same prawa", () => put(signed2.subarray(SIGNATURE))],
            ["Sklep", "nie chce żadnych praw", () => put(shop1)], ["Sklep, wersja 2", "chce portu 443 i katalogu /data", () => put(shop2)],
            ["Własna paczka…", "plik z tools/pack", () => $("file").click()]];
    $("packages").replaceChildren(...list.map(([name, about, act]) => {
        const b = document.createElement("button"), small = document.createElement("small");
        small.textContent = about;
        b.append(name, small);
        b.disabled = sending;
        b.onclick = act;
        return b;
    }));
}
function put(bytes) { machine.mail.push(bytes); }
$("file").onchange = async e => {
    const f = e.target.files[0];
    e.target.value = "";
    if (!f) return;
    if (f.size > 0x800000) answer("Paczka może mieć najwyżej 8 MB.", "no"); else put(new Uint8Array(await f.arrayBuffer()));
};
function answer(text, kind) { const p = $("answer"); p.textContent = text; p.className = kind; p.hidden = false; }
async function send(bytes) {
    const to = machine;
    sending = true; packages();
    answer("Wysyłam. Serwer sprawdzi podpis…", "");
    let text, good = false;
    try {
        text = new TextDecoder().decode(await to.net.talk(7070, bytes)).trim();
        good = /^Uruchamiam/m.test(text);
        if (good && to === machine) accepted.push(bytes);
        text = "Serwer: " + text + (/zły podpis/.test(text) ? "\nPo złej paczce serwer robi przerwę, więc następna poczeka około 20 sekund." : "");
    } catch (e) { text = "Nie udało się wysłać: " + e.message; }
    if (to !== machine) return;
    sending = false; packages();
    answer(text, good ? "yes" : "no");
}

// ---------- przeglądarka ----------
let site = { port: 80, path: "/" };
const base = () => "http://10.0.0.2" + (site.port === 80 ? "" : ":" + site.port);
const text = bytes => new TextDecoder().decode(bytes);
const as_data = r => `data:${r.headers["content-type"] || "application/octet-stream"};base64,${btoa(Array.from(r.body, c => String.fromCharCode(c)).join(""))}`;
// Ramka nie ma dostępu do tej strony. Kliknięcia i formularze przysyła jako wiadomości.
const INSIDE = `addEventListener("click", e => { const a = e.target.closest("a[href]"); if (a && !e.defaultPrevented) { e.preventDefault(); parent.postMessage({ to: a.getAttribute("href") }, "*"); } });
addEventListener("submit", e => { if (e.defaultPrevented) return; e.preventDefault(); const f = e.target; parent.postMessage({ to: f.getAttribute("action") || "", method: f.method, data: String(new URLSearchParams(new FormData(f, e.submitter))) }, "*"); });`;
async function open(to, method = "GET", data = "") {
    const from = machine;
    try {
        let url = new URL(to, base() + site.path), r;
        for (let i = 0; ; i++) {
            if (url.origin !== base()) throw new Error("soos nie łączy się z internetem");
            r = await from.net.http(site.port, url.pathname + url.search, method, data);
            if (r.status < 300 || r.status > 399 || !r.headers.location || i === 5) break;
            url = new URL(r.headers.location, url); method = "GET"; data = "";
        }
        const page = new DOMParser().parseFromString(/html/.test(r.headers["content-type"]) ? text(r.body) : "<pre></pre>", "text/html");
        if (!/html/.test(r.headers["content-type"])) page.querySelector("pre").textContent = text(r.body);
        const part = async path => { const u = new URL(path, url); return u.origin === base() ? from.net.http(site.port, u.pathname + u.search) : null; };
        for (const e of page.querySelectorAll("link[rel=stylesheet][href], script[src], img[src]")) {
            const got = await part(e.getAttribute("href") || e.getAttribute("src"));
            if (!got) continue;
            if (e.localName === "img") { e.src = as_data(got); continue; }
            const copy = page.createElement(e.localName === "link" ? "style" : "script");
            copy.textContent = text(got.body);
            e.replaceWith(copy);
        }
        const inside = page.createElement("script");
        inside.textContent = INSIDE;
        page.body.append(inside);
        if (from !== machine) return;
        site.path = url.pathname + url.search;
        $("url").value = url.href;
        // Nowa ramka za każdym razem: Chrome nie rysuje drugi raz tej samej treści, a „wstecz” chodziłoby po ramce.
        const view = $("view").cloneNode();
        view.srcdoc = "<!doctype html>" + page.documentElement.outerHTML;
        view.hidden = false; $("nothing").hidden = true;
        $("view").replaceWith(view);
    } catch (e) {
        if (from !== machine) return;
        $("nothing").textContent = "Strona się nie otworzyła: " + e.message + ".";
        $("view").hidden = true; $("nothing").hidden = false;
    }
}
addEventListener("message", e => {
    if (e.source !== $("view").contentWindow || typeof e.data?.to !== "string") return;
    const { to, method, data } = e.data;
    if (method === "post") open(to, "POST", String(data)); else open(data ? to.split("?")[0] + "?" + data : to);
});
$("go").onsubmit = e => { e.preventDefault(); open($("url").value || "/"); };

$("home").onclick = () => mode(false);
$("server").onclick = () => mode(true);
$("restart").onclick = () => { sending = false; $("answer").hidden = true; packages(); start(); };
mode(false);
