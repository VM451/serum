import { MAX_RECOVERY_ATTEMPTS } from "./protocol.js";

export class Reconciler {
    constructor() {
        this.lastSequence = 0n;
        this.nodes = new Map();
    }

    get nodeCount() {
        return this.nodes.size;
    }

    apply(frame) {
        const seq = typeof frame.sequence === "bigint" ? frame.sequence : BigInt(frame.sequence);
        if (seq <= this.lastSequence) {
            return { accepted: false, stale: true, added: [], removed: [], typeReplaced: [], updated: [] };
        }

        const incoming = new Map();
        const order = [];
        const walk = (node) => {
            incoming.set(node.id, node);
            order.push(node.id);
            for (const child of node.children) walk(child);
        };
        walk(frame.root);

        const added = [];
        const updated = [];
        const typeReplaced = [];
        for (const id of order) {
            const next = incoming.get(id);
            const prev = this.nodes.get(id);
            if (!prev) {
                added.push(id);
            } else if (prev.kind !== next.kind) {
                typeReplaced.push(id);
            } else if (!sameNodeShape(prev, next)) {
                updated.push(id);
            }
        }
        const removed = Array.from(this.nodes.keys()).filter((id) => !incoming.has(id)).sort();
        this.nodes = incoming;
        this.lastSequence = seq;
        return { accepted: true, stale: false, added, removed, typeReplaced, updated };
    }

    reset() {
        this.lastSequence = 0n;
        this.nodes.clear();
    }
}

function sameNodeShape(a, b) {
    if (a.events.length !== b.events.length) return false;
    for (let i = 0; i < a.events.length; i += 1) {
        if (a.events[i] !== b.events[i]) return false;
    }
    if (a.children.length !== b.children.length) return false;
    for (let i = 0; i < a.children.length; i += 1) {
        if (a.children[i].id !== b.children[i].id) return false;
    }
    if (a.props.size !== b.props.size) return false;
    for (const [key, val] of a.props.entries()) {
        if (!b.props.has(key) || !samePropValue(val, b.props.get(key))) return false;
    }
    return true;
}

function samePropValue(a, b) {
    if (a.type !== b.type) return false;
    if (a.type === "bytes") {
        if (a.value.length !== b.value.length) return false;
        for (let i = 0; i < a.value.length; i += 1) {
            if (a.value[i] !== b.value[i]) return false;
        }
        return true;
    }
    if (a.type === "strList" || a.type === "u64List") {
        if (a.value.length !== b.value.length) return false;
        for (let i = 0; i < a.value.length; i += 1) {
            if (a.value[i] !== b.value[i]) return false;
        }
        return true;
    }
    if (a.type === "table") {
        if (a.value.length !== b.value.length) return false;
        for (let i = 0; i < a.value.length; i += 1) {
            if (!sameProps(a.value[i], b.value[i])) return false;
        }
        return true;
    }
    if (a.type === "nested") return sameProps(a.value, b.value);
    return a.value === b.value;
}

function sameProps(a, b) {
    if (a.size !== b.size) return false;
    for (const [k, v] of a.entries()) {
        if (!b.has(k) || !samePropValue(v, b.get(k))) return false;
    }
    return true;
}

export class RecoveryPolicy {
    constructor(lastGoodSnapshot = null, maxAttempts = MAX_RECOVERY_ATTEMPTS) {
        this.lastGoodSnapshot = lastGoodSnapshot;
        this.badSnapshot = null;
        this.restoreAttempted = false;
        this.trapsSeen = 0;
        this.maxAttempts = maxAttempts;
    }

    noteHealthy(snapshot) {
        if (snapshot) this.lastGoodSnapshot = snapshot;
        this.restoreAttempted = false;
    }

    noteTrap() {
        this.trapsSeen += 1;
        if (this.restoreAttempted) {
            this.badSnapshot = this.lastGoodSnapshot;
            this.lastGoodSnapshot = null;
            this.restoreAttempted = false;
            return { action: "startClean", badSnapshot: this.badSnapshot };
        }
        this.restoreAttempted = true;
        return { action: "restore", snapshot: this.lastGoodSnapshot };
    }

    noteRestoreFailed() {
        this.badSnapshot = this.lastGoodSnapshot;
        this.lastGoodSnapshot = null;
        this.restoreAttempted = false;
        return { action: "startClean", badSnapshot: this.badSnapshot };
    }

    get exhausted() {
        return this.trapsSeen >= this.maxAttempts;
    }
}

export function bytesToBase64(bytes) {
    let binary = "";
    for (let i = 0; i < bytes.length; i += 1) binary += String.fromCharCode(bytes[i]);
    if (typeof btoa === "function") return btoa(binary);
    return Buffer.from(bytes).toString("base64");
}

export function base64ToBytes(encoded) {
    if (typeof atob === "function") {
        const binary = atob(encoded);
        const out = new Uint8Array(binary.length);
        for (let i = 0; i < binary.length; i += 1) out[i] = binary.charCodeAt(i);
        return out;
    }
    return new Uint8Array(Buffer.from(encoded, "base64"));
}

export class MemorySnapshotStore {
    constructor(snapshot = null) {
        this.snapshot = snapshot;
        this.badSnapshot = null;
    }
    load() { return this.snapshot ? this.snapshot.slice() : null; }
    save(bytes) { this.snapshot = bytes ? bytes.slice() : null; }
    saveBadSnapshot(bytes) { this.badSnapshot = bytes ? bytes.slice() : null; }
}

export class LocalStorageSnapshotStore {
    constructor(storage = globalThis.localStorage, key = "serum.state.snap", badKey = "serum.state.bad.snap") {
        this.storage = storage;
        this.key = key;
        this.badKey = badKey;
    }
    load() {
        try {
            const raw = this.storage?.getItem(this.key);
            return raw ? base64ToBytes(raw) : null;
        } catch {
            return null;
        }
    }
    save(bytes) {
        try {
            this.storage?.setItem(this.key, bytesToBase64(bytes));
        } catch {
            // Storage quota or privacy mode failure is non-fatal.
        }
    }
    saveBadSnapshot(bytes) {
        try {
            this.storage?.setItem(this.badKey, bytesToBase64(bytes));
        } catch {
            // Quarantine write failure is non-fatal.
        }
    }
}
