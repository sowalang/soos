// Maszyna dla soos w przeglądarce: urządzenia i sieć wokół procesora z machine.wasm. Nie zna strony, więc działa też w Node, gdzie sprawdza ją web/test.js.
"use strict";
const WINDOW = 0x30000, WINDOW_SIZE = 0x10000, KEY_AT = 0x40F00000;
const START = 0, RUN = 1, PUT = 2, GET = 3, EXIT_CODE = 4;

class Machine {
    // memory: plik z `vm … --memory`. key: klucz publiczny, gdy to serwer. text: dostaje to, co system pisze na konsolę. address: dostaje adres z DHCP.
    constructor({ module, memory, key = "", text = () => {}, address = () => {} }) {
        this.keys = []; this.mail = []; this.frames = []; this.off = false;
        this.text = text;
        this.decoder = new TextDecoder();
        this.ram = new WebAssembly.Memory({ initial: 4 });
        const table = new WebAssembly.Table({ initial: 8, element: "anyfunc" });
        new WebAssembly.Instance(module, { env: {
            __linear_memory: this.ram, __indirect_function_table: table,
            __stack_pointer: new WebAssembly.Global({ value: "i32", mutable: true }, 65536),
            milliseconds: () => performance.now(),
            read_device: at => this.read(at) >>> 0,
            write_device: (at, v) => this.write(at, v >>> 0),
        } });
        this.call = (what, a = 0, b = 0, c = 0) => table.get(1)(what, a, b, c) >>> 0;
        this.net = new Network(frame => { this.frames.push(frame); }, address);
        const view = new DataView(memory.buffer, memory.byteOffset, memory.byteLength);
        for (let i = 16; i < memory.length; i += 4104) this.put(Number(view.getBigUint64(i, true)), memory.subarray(i + 8, i + 4104));
        if (key) this.put(KEY_AT, new TextEncoder().encode(key + "\0"));
        const start = new DataView(this.ram.buffer, WINDOW, 24);
        start.setBigUint64(0, view.getBigUint64(0, true), true);
        start.setBigUint64(8, view.getBigUint64(8, true), true);
        start.setBigUint64(16, BigInt(key ? KEY_AT : 0), true);
        this.call(START);
    }
    // Wpisuje bajty do pamięci maszyny.
    put(at, bytes) {
        for (let i = 0; i < bytes.length;) {
            const a = at + i, n = Math.min(bytes.length - i, WINDOW_SIZE, 0x200000 - a % 0x200000);
            new Uint8Array(this.ram.buffer, WINDOW, n).set(bytes.subarray(i, i + n));
            if (!this.call(PUT, a % 2 ** 32, Math.floor(a / 2 ** 32), n)) throw new Error("maszyna nie ma takiej pamięci");
            i += n;
        }
    }
    get(at, n) {
        if (!this.call(GET, at, 0, n)) throw new Error("maszyna nie ma takiej pamięci");
        return new Uint8Array(this.ram.buffer, WINDOW, n).slice();
    }
    read(at) {
        switch (at) {
        case 0x09000018: return this.keys.length ? 0 : 0x10;
        case 0x09000000: return this.keys.shift() || 0;
        case 0x09010000: return Date.now() / 1000;
        case 0x09080000: return crypto.getRandomValues(new Uint32Array(1))[0];
        case 0x090A0000: return this.mail.length ? this.mail[0].length : 0;
        case 0x090C0000: return 1;
        case 0x090C0004: return this.frames.length ? this.frames[0].length : 0;
        }
        throw new Error("nie ma takiego urządzenia: " + at.toString(16));
    }
    write(at, v) {
        switch (at) {
        case 0x09000000: this.text(this.decoder.decode(Uint8Array.of(v), { stream: true })); return;
        case 0x090A0008: this.put(v, this.mail.shift()); return;
        case 0x090B0000: return;
        case 0x090C0008: this.put(v, this.frames.shift()); return;
        case 0x090C000C: this.sending = v; return;
        case 0x090C0010: this.net.receive(this.get(this.sending, v)); return;
        }
        throw new Error("nie ma takiego urządzenia: " + at.toString(16));
    }
    type(text) { this.keys.push(...new TextEncoder().encode(text)); }
    // Pracuje najwyżej tyle milisekund. false: nie ma nic do roboty, więc można chwilę poczekać.
    step(ms) {
        if (this.off) return false;
        this.net.tick();
        const end = this.call(RUN, ms);
        if (end === 2) { this.off = true; this.code = this.call(EXIT_CODE); }
        return end === 0 || (end === 1 && (this.frames.length > 0 || this.keys.length > 0 || this.mail.length > 0));
    }
}

// Druga strona kabla: daje maszynie adres i łączy się z jej programami. Kabel nie gubi pakietów i nie zmienia ich kolejności, więc tyle TCP wystarczy.
const GATEWAY = 0x0A000001, GUEST = 0x0A000002, MSS = 1460;
const FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16;
const sum = (b, from, to, s) => { for (let i = from; i < to; i += 2) s += b[i] << 8 | (i + 1 < to ? b[i + 1] : 0); return s; };
const fold = s => { while (s > 0xffff) s = (s & 0xffff) + Math.floor(s / 65536); return ~s & 0xffff; };

class Network {
    constructor(send, address) { this.send = send; this.address = address; this.open = new Map(); this.port = 40000; this.ready = false; }
    packet(protocol, from, to, size, fill) {
        const f = new Uint8Array(34 + size), v = new DataView(f.buffer);
        f.set([2, 0, 0, 0, 0, 1, 2, 0, 0, 0, 0, 2, 8, 0, 0x45, 0]);
        v.setUint16(16, 20 + size); v.setUint16(20, 0x4000); f[22] = 64; f[23] = protocol;
        v.setUint32(26, from); v.setUint32(30, to); v.setUint16(24, fold(sum(f, 14, 34, 0)));
        fill(f, v);
        this.send(f);
    }
    receive(f) {
        const v = new DataView(f.buffer, f.byteOffset, f.byteLength);
        if (f.length < 42 || v.getUint16(12) !== 0x0800) return;
        if (f[23] === 17 && v.getUint16(36) === 67) this.dhcp(f, v);
        else if (f[23] === 6) { const c = this.open.get(v.getUint16(36)); if (c) c.receive(f, v); }
    }
    dhcp(f, v) {
        const kind = f[34 + 8 + 242];
        if (kind !== 1 && kind !== 3) return;
        this.packet(17, GATEWAY, 0xffffffff, 8 + 300, (o, w) => {
            w.setUint16(34, 67); w.setUint16(36, 68); w.setUint16(38, 308);
            o.set([2, 1, 6], 42); w.setUint32(46, v.getUint32(46)); w.setUint32(58, GUEST);
            o.set(f.subarray(70, 76), 70); w.setUint32(278, 0x63825363);
            o.set([53, 1, kind === 1 ? 2 : 5, 54, 4, 10, 0, 0, 1, 51, 4, 0, 1, 0x51, 0x80, 1, 4, 255, 255, 255, 0, 3, 4, 10, 0, 0, 1, 255], 282);
        });
        if (kind === 3 && !this.ready) { this.ready = true; this.address("10.0.0.2"); }
    }
    tick() { for (const c of this.open.values()) c.tick(); }
    // Wysyła bajty na port maszyny i oddaje wszystko, co przyszło do końca połączenia.
    talk(port, bytes, seconds = 120) {
        return new Promise((done, failed) => {
            this.port = this.port === 60000 ? 40001 : this.port + 1;
            this.open.set(this.port, new Connection(this, this.port, port, bytes, seconds, done, failed));
        });
    }
    // Zapytanie HTTP do programu w maszynie.
    async http(port, path, method = "GET", body = "") {
        const content = new TextEncoder().encode(body);
        const head = new TextEncoder().encode(`${method} ${path} HTTP/1.1\r\nHost: soos\r\nConnection: close\r\n${content.length ? `Content-Type: application/x-www-form-urlencoded\r\nContent-Length: ${content.length}\r\n` : ""}\r\n`);
        const all = new Uint8Array(head.length + content.length);
        all.set(head); all.set(content, head.length);
        const answer = await this.talk(port, all, 20);
        let end = 0;
        while (end < answer.length && !(answer[end] === 13 && answer[end + 1] === 10 && answer[end + 2] === 13 && answer[end + 3] === 10)) end++;
        if (end === answer.length) throw new Error("to nie jest odpowiedź HTTP");
        const [first, ...lines] = new TextDecoder().decode(answer.subarray(0, end)).split("\r\n");
        const headers = Object.fromEntries(lines.map(l => [l.slice(0, l.indexOf(":")).toLowerCase(), l.slice(l.indexOf(":") + 1).trim()]));
        return { status: Number(first.split(" ")[1]), headers, body: answer.slice(end + 4) };
    }
}

class Connection {
    constructor(net, port, to, bytes, seconds, done, failed) {
        Object.assign(this, { net, port, to, bytes, done, failed, parts: [], state: "syn", una: 0, nxt: 0, window: 0, rcv: 0, heard: performance.now() });
        this.first = crypto.getRandomValues(new Uint32Array(1))[0];
        this.until = this.heard + seconds * 1000; this.opened = this.heard + 6000;
        this.segment(SYN, 0, 0);
    }
    // Numery w una i nxt liczą się od pierwszego bajtu danych, a koniec danych to jeszcze jeden bajt.
    segment(flags, at, n) {
        const head = flags & SYN ? 24 : 20;
        this.net.packet(6, GATEWAY, GUEST, head + n, (f, v) => {
            v.setUint16(34, this.port); v.setUint16(36, this.to);
            v.setUint32(38, this.first + (flags & SYN ? 0 : 1 + at) >>> 0); v.setUint32(42, flags & ACK ? this.rcv : 0);
            f[46] = head << 2; f[47] = flags; v.setUint16(48, 65535);
            if (flags & SYN) { f[54] = 2; f[55] = 4; v.setUint16(56, MSS); }
            f.set(this.bytes.subarray(at, at + n), 34 + head);
            v.setUint16(50, fold(sum(f, 34, f.length, (GATEWAY >>> 16) + (GATEWAY & 0xffff) + (GUEST >>> 16) + (GUEST & 0xffff) + 6 + head + n)));
        });
    }
    flow() {
        for (;;) {
            const n = Math.min(MSS, this.bytes.length - this.nxt, this.una + this.window - this.nxt);
            if (this.nxt > this.bytes.length || n < 0 || (n === 0 && this.nxt < this.bytes.length)) return;
            const last = this.nxt + n === this.bytes.length;
            this.segment(ACK | (last ? FIN | PSH : 0), this.nxt, n);
            this.nxt += n + (last ? 1 : 0);
        }
    }
    receive(f, v) {
        const at = 34, head = (f[46] >> 4) * 4, size = v.getUint16(16) - 20 - head, flags = f[47], seq = v.getUint32(38), ack = v.getUint32(42) - this.first - 1 | 0;
        this.heard = performance.now();
        if (flags & RST) { this.end(this.parts.length ? null : new Error("program odmówił połączenia")); return; }
        if (this.state === "syn") {
            if ((flags & (SYN | ACK)) !== (SYN | ACK) || ack !== 0) return;
            this.rcv = seq + 1 >>> 0; this.window = v.getUint16(48); this.state = "open";
            this.segment(ACK, 0, 0);
            this.flow();
            return;
        }
        if (ack > this.una) this.una = ack;
        this.window = v.getUint16(48);
        if (size > 0 || flags & FIN) {
            if (seq === this.rcv) {
                if (size > 0) this.parts.push(f.slice(at + head, at + head + size));
                this.rcv = this.rcv + size + (flags & FIN ? 1 : 0) >>> 0;
                this.segment(ACK, this.nxt, 0);
                if (flags & FIN) { this.end(null); return; }
            } else this.segment(ACK, this.nxt, 0);
        }
        this.flow();
    }
    end(error) {
        this.net.open.delete(this.port);
        if (error) { this.failed(error); return; }
        const all = new Uint8Array(this.parts.reduce((n, p) => n + p.length, 0));
        let at = 0;
        for (const p of this.parts) { all.set(p, at); at += p.length; }
        this.done(all);
    }
    // Maszyna mogła nie mieć miejsca na pakiet, więc po sekundzie ciszy wysyła go jeszcze raz.
    tick() {
        const now = performance.now();
        if (now > this.until || (this.state === "syn" && now > this.opened)) { this.segment(RST | ACK, this.nxt, 0); this.end(new Error("nikt nie odpowiada")); return; }
        if (now - this.heard < 1000) return;
        this.heard = now;
        if (this.state === "syn") this.segment(SYN, 0, 0);
        else if (this.una <= this.bytes.length) { this.nxt = this.una; if (this.window) this.flow(); else this.segment(ACK, this.una, Math.min(1, this.bytes.length - this.una)); }
    }
}
if (typeof module !== "undefined") module.exports = { Machine };
