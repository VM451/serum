import { decodeFrame, decodeProps, encodeEvent, encodeHostInfo } from "./codec.js";
import {
    PLATFORM_WEB,
    PROTOCOL_VERSION,
    CoreError,
    DecodeError,
    propStr,
    propStrs,
    propU64,
} from "./protocol.js";

const REQUIRED_EXPORTS = [
    "serum_protocol_version",
    "serum_app_manifest",
    "serum_create",
    "serum_dispatch",
    "serum_snapshot",
    "serum_inspect",
    "serum_release",
    "serum_destroy",
];

const trapDecoder = new TextDecoder("utf-8", { fatal: false });

function readCString(memory, ptr, maxBytes = 4096) {
    if (!ptr) return "no trap message";
    const view = new Uint8Array(memory.buffer);
    const start = ptr >>> 0;
    let end = start;
    while (end < view.length && end - start < maxBytes && view[end] !== 0) end += 1;
    return trapDecoder.decode(view.subarray(start, end)) || "no trap message";
}

function detectAllocator(exports) {
    if (typeof exports.blood_alloc === "function" && typeof exports.blood_free === "function") {
        return {
            kind: "blood_alloc",
            alloc: (size, align = 16) => exports.blood_alloc(size, align) >>> 0,
            free: (ptr, size) => exports.blood_free(ptr >>> 0, size),
        };
    }
    if (typeof exports.serum_alloc === "function") {
        return {
            kind: "serum_alloc",
            alloc: (size) => exports.serum_alloc(size) >>> 0,
            free: (ptr, size) => {
                if (typeof exports.serum_dealloc === "function") exports.serum_dealloc(ptr >>> 0, size);
                else if (typeof exports.serum_release === "function") exports.serum_release(ptr >>> 0);
            },
        };
    }
    if (typeof exports.malloc === "function") {
        return {
            kind: "malloc",
            alloc: (size) => exports.malloc(size) >>> 0,
            free: (ptr) => {
                if (typeof exports.free === "function") exports.free(ptr >>> 0);
                else if (typeof exports.serum_release === "function") exports.serum_release(ptr >>> 0);
            },
        };
    }
    throw new CoreError(
        "MissingAllocator",
        "WASM module does not export 'blood_alloc', 'serum_alloc', or 'malloc'; cannot allocate host-to-wasm input buffers."
    );
}

function validateExports(exports) {
    if (!exports || !(exports.memory instanceof WebAssembly.Memory)) {
        throw new CoreError("MissingExport", "WASM module must export linear 'memory'.");
    }
    for (const name of REQUIRED_EXPORTS) {
        if (typeof exports[name] !== "function") {
            throw new CoreError("MissingExport", `WASM module is missing required export '${name}'.`);
        }
    }
}

export async function loadWasmModule(url, fetchImpl = globalThis.fetch) {
    const response = await fetchImpl(url);
    if (!response.ok) {
        throw new CoreError(
            "WasmLoadFailed",
            `Could not load '${url}' (HTTP ${response.status}). Run adapters/web/build-core.sh and serve adapters/web over HTTP.`
        );
    }
    const contentType = response.headers?.get?.("content-type") ?? "";
    if (typeof WebAssembly.compileStreaming === "function" && contentType.includes("application/wasm")) {
        return WebAssembly.compileStreaming(response);
    }
    const bytes = await response.arrayBuffer();
    return WebAssembly.compile(bytes);
}

export async function instantiateWasmModule(wasmModule, imports = {}) {
    const instance = await WebAssembly.instantiate(wasmModule, imports);
    return instance.exports;
}

/**
 * Owns one instantiated Blood WASM module and Serum handle.
 * Per Blood FFI rules, after a trap the WASM instance must be discarded and
 * re-instantiated from the compiled WebAssembly.Module.
 */
export class WasmCoreSession {
    constructor({ exports, host, savedSnapshot = null, registeredViews = null, registeredEffects = null }) {
        validateExports(exports);
        this.exports = exports;
        this.allocator = detectAllocator(exports);
        this.host = host;
        this.handle = 0n;
        this.closed = false;
        this.wedged = false;
        this.queue = Promise.resolve();
        this.ctorsCalled = false;

        this.callCtors();
        this.threadEnter();
        try {
            const version = this.exports.serum_protocol_version() >>> 0;
            this.checkTrap("serum_protocol_version");
            if (version !== PROTOCOL_VERSION) {
                throw new CoreError(
                    "ProtocolMismatch",
                    `Serum protocol mismatch: host expects ${PROTOCOL_VERSION}, core WASM reports ${version}.`
                );
            }

            const manifest = this.readManifest();
            if (manifest.protocolVersion !== BigInt(PROTOCOL_VERSION)) {
                throw new CoreError(
                    "ProtocolMismatch",
                    `Serum manifest protocol mismatch: host expects ${PROTOCOL_VERSION}, core reports ${manifest.protocolVersion}.`
                );
            }
            if (registeredViews) {
                for (const viewName of manifest.customViews) {
                    if (!registeredViews.has(viewName)) {
                        throw new CoreError(
                            "MissingCustomView",
                            `Missing custom view '${viewName}' for platform ${PLATFORM_WEB}. Refusing to start.`
                        );
                    }
                }
            }
            if (registeredEffects) {
                for (const effectName of manifest.customEffects) {
                    if (!registeredEffects.has(effectName)) {
                        throw new CoreError(
                            "MissingCustomEffect",
                            `Missing custom effect '${effectName}' for platform ${PLATFORM_WEB}. Refusing to start.`
                        );
                    }
                }
            }
            this.manifest = manifest;

            const hostBytes = encodeHostInfo(host);
            const snapBytes = savedSnapshot instanceof Uint8Array ? savedSnapshot : new Uint8Array(0);
            const hostBuf = this.writeInput(hostBytes);
            const snapBuf = this.writeInput(snapBytes);
            let created;
            try {
                try {
                    created = BigInt(this.exports.serum_create(hostBuf.ptr, hostBuf.len, snapBuf.ptr, snapBuf.len));
                } catch (err) {
                    this.wedged = true;
                    throw new CoreError("Trap", `Serum core WASM trap during serum_create: ${err?.message ?? err}`, {
                        during: "serum_create",
                        cause: err,
                    });
                }
                this.checkTrap("serum_create");
            } finally {
                if (!this.wedged) {
                    this.freeInput(snapBuf);
                    this.freeInput(hostBuf);
                }
            }
            if (created === 0n) {
                throw new CoreError("CreateFailed", "Serum core refused to create an app instance.");
            }
            this.handle = created;
        } finally {
            if (!this.wedged) this.threadLeave();
        }
    }

    static async createFromModule({ wasmModule, host, savedSnapshot = null, registeredViews = null, registeredEffects = null }) {
        const exports = await instantiateWasmModule(wasmModule);
        return new WasmCoreSession({ exports, host, savedSnapshot, registeredViews, registeredEffects });
    }

    get isOpen() {
        return !this.closed && !this.wedged && this.handle !== 0n;
    }

    callCtors() {
        if (this.ctorsCalled) return;
        this.ctorsCalled = true;
        if (typeof this.exports.__wasm_call_ctors === "function") {
            this.exports.__wasm_call_ctors();
        }
    }

    threadEnter() {
        if (typeof this.exports.blood_thread_enter === "function") {
            const rc = this.exports.blood_thread_enter();
            if (rc !== 0) {
                throw new CoreError("ThreadRejected", `Blood runtime rejected the host thread (code ${rc}).`);
            }
        }
    }

    threadLeave() {
        if (typeof this.exports.blood_thread_leave === "function") {
            this.exports.blood_thread_leave();
        }
    }

    checkTrap(during) {
        if (typeof this.exports.__blood_last_trap_ptr === "function") {
            const trapPtr = this.exports.__blood_last_trap_ptr() >>> 0;
            if (trapPtr !== 0) {
                const dv = new DataView(this.exports.memory.buffer);
                const code = dv.getInt32(trapPtr, true);
                if (code !== 0) {
                    this.wedged = true;
                    throw new CoreError("Trap", `Serum core trap during ${during}: code ${code}.`, { code, during });
                }
            }
            return;
        }
        if (typeof this.exports.blood_last_trap_code === "function") {
            const code = this.exports.blood_last_trap_code();
            if (code !== 0) {
                this.wedged = true;
                const msgPtr = typeof this.exports.blood_last_trap_msg === "function" ? this.exports.blood_last_trap_msg() : 0;
                const message = readCString(this.exports.memory, msgPtr);
                throw new CoreError("Trap", `Serum core trap during ${during}: code ${code}: ${message}`, { code, during });
            }
        }
    }

    writeInput(bytes) {
        if (!bytes || bytes.length === 0) return { ptr: 0, len: 0 };
        const ptr = this.allocator.alloc(bytes.length, 16);
        if (!ptr) {
            throw new CoreError("OutOfMemory", `WASM allocator '${this.allocator.kind}' returned 0 for ${bytes.length} bytes.`);
        }
        new Uint8Array(this.exports.memory.buffer).set(bytes, ptr);
        return { ptr, len: bytes.length };
    }

    freeInput(buf) {
        if (buf.ptr && buf.len > 0) this.allocator.free(buf.ptr, buf.len);
    }

    callWithOutBuffer(during, invoke) {
        const outLenBuf = { ptr: this.allocator.alloc(8, 8), len: 8 };
        if (!outLenBuf.ptr) {
            throw new CoreError("OutOfMemory", `WASM allocator '${this.allocator.kind}' returned 0 for out_len slot.`);
        }
        new DataView(this.exports.memory.buffer).setBigUint64(outLenBuf.ptr, 0n, true);
        let ptr = 0;
        let outLen = 0n;
        try {
            try {
                ptr = invoke(outLenBuf.ptr) >>> 0;
            } catch (err) {
                this.wedged = true;
                let code = 0;
                try {
                    if (typeof this.exports.__blood_last_trap_ptr === "function") {
                        const tp = this.exports.__blood_last_trap_ptr() >>> 0;
                        if (tp !== 0) code = new DataView(this.exports.memory.buffer).getInt32(tp, true);
                    }
                } catch { /* Instance memory may already be unreadable after trap. */ }
                throw new CoreError("Trap", `Serum core WASM trap during ${during}: code ${code} (${err?.message ?? err})`, {
                    code,
                    during,
                    cause: err,
                });
            }
            this.checkTrap(during);
            if (!ptr) return null;
            outLen = new DataView(this.exports.memory.buffer).getBigUint64(outLenBuf.ptr, true);
            const lenNum = Number(outLen);
            if (!Number.isSafeInteger(lenNum) || lenNum < 0) {
                throw new CoreError("BadBufferLength", `${during} returned invalid length ${outLen}.`);
            }
            const copy = new Uint8Array(lenNum);
            if (lenNum > 0) {
                copy.set(new Uint8Array(this.exports.memory.buffer, ptr, lenNum));
            }
            return copy;
        } finally {
            if (!this.wedged) {
                if (ptr) this.exports.serum_release(ptr);
                this.freeInput(outLenBuf);
            }
        }
    }

    readManifest() {
        const bytes = this.callWithOutBuffer("serum_app_manifest", (outLenPtr) => this.exports.serum_app_manifest(outLenPtr));
        if (!bytes) throw new CoreError("InvalidManifest", "serum_app_manifest returned NULL.");
        let props;
        try {
            props = decodeProps(bytes);
        } catch (err) {
            throw new CoreError("InvalidManifest", `Manifest bytes are invalid: ${err.message}`);
        }
        const name = propStr(props, "name");
        const protocolVersion = propU64(props, "protocol");
        const snapshotVersion = propU64(props, "snapshot_version");
        if (!name || protocolVersion === undefined || snapshotVersion === undefined) {
            throw new CoreError("InvalidManifest", "Manifest is missing required fields (name, protocol, snapshot_version).");
        }
        if (snapshotVersion < 1n || snapshotVersion > 65535n) {
            throw new CoreError("InvalidManifest", `Invalid snapshot_version ${snapshotVersion}.`);
        }
        return {
            name,
            protocolVersion,
            snapshotVersion,
            customViews: propStrs(props, "custom_views") ?? [],
            customEffects: propStrs(props, "custom_effects") ?? [],
            builtinEffects: propStrs(props, "builtin_effects") ?? [],
        };
    }

    enqueue(work) {
        const next = this.queue.then(work, work);
        this.queue = next.then(() => undefined, () => undefined);
        return next;
    }

    dispatchSync(event) {
        if (!this.isOpen) throw new CoreError("Closed", "Serum core instance is closed.");
        this.threadEnter();
        try {
            const eventBytes = encodeEvent(event);
            const evBuf = this.writeInput(eventBytes);
            let frameBytes;
            try {
                frameBytes = this.callWithOutBuffer("serum_dispatch", (outLenPtr) =>
                    this.exports.serum_dispatch(this.handle, evBuf.ptr, evBuf.len, outLenPtr)
                );
            } finally {
                if (!this.wedged) this.freeInput(evBuf);
            }
            if (!frameBytes) throw new CoreError("InvalidEvent", "Serum core rejected the event.");
            try {
                return decodeFrame(frameBytes);
            } catch (err) {
                if (err instanceof DecodeError) throw new CoreError("BadFrame", err.message, { decodeError: err });
                throw err;
            }
        } finally {
            if (!this.wedged) this.threadLeave();
        }
    }

    snapshotSync() {
        if (!this.isOpen) throw new CoreError("Closed", "Serum core instance is closed.");
        this.threadEnter();
        try {
            const bytes = this.callWithOutBuffer("serum_snapshot", (outLenPtr) =>
                this.exports.serum_snapshot(this.handle, outLenPtr)
            );
            if (!bytes) throw new CoreError("SnapshotFailed", "Serum core could not produce a snapshot.");
            return bytes;
        } finally {
            if (!this.wedged) this.threadLeave();
        }
    }

    inspectSync() {
        if (!this.isOpen) throw new CoreError("Closed", "Serum core instance is closed.");
        this.threadEnter();
        try {
            const bytes = this.callWithOutBuffer("serum_inspect", (outLenPtr) =>
                this.exports.serum_inspect(this.handle, outLenPtr)
            );
            if (!bytes) throw new CoreError("InspectFailed", "Serum core could not produce the JSON tree dump.");
            return new TextDecoder("utf-8", { fatal: false }).decode(bytes);
        } finally {
            if (!this.wedged) this.threadLeave();
        }
    }

    dispatch(event) { return this.enqueue(() => this.dispatchSync(event)); }
    snapshot() { return this.enqueue(() => this.snapshotSync()); }
    inspect() { return this.enqueue(() => this.inspectSync()); }

    destroySync() {
        if (this.closed) return;
        const wasWedged = this.wedged;
        const h = this.handle;
        this.closed = true;
        this.handle = 0n;
        if (!wasWedged && h !== 0n) {
            this.threadEnter();
            try {
                this.exports.serum_destroy(h);
                this.checkTrap("serum_destroy");
            } catch {
                // Closing an instance must remain safe and idempotent.
            } finally {
                if (!this.wedged) this.threadLeave();
            }
        }
    }

    destroy() { return this.enqueue(() => this.destroySync()); }
}
