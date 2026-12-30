import {
    EVENT_KIND_NAMES,
    EventKind,
    MAX_NODE_DEPTH,
    MAX_PROPS_DEPTH,
    NODE_KIND_NAMES,
    NodeKind,
    PROTOCOL_VERSION,
    DecodeError,
    V,
    makeProps,
    toI64,
    toU64,
} from "./protocol.js";
import { isSecretEffectKind, validateFrame } from "./validate.js";

export { isSecretEffectKind, validateFrame };

const encoder = new TextEncoder();
const decoder = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true });

const VALID_NODE_KINDS = new Set(Object.values(NodeKind));
const VALID_EVENT_KINDS = new Set(Object.values(EventKind));

class Writer {
    constructor() { this.chunks = []; this.total = 0; }
    push(bytes) { this.chunks.push(bytes); this.total += bytes.length; }
    u8(value) { this.push(Uint8Array.of(value & 0xff)); }
    u32(value) {
        const out = new Uint8Array(4);
        new DataView(out.buffer).setUint32(0, value >>> 0, true);
        this.push(out);
    }
    u64(value) {
        const out = new Uint8Array(8);
        new DataView(out.buffer).setBigUint64(0, toU64(value), true);
        this.push(out);
    }
    i64(value) {
        const out = new Uint8Array(8);
        new DataView(out.buffer).setBigInt64(0, toI64(value), true);
        this.push(out);
    }
    str(text) {
        const bytes = encoder.encode(text);
        this.u32(bytes.length);
        this.push(bytes);
    }
    finish() {
        const out = new Uint8Array(this.total);
        let offset = 0;
        for (const chunk of this.chunks) { out.set(chunk, offset); offset += chunk.length; }
        return out;
    }
}

class Reader {
    constructor(input) {
        this.bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
        this.view = new DataView(this.bytes.buffer, this.bytes.byteOffset, this.bytes.byteLength);
        this.pos = 0;
    }
    get remaining() { return this.bytes.length - this.pos; }
    u8() {
        if (this.pos >= this.bytes.length) throw new DecodeError("truncated", this.pos);
        return this.bytes[this.pos++];
    }
    boolean() {
        const at = this.pos;
        const b = this.u8();
        if (b === 0) return false;
        if (b === 1) return true;
        throw new DecodeError("boolean byte is not 0 or 1", at);
    }
    u32() {
        if (this.remaining < 4) throw new DecodeError("truncated", this.pos);
        const v = this.view.getUint32(this.pos, true);
        this.pos += 4;
        return v;
    }
    u64() {
        if (this.remaining < 8) throw new DecodeError("truncated", this.pos);
        const v = this.view.getBigUint64(this.pos, true);
        this.pos += 8;
        return v;
    }
    i64() {
        if (this.remaining < 8) throw new DecodeError("truncated", this.pos);
        const v = this.view.getBigInt64(this.pos, true);
        this.pos += 8;
        return v;
    }
    raw(length) {
        if (length < 0 || length > this.remaining) throw new DecodeError("truncated", this.pos);
        const slice = this.bytes.slice(this.pos, this.pos + length);
        this.pos += length;
        return slice;
    }
    str() {
        const start = this.pos;
        const len = this.u32();
        const bytes = this.raw(len);
        try { return decoder.decode(bytes); } catch { throw new DecodeError("invalid UTF-8 string", start); }
    }
}

function compareKeys(a, b) { return a < b ? -1 : a > b ? 1 : 0; }

function writeProps(w, props, sortKeys) {
    const map = makeProps(props);
    const keys = Array.from(map.keys());
    if (sortKeys) keys.sort(compareKeys);
    w.u32(keys.length);
    for (const key of keys) {
        w.str(key);
        writeValue(w, map.get(key), sortKeys);
    }
}

function writeValue(w, val, sortKeys) {
    switch (val.type) {
        case "bool": w.u8(1); w.u8(val.value ? 1 : 0); break;
        case "u64": w.u8(2); w.u64(val.value); break;
        case "i64": w.u8(3); w.i64(val.value); break;
        case "str": w.u8(4); w.str(val.value); break;
        case "bytes": w.u8(5); w.u32(val.value.length); w.push(val.value); break;
        case "strList":
            w.u8(6); w.u32(val.value.length);
            for (const s of val.value) w.str(s);
            break;
        case "u64List":
            w.u8(7); w.u32(val.value.length);
            for (const n of val.value) w.u64(n);
            break;
        case "table":
            w.u8(8); w.u32(val.value.length);
            for (const row of val.value) writeProps(w, row, sortKeys);
            break;
        case "nested": w.u8(9); writeProps(w, val.value, sortKeys); break;
        default: throw new TypeError(`unknown prop value type '${val.type}'`);
    }
}

function writeNode(w, node, sortKeys) {
    w.str(node.id);
    w.u8(node.kind);
    writeProps(w, node.props, sortKeys);
    w.u32(node.children.length);
    for (const child of node.children) writeNode(w, child, sortKeys);
    w.u8(node.events.length);
    for (const ev of node.events) w.u8(ev);
}

export function encodeProps(props, { sortKeys = true } = {}) {
    const w = new Writer();
    writeProps(w, props, sortKeys);
    return w.finish();
}

export function encodeHostInfo(host) {
    return encodeProps(makeProps({
        platform: V.str(host.platform),
        locale: V.str(host.locale ?? "en-US"),
        appearance: V.str(host.appearance ?? "light"),
        text_scale: V.u64(host.textScale ?? 100),
        reduce_motion: V.bool(host.reduceMotion ?? false),
        high_contrast: V.bool(host.highContrast ?? false),
    }));
}

export function encodeEvent(event) {
    const w = new Writer();
    w.u8(event.version ?? PROTOCOL_VERSION);
    w.str(event.node);
    w.u8(event.kind);
    writeProps(w, event.payload ?? new Map(), true);
    return w.finish();
}

export function encodeFrame(frame, { sortKeys = false } = {}) {
    const w = new Writer();
    w.u8(frame.version ?? PROTOCOL_VERSION);
    w.u64(frame.sequence);
    writeNode(w, frame.root, sortKeys);
    w.u32(frame.effects.length);
    for (const eff of frame.effects) {
        w.u64(eff.requestId);
        w.str(eff.kind);
        w.u32(Number(eff.timeoutMs));
        w.str(eff.scope);
        writeProps(w, eff.payload, sortKeys);
    }
    return w.finish();
}

function readProps(r, depth) {
    if (depth > MAX_PROPS_DEPTH) throw new DecodeError("props depth exceeded", r.pos);
    const count = r.u32();
    if (count > r.remaining) throw new DecodeError("props count exceeds input", r.pos);
    const map = new Map();
    for (let i = 0; i < count; i += 1) {
        const key = r.str();
        const value = readValue(r, depth);
        if (!map.has(key)) map.set(key, value);
    }
    return map;
}

function readValue(r, depth) {
    const tagAt = r.pos;
    const tag = r.u8();
    switch (tag) {
        case 1: return V.bool(r.boolean());
        case 2: return V.u64(r.u64());
        case 3: return V.i64(r.i64());
        case 4: return V.str(r.str());
        case 5: return V.bytes(r.raw(r.u32()));
        case 6: {
            const count = r.u32();
            if (count > r.remaining) throw new DecodeError("string list count exceeds input", r.pos);
            const items = [];
            for (let i = 0; i < count; i += 1) items.push(r.str());
            return V.strList(items);
        }
        case 7: {
            const count = r.u32();
            if (count > Math.floor(r.remaining / 8)) throw new DecodeError("u64 list count exceeds input", r.pos);
            const items = [];
            for (let i = 0; i < count; i += 1) items.push(r.u64());
            return V.u64List(items);
        }
        case 8: {
            if (depth + 1 > MAX_PROPS_DEPTH) throw new DecodeError("props depth exceeded", tagAt);
            const count = r.u32();
            if (count > r.remaining) throw new DecodeError("table count exceeds input", r.pos);
            const rows = [];
            for (let i = 0; i < count; i += 1) rows.push(readProps(r, depth + 1));
            return V.table(rows);
        }
        case 9: return V.nested(readProps(r, depth + 1));
        default: throw new DecodeError(`unknown property value tag ${tag}`, tagAt);
    }
}

function readNode(r, depth) {
    if (depth > MAX_NODE_DEPTH) throw new DecodeError("node depth exceeded", r.pos);
    const idAt = r.pos;
    const id = r.str();
    if (encoder.encode(id).length > 128) throw new DecodeError("node id is too long", idAt);
    const tagAt = r.pos;
    const kind = r.u8();
    if (!VALID_NODE_KINDS.has(kind)) throw new DecodeError(`unknown node kind tag ${kind}`, tagAt);
    const props = readProps(r, 0);
    const childCount = r.u32();
    if (childCount > r.remaining) throw new DecodeError("child count exceeds input", r.pos);
    const children = [];
    for (let i = 0; i < childCount; i += 1) children.push(readNode(r, depth + 1));
    const eventCount = r.u8();
    if (eventCount > r.remaining) throw new DecodeError("event count exceeds input", r.pos);
    const events = [];
    for (let i = 0; i < eventCount; i += 1) {
        const eat = r.pos;
        const ev = r.u8();
        if (!VALID_EVENT_KINDS.has(ev)) throw new DecodeError(`unknown event tag ${ev}`, eat);
        events.push(ev);
    }
    return { id, kind, props, children, events };
}

export function decodeProps(bytes) {
    const r = new Reader(bytes);
    const props = readProps(r, 0);
    if (r.remaining !== 0) throw new DecodeError("trailing bytes after props", r.pos);
    return props;
}

export function decodeEvent(bytes) {
    const r = new Reader(bytes);
    const verAt = r.pos;
    const version = r.u8();
    if (version !== PROTOCOL_VERSION) throw new DecodeError(`unsupported event version ${version}`, verAt);
    const node = r.str();
    const kindAt = r.pos;
    const kind = r.u8();
    if (!VALID_EVENT_KINDS.has(kind) || kind === EventKind.debugTrap) {
        throw new DecodeError(`unknown event tag ${kind}`, kindAt);
    }
    const payload = readProps(r, 0);
    if (r.remaining !== 0) throw new DecodeError("trailing bytes after event", r.pos);
    return { version, node, kind, payload };
}

export function decodeFrame(bytes) {
    const r = new Reader(bytes);
    const verAt = r.pos;
    const version = r.u8();
    if (version !== PROTOCOL_VERSION) throw new DecodeError(`unsupported frame version ${version}`, verAt);
    const sequence = r.u64();
    const root = readNode(r, 0);
    const effectCount = r.u32();
    if (effectCount > r.remaining) throw new DecodeError("effect count exceeds input", r.pos);
    const effects = [];
    for (let i = 0; i < effectCount; i += 1) {
        const requestId = r.u64();
        const kind = r.str();
        const timeoutMs = BigInt(r.u32());
        const scope = r.str();
        const payload = readProps(r, 0);
        effects.push({ requestId, kind, timeoutMs, scope, payload });
    }
    if (r.remaining !== 0) throw new DecodeError("trailing bytes after frame", r.pos);
    const frame = { version, sequence, root, effects };
    validateFrame(frame);
    return frame;
}

function jsonQuote(text) {
    let out = "\"";
    for (const ch of text) {
        const code = ch.codePointAt(0);
        if (ch === "\"") out += "\\\"";
        else if (ch === "\\") out += "\\\\";
        else if (ch === "\n") out += "\\n";
        else if (ch === "\r") out += "\\r";
        else if (ch === "\t") out += "\\t";
        else if (code < 0x20) out += `\\u${code.toString(16).padStart(4, "0")}`;
        else out += ch;
    }
    return `${out}"`;
}

function dumpValueJson(val) {
    switch (val.type) {
        case "bool": return val.value ? "true" : "false";
        case "u64":
        case "i64": return val.value.toString();
        case "str": return jsonQuote(val.value);
        case "bytes": return jsonQuote(`hex:${Array.from(val.value, (b) => b.toString(16).padStart(2, "0")).join("")}`);
        case "strList": return `[${val.value.map(jsonQuote).join(",")}]`;
        case "u64List": return `[${val.value.map((n) => n.toString()).join(",")}]`;
        case "table": return `[${val.value.map((row) => dumpPropsJson(row)).join(",")}]`;
        case "nested": return dumpPropsJson(val.value);
        default: return "null";
    }
}

export function dumpPropsJson(props, { redactValue = false } = {}) {
    const map = makeProps(props);
    const keys = Array.from(map.keys()).sort(compareKeys);
    const parts = keys.map((key) => `${jsonQuote(key)}:${redactValue && key === "value" ? jsonQuote("<redacted>") : dumpValueJson(map.get(key))}`);
    return `{${parts.join(",")}}`;
}

export function dumpNodeJson(node) {
    const children = node.children.map(dumpNodeJson).join(",");
    const events = node.events.map((ev) => jsonQuote(EVENT_KIND_NAMES[ev] ?? String(ev))).join(",");
    return `{"id":${jsonQuote(node.id)},"kind":${jsonQuote(NODE_KIND_NAMES[node.kind] ?? String(node.kind))},"props":${dumpPropsJson(node.props)},"children":[${children}],"events":[${events}]}`;
}

export function dumpEffectJson(effect) {
    const redactValue = isSecretEffectKind(effect.kind);
    return `{"request_id":${effect.requestId.toString()},"kind":${jsonQuote(effect.kind)},"timeout_ms":${effect.timeoutMs.toString()},"scope":${jsonQuote(effect.scope)},"payload":${dumpPropsJson(effect.payload, { redactValue })}}`;
}

export function dumpFrameJson(frame) {
    const effects = frame.effects.map(dumpEffectJson).join(",");
    return `{"version":${frame.version},"sequence":${frame.sequence.toString()},"root":${dumpNodeJson(frame.root)},"effects":[${effects}]}`;
}
