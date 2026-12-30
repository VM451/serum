import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

import {
    decodeEvent,
    decodeFrame,
    decodeProps,
    dumpFrameJson,
    dumpPropsJson,
    encodeEvent,
    encodeFrame,
    encodeHostInfo,
    encodeProps,
} from "../src/codec.js";
import {
    EffectExecutor,
    EffectRegistry,
    createHttpRequestHandler,
    createSecretHandlers,
    createStorageHandlers,
    makeWebRegistry,
} from "../src/effects.js";
import { FieldSyncModel } from "../src/field_sync.js";
import {
    MAX_FRAME_NODES,
    MAX_NODE_DEPTH,
    NodeKind,
    PLATFORM_WEB,
    PROTOCOL_VERSION,
    V,
    findNode,
    makeEvent,
    makeHostInfo,
    makeProps,
    propStr,
    propTable,
    propU64,
} from "../src/protocol.js";
import { MemorySnapshotStore, Reconciler, RecoveryPolicy } from "../src/recovery.js";
import { WasmCoreSession, instantiateWasmModule } from "../src/session.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, "../../..");
const GOLDEN_DIR = path.join(REPO_ROOT, "conformance/golden");
const SCENARIOS_DIR = path.join(REPO_ROOT, "conformance/scenarios");
const REAL_WASM_PATH = "/tmp/serum-web-check/serum.wasm";

function readGoldenIndex() {
    const raw = fs.readFileSync(path.join(GOLDEN_DIR, "index.txt"), "utf8").trim();
    return raw
        .split("\n")
        .slice(1)
        .filter(Boolean)
        .map((line) => {
            const [scenario, stepStr, file] = line.split("|");
            return { scenario, step: Number(stepStr), file };
        });
}

function makeMemoryStorage() {
    const map = new Map();
    return {
        getItem: (k) => (map.has(k) ? map.get(k) : null),
        setItem: (k, v) => { map.set(k, String(v)); },
        removeItem: (k) => { map.delete(k); },
        dump: () => map,
    };
}

function makeMinimalFrame(extraRootChildren = [], effects = []) {
    return {
        version: PROTOCOL_VERSION,
        sequence: 1n,
        root: {
            id: "root",
            kind: NodeKind.root,
            props: makeProps({ title: V.str("Test") }),
            children: extraRootChildren,
            events: [],
        },
        effects,
    };
}

test("decodes and round-trips every golden frame byte-for-byte", () => {
    const index = readGoldenIndex();
    assert.ok(index.length >= 50, `expected golden corpus, got ${index.length}`);
    for (const entry of index) {
        const raw = new Uint8Array(fs.readFileSync(path.join(GOLDEN_DIR, entry.file)));
        const frame = decodeFrame(raw);
        assert.equal(frame.version, PROTOCOL_VERSION, entry.file);
        assert.equal(frame.root.id, "root", entry.file);
        assert.equal(frame.root.kind, NodeKind.root, entry.file);
        const reencoded = encodeFrame(frame, { sortKeys: false });
        assert.deepEqual(reencoded, raw, `round-trip mismatch for ${entry.file}`);
    }
});

test("golden frames satisfy scenario expectations and secret redaction", () => {
    const index = readGoldenIndex();
    const scenarioFiles = fs.readdirSync(SCENARIOS_DIR).filter((f) => f.endsWith(".json")).sort();
    for (const sf of scenarioFiles) {
        const scenario = JSON.parse(fs.readFileSync(path.join(SCENARIOS_DIR, sf), "utf8"));
        const entries = index.filter((e) => e.scenario === scenario.name).sort((a, b) => a.step - b.step);
        assert.equal(entries.length, scenario.steps.length, `${scenario.name} step count`);
        for (const entry of entries) {
            const raw = new Uint8Array(fs.readFileSync(path.join(GOLDEN_DIR, entry.file)));
            const frame = decodeFrame(raw);
            const expect = scenario.steps[entry.step].expect ?? {};
            const dump = dumpFrameJson(frame);
            if (expect.exists) {
                for (const id of expect.exists) assert.ok(findNode(frame.root, id), `${entry.file} missing ${id}`);
            }
            if (expect.absent) {
                for (const id of expect.absent) assert.equal(findNode(frame.root, id), undefined, `${entry.file} unexpected ${id}`);
            }
            if (expect.effects) {
                assert.deepEqual(frame.effects.map((e) => e.kind), expect.effects.map((e) => e.type), `${entry.file} effects`);
            }
            if (expect.node) {
                const node = findNode(frame.root, expect.node.id);
                assert.ok(node, `${entry.file} missing node ${expect.node.id}`);
                if (expect.node.rows_len !== undefined) {
                    assert.equal((propTable(node.props, "rows") ?? []).length, expect.node.rows_len, `${entry.file} rows_len`);
                }
            }
            if (expect.json_contains) {
                for (const needle of expect.json_contains) assert.ok(dump.includes(needle), `${entry.file} missing ${needle}`);
            }
            if (expect.json_not_contains) {
                for (const needle of expect.json_not_contains) assert.ok(!dump.includes(needle), `${entry.file} leaked ${needle}`);
            }
        }
    }
});

test("encodes host info and events deterministically and rejects bad UTF-8 or truncation", () => {
    const hostBytes = encodeHostInfo(makeHostInfo({ platform: PLATFORM_WEB, locale: "th-TH", appearance: "dark" }));
    const hostProps = decodeProps(hostBytes);
    assert.equal(propStr(hostProps, "platform"), "web");
    assert.equal(propStr(hostProps, "locale"), "th-TH");
    assert.equal(propStr(hostProps, "appearance"), "dark");
    assert.equal(propU64(hostProps, "text_scale"), 100n);

    const evBytes = encodeEvent(makeEvent.changeText("f.name", 3, "สวัสดีครับ"));
    const ev = decodeEvent(evBytes);
    assert.equal(ev.node, "f.name");
    assert.equal(propStr(ev.payload, "text"), "สวัสดีครับ");
    assert.equal(propU64(ev.payload, "revision"), 3n);

    assert.throws(() => decodeEvent(encodeEvent(makeEvent.debugTrap())), /unknown event tag/);

    const valid = new Uint8Array(fs.readFileSync(path.join(GOLDEN_DIR, "form_edit.0.bin")));
    assert.throws(() => decodeFrame(valid.subarray(0, valid.length - 1)), /truncated/);
    assert.throws(() => decodeProps(new Uint8Array([1, 0, 0, 0, 2, 0, 0, 0, 0xc0, 0xaf, 1, 0])), /invalid UTF-8/);
});

test("rejects raw style props, duplicate ids, multiple modals, secure_field text, and depth/count overflow", () => {
    const rawColor = makeMinimalFrame([
        { id: "t1", kind: NodeKind.text, props: makeProps({ text: V.str("hi"), color: V.str("#fff") }), children: [], events: [] },
    ]);
    assert.throws(() => decodeFrame(encodeFrame(rawColor)), /raw style property 'color'/);

    const dupId = makeMinimalFrame([
        { id: "dup", kind: NodeKind.text, props: makeProps({ text: V.str("a") }), children: [], events: [] },
        { id: "dup", kind: NodeKind.text, props: makeProps({ text: V.str("b") }), children: [], events: [] },
    ]);
    assert.throws(() => decodeFrame(encodeFrame(dupId)), /duplicate node id/);

    const twoModals = makeMinimalFrame([
        { id: "s1", kind: NodeKind.sheet, props: makeProps({ title: V.str("One") }), children: [], events: [7] },
        { id: "s2", kind: NodeKind.sheet, props: makeProps({ title: V.str("Two") }), children: [], events: [7] },
    ]);
    assert.throws(() => decodeFrame(encodeFrame(twoModals)), /only one modal/);

    const secretText = makeMinimalFrame([
        { id: "sec", kind: NodeKind.secureField, props: makeProps({ label: V.str("Token"), revision: V.u64(1), text: V.str("leak") }), children: [], events: [2, 3] },
    ]);
    assert.throws(() => decodeFrame(encodeFrame(secretText)), /secret value must not appear/);

    let deep = { id: "leaf", kind: NodeKind.text, props: makeProps({ text: V.str("x") }), children: [], events: [] };
    for (let i = 0; i <= MAX_NODE_DEPTH; i += 1) {
        deep = { id: `n${i}`, kind: NodeKind.stack, props: makeProps({ direction: V.str("vertical") }), children: [deep], events: [] };
    }
    assert.throws(() => decodeFrame(encodeFrame(makeMinimalFrame([deep]))), /node depth exceeded/);

    const many = [];
    for (let i = 0; i < MAX_FRAME_NODES; i += 1) {
        many.push({ id: `m${i}`, kind: NodeKind.spacer, props: new Map(), children: [], events: [] });
    }
    assert.throws(() => decodeFrame(encodeFrame(makeMinimalFrame(many))), /too many nodes/);
});

test("redacts secret effect values in JSON dumps", () => {
    const props = makeProps({ key: V.str("api_token"), value: V.str("super-secret-value") });
    const redacted = dumpPropsJson(props, { redactValue: true });
    assert.ok(redacted.includes("\"<redacted>\""));
    assert.ok(!redacted.includes("super-secret-value"));

    const frame = makeMinimalFrame([], [
        {
            requestId: 1n,
            kind: "secret.set",
            timeoutMs: 5000n,
            scope: "screen.form",
            payload: props,
        },
    ]);
    const dumped = dumpFrameJson(frame);
    assert.ok(dumped.includes("\"<redacted>\""));
    assert.ok(!dumped.includes("super-secret-value"));
});

test("FieldSyncModel handles Thai IME composition deferral, stale echo drop, and secure clear", () => {
    const model = new FieldSyncModel("ก", 1n);
    assert.equal(model.applyCoreText("stale", 1n), "ignored");
    assert.equal(model.text, "ก");

    model.beginComposition();
    assert.equal(model.localEdit("ก้"), null);
    assert.equal(model.applyCoreText("server-reset", 5n), "deferred");
    assert.equal(model.text, "ก้");

    const ended = model.endComposition("ก้อง");
    assert.equal(ended.kind, "change");
    assert.equal(ended.change.text, "ก้อง");
    assert.equal(ended.change.revision, 6n);

    const cancelModel = new FieldSyncModel("a", 1n);
    cancelModel.beginComposition();
    cancelModel.applyCoreText("from-core", 3n);
    const cancelled = cancelModel.endComposition(null);
    assert.deepEqual(cancelled, { kind: "noChange", adoptText: "from-core" });
    assert.equal(cancelModel.revision, 3n);

    const secureModel = new FieldSyncModel("temp", 1n);
    assert.equal(secureModel.applyCoreSecureRevision(1n), "ignored");
    assert.equal(secureModel.applyCoreSecureRevision(2n), "applied");
    assert.equal(secureModel.text, "");
});

test("Reconciler drops stale sequences and resets; RecoveryPolicy restores then quarantines", () => {
    const reconciler = new Reconciler();
    const f1 = makeMinimalFrame();
    const r1 = reconciler.apply(f1);
    assert.equal(r1.accepted, true);
    assert.equal(reconciler.apply(f1).stale, true);

    reconciler.reset();
    assert.equal(reconciler.apply(f1).accepted, true);

    const snap = Uint8Array.of(1, 2, 3);
    const policy = new RecoveryPolicy(snap, 4);
    assert.deepEqual(policy.noteTrap(), { action: "restore", snapshot: snap });
    assert.deepEqual(policy.noteTrap(), { action: "startClean", badSnapshot: snap });
    assert.equal(policy.exhausted, false);
    policy.noteTrap();
    policy.noteTrap();
    assert.equal(policy.exhausted, true);

    const store = new MemorySnapshotStore();
    store.save(snap);
    store.saveBadSnapshot(snap);
    assert.deepEqual(store.load(), snap);
    assert.deepEqual(store.badSnapshot, snap);
});

test("EffectExecutor enforces allowlist, duplicates, timeout, scope cancel, HTTPS-only, and secret refusal", async () => {
    const results = [];
    const diagnostics = [];
    const registry = new EffectRegistry();
    registry.register("slow", {
        start(_eff, finish) {
            const t = setTimeout(() => finish({ status: "success", result: new Map() }), 500);
            return { cancel: () => clearTimeout(t) };
        },
    });
    const executor = new EffectExecutor({
        registry,
        emitResult: (ev) => results.push(ev),
        emitDiagnostic: (msg) => diagnostics.push(msg),
    });

    executor.submit({ requestId: 1n, kind: "unknown.op", timeoutMs: 100n, scope: "app", payload: new Map() });
    assert.equal(results.length, 1);
    assert.equal(propStr(results[0].payload, "status"), "failure");
    assert.ok(diagnostics[0].includes("unknown.op"));

    executor.submit({ requestId: 2n, kind: "slow", timeoutMs: 20n, scope: "screen.net", payload: new Map() });
    executor.submit({ requestId: 2n, kind: "slow", timeoutMs: 20n, scope: "screen.net", payload: new Map() });
    await new Promise((r) => setTimeout(r, 60));
    assert.equal(results.filter((ev) => propU64(ev.payload, "request_id") === 2n).length, 1);
    assert.equal(propStr(results.find((ev) => propU64(ev.payload, "request_id") === 2n).payload, "status"), "timeout");

    executor.submit({ requestId: 3n, kind: "slow", timeoutMs: 5000n, scope: "screen.net", payload: new Map() });
    executor.cancelScopes(new Set(["app"]));
    assert.equal(propStr(results.find((ev) => propU64(ev.payload, "request_id") === 3n).payload, "status"), "cancelled");

    const httpHandler = createHttpRequestHandler({
        fetchImpl: async () => new Response("ok", { status: 200 }),
    });
    const httpOutcome = await new Promise((resolve) => {
        httpHandler.start({ payload: makeProps({ url: V.str("http://example.com/"), method: V.str("GET") }) }, resolve);
    });
    assert.equal(httpOutcome.status, "failure");
    assert.match(propStr(httpOutcome.result, "message"), /HTTPS/);

    const storage = makeMemoryStorage();
    const storageHandler = createStorageHandlers({ storage });
    const setRes = await new Promise((resolve) => {
        storageHandler.start({ kind: "storage.set", payload: makeProps({ key: V.str("profile"), value: V.str("ada") }) }, resolve);
    });
    assert.equal(setRes.status, "success");
    assert.equal(storage.dump().get("serum.profile"), "ada");

    const secretHandler = createSecretHandlers();
    const secRes = await new Promise((resolve) => {
        secretHandler.start({ kind: "secret.set", payload: makeProps({ key: V.str("api_token"), value: V.str("tok") }) }, resolve);
    });
    assert.equal(secRes.status, "failure");
    assert.match(propStr(secRes.result, "message"), /refuses persistent plaintext/);
    assert.equal(storage.dump().has("serum.api_token"), false);
});

test("WasmCoreSession reports missing allocator and missing custom view honestly", () => {
    const memory = new WebAssembly.Memory({ initial: 1 });
    const baseExports = {
        memory,
        serum_protocol_version: () => 1,
        serum_app_manifest: () => 0,
        serum_create: () => 1n,
        serum_dispatch: () => 0,
        serum_snapshot: () => 0,
        serum_inspect: () => 0,
        serum_release: () => {},
        serum_destroy: () => {},
    };
    assert.throws(
        () => new WasmCoreSession({ exports: baseExports, host: makeHostInfo() }),
        /does not export 'blood_alloc', 'serum_alloc', or 'malloc'/
    );

    const manifestBytes = encodeProps(makeProps({
        name: V.str("Demo"),
        protocol: V.u64(1),
        snapshot_version: V.u64(2),
        custom_views: V.strList(["reference.status"]),
        custom_effects: V.strList(["reference.attention"]),
        builtin_effects: V.strList([]),
    }));
    const withAlloc = {
        ...baseExports,
        blood_alloc: () => 16,
        blood_free: () => {},
        __blood_last_trap_ptr: () => 0,
        serum_app_manifest: (outLenPtr) => {
            new Uint8Array(memory.buffer).set(manifestBytes, 64);
            new DataView(memory.buffer).setBigUint64(outLenPtr, BigInt(manifestBytes.length), true);
            return 64;
        },
    };
    assert.throws(
        () => new WasmCoreSession({
            exports: withAlloc,
            host: makeHostInfo(),
            registeredViews: new Set(),
            registeredEffects: new Set(["reference.attention"]),
        }),
        /Missing custom view 'reference.status' for platform web/
    );
});

test("live WASM end-to-end session executes create, start, dispatch, snapshot, inspect, trap, and destroy", async (t) => {
    if (!fs.existsSync(REAL_WASM_PATH)) {
        t.skip(`${REAL_WASM_PATH} not present`);
        return;
    }
    const bytes = fs.readFileSync(REAL_WASM_PATH);
    const wasmModule = await WebAssembly.compile(bytes);
    const registry = makeWebRegistry({ storage: makeMemoryStorage(), fetchImpl: async () => new Response("ok", { status: 200 }) });
    const exports = await instantiateWasmModule(wasmModule);
    const session = new WasmCoreSession({
        exports,
        host: makeHostInfo({ platform: PLATFORM_WEB, locale: "en-US", appearance: "light" }),
        registeredViews: new Set(["reference.status"]),
        registeredEffects: registry.kinds,
    });
    assert.equal(session.manifest.name, "Serum Reference");
    const first = await session.dispatch(makeEvent.lifecycle("start"));
    assert.equal(first.sequence, 1n);
    assert.ok(findNode(first.root, "f.name"));

    const edited = await session.dispatch(makeEvent.changeText("f.name", 1, "Ada จากเว็บ"));
    assert.equal(edited.sequence, 2n);
    assert.equal(propStr(findNode(edited.root, "f.name").props, "text"), "Ada จากเว็บ");

    const snap = await session.snapshot();
    assert.ok(snap.length > 8);
    assert.equal(new TextDecoder().decode(snap.subarray(0, 6)), "SRSNAP");

    const inspectJson = await session.inspect();
    assert.ok(inspectJson.includes("Serum Reference"));
    assert.ok(inspectJson.includes("Ada จากเว็บ"));

    await assert.rejects(() => session.dispatch(makeEvent.debugTrap()), /trap/i);
    await session.destroy();

    const restoredExports = await instantiateWasmModule(wasmModule);
    const restored = new WasmCoreSession({
        exports: restoredExports,
        host: makeHostInfo({ platform: PLATFORM_WEB }),
        savedSnapshot: snap,
        registeredViews: new Set(["reference.status"]),
        registeredEffects: registry.kinds,
    });
    const resumed = await restored.dispatch(makeEvent.lifecycle("resume"));
    assert.equal(resumed.sequence, 1n);
    assert.equal(propStr(findNode(resumed.root, "f.name").props, "text"), "Ada จากเว็บ");
    await restored.destroy();
});
