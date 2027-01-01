// Sprawdza gotową stronę bez przeglądarki: node web/test.js PLIK.html home, server, fake albo again.
"use strict";
const fs = require("fs"), vm = require("vm"), assert = require("assert");
const html = fs.readFileSync(process.argv[2], "utf8");
const part = id => html.split(`id="${id}">\n`)[1].split("\n</script>")[0];
const file = id => new Uint8Array(Buffer.from(part(id), "base64"));
// Maszyna też jest wyjęta ze strony, więc test sprawdza to, co dostaje człowiek.
const source = html.split("<script>\n").find(s => s.includes("class Machine")).split("\n</script>")[0];
const context = { module: {}, WebAssembly, TextEncoder, TextDecoder, performance, crypto, console };
const { Machine } = vm.runInNewContext(source + "\nmodule.exports", context);

const code = new WebAssembly.Module(file("machine.wasm")), memory = file("memory");
const signed = [file("site1"), file("site2")], shop = file("shop");
const sleep = ms => new Promise(r => setTimeout(r, ms));
const show = bytes => new TextDecoder().decode(bytes);

class Computer {
    constructor(key = "", mail = []) {
        this.text = "";
        this.machine = new Machine({ module: code, memory, key, text: s => { this.text += s; } });
        this.machine.mail.push(...mail);
        const work = () => { if (this.stopped || this.machine.off) return; if (this.machine.step(10)) setImmediate(work); else setTimeout(work, 5); };
        work();
    }
    async until(what, seconds = 30) {
        for (const end = performance.now() + seconds * 1000; ;) {
            const at = this.text.search(what);
            if (at >= 0) { const s = this.text.slice(0, at + this.text.match(what)[0].length); this.text = this.text.slice(s.length); return s; }
            if (performance.now() > end) throw new Error(`nie ma ${what} w:\n${this.text}`);
            await sleep(5);
        }
    }
    type(line) { this.machine.type(line + "\r"); }
    http(path, method, body) { return this.machine.net.http(80, path, method, body); }
    deploy(bytes) { return this.machine.net.talk(7070, bytes).then(show); }
}

async function home() {
    const c = new Computer();
    // Po wierszu, który przyszedł z boku, wraca zachęta i to, co człowiek już wpisał.
    await c.until(/adres 10\.0\.0\.2\r\nsoos> /);
    c.machine.mail.push(shop);
    await c.until(/shop 1 nie chce nowych praw/);
    c.type("approve shop");
    await c.until(/shop \| Sklep działa, klient 1\r\nsoos> /);
    c.machine.type("ap");
    await c.until(/shop \| Sklep działa, klient 2\r\nsoos> ap/);
    c.machine.type("\x7f\x7f");
    c.machine.mail.push(signed[0].subarray(1452));
    await c.until(/site 1 chce NOWYCH praw:\s+słucha na porcie 80/);
    await assert.rejects(c.machine.net.talk(80, new Uint8Array(1), 1), /nikt nie odpowiada/);      // bez zgody program nie działa
    c.type("approve site");
    await c.until(/site \| Sowa: server/);
    assert.match(show((await c.http("/")).body), /Działa!/);
    c.type("aps\x7fps");                                   // Backspace poprawia wiersz
    await c.until(/site 1/);
    c.type("off");
    for (let i = 0; i < 400 && !c.machine.off; i++) await sleep(5);
    assert.equal(c.machine.off && c.machine.code, 0);
}

const key = part("key").trim();
const title = async c => show((await c.http("/")).body).match(/<h1>(.*?)<\/h1>/)[1];
async function with_site() {
    const c = new Computer(key);
    await c.until(/adres 10\.0\.0\.2/);
    assert.match(await c.deploy(signed[0]), /^Uruchamiam site 1/);
    await c.until(/site \| Sowa: server/);
    assert.equal(await title(c), "Działa!");
    return c;
}

async function server() {
    let c = await with_site();
    c.type("apps");
    assert.equal((await c.http("/style.css")).headers["content-type"], "text/css; charset=utf-8");
    assert.equal((await c.http("/nie-ma")).status, 404);
    assert.match(show((await c.http("/?name=Ala+%3Cb%3E")).body), /Cześć, Ala &lt;b&gt;!/);
    const many = await Promise.all(Array.from({ length: 20 }, () => c.http("/")));
    assert.ok(many.every(r => r.status === 200));
    assert.match(await c.deploy(signed[1]), /^Uruchamiam site 2/);
    await c.until(/site \| Sowa: server/);
    assert.equal(await title(c), "Nowa wersja działa!");
    assert.doesNotMatch(c.text, /Wpisz help|soos>/);      // klawiatura serwera nic nie robi
    c.stopped = true;
    // Po restarcie wraca ostatnia wersja.
    c = new Computer(key, signed.slice());
    await c.until(/Uruchamiam site 2/);
    await c.until(/site \| Sowa: server/);
    assert.equal(await title(c), "Nowa wersja działa!");
}

// Po złej paczce serwer robi przerwę, więc to trwa około pół minuty.
async function fake() {
    const c = await with_site(), bad = signed[1].slice();
    bad[bad.length >> 1] ^= 1;
    assert.match(await c.deploy(bad), /zły podpis/);
    assert.equal(await title(c), "Działa!");
    assert.match(await c.deploy(signed[1]), /^Uruchamiam site 2/);
}

async function again() {
    const c = await with_site();
    assert.match(await c.deploy(signed[0]), /ten podpis był już użyty/);
    assert.equal(await title(c), "Działa!");
}

const tests = { home, server, fake, again };
tests[process.argv[3]]().then(() => { console.log(process.argv[3] + ": dobrze"); process.exit(0); }, e => { console.error(e); process.exit(1); });
