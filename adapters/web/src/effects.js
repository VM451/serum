import {
    EFFECT_HTTP_REQUEST,
    EFFECT_SECRET_DELETE,
    EFFECT_SECRET_GET,
    EFFECT_SECRET_SET,
    EFFECT_STORAGE_GET,
    EFFECT_STORAGE_REMOVE,
    EFFECT_STORAGE_SET,
    PLATFORM_WEB,
    V,
    makeEvent,
    makeProps,
    propStr,
} from "./protocol.js";

const ALLOWED_HTTP_METHODS = new Set(["GET", "POST", "PUT", "PATCH", "DELETE"]);
const SECRET_REFUSAL_MESSAGE =
    "Web adapter refuses persistent plaintext secret storage; configure a server-backed or WebCrypto vault.";

export function successOutcome(result = new Map()) {
    return { status: "success", result: makeProps(result) };
}

export function failureOutcome(message) {
    return { status: "failure", result: makeProps({ message: V.str(message) }) };
}

export class EffectRegistry {
    constructor() {
        this.handlers = new Map();
    }

    register(kind, handler) {
        if (this.handlers.has(kind)) {
            throw new Error(`Effect handler '${kind}' is already registered.`);
        }
        this.handlers.set(kind, handler);
        return this;
    }

    handler(kind) {
        return this.handlers.get(kind);
    }

    has(kind) {
        return this.handlers.has(kind);
    }

    get kinds() {
        return new Set(this.handlers.keys());
    }
}

export class EffectExecutor {
    constructor({ registry, emitResult, emitDiagnostic = () => {}, setTimeoutFn = setTimeout, clearTimeoutFn = clearTimeout }) {
        this.registry = registry;
        this.emitResult = emitResult;
        this.emitDiagnostic = emitDiagnostic;
        this.setTimeoutFn = setTimeoutFn;
        this.clearTimeoutFn = clearTimeoutFn;
        this.slots = new Map();
        this.completedIds = new Set();
    }

    get activeCount() {
        return this.slots.size;
    }

    isActive(requestId) {
        return this.slots.has(requestId);
    }

    submit(effect) {
        if (this.slots.has(effect.requestId) || this.completedIds.has(effect.requestId)) {
            this.emitDiagnostic(`Duplicate effect request_id ${effect.requestId} ignored for '${effect.kind}'.`);
            return;
        }
        const handler = this.registry.handler(effect.kind);
        if (!handler) {
            this.emitDiagnostic(`Unsupported effect '${effect.kind}' is not in the host allowlist for platform ${PLATFORM_WEB}.`);
            this.emitResult(
                makeEvent.effectResult(
                    effect.requestId,
                    "failure",
                    makeProps({ message: V.str(`Unsupported effect '${effect.kind}' on ${PLATFORM_WEB}.`) })
                )
            );
            return;
        }

        const slot = { effect, finished: false, task: null, timeoutId: null };
        this.slots.set(effect.requestId, slot);

        const timeoutMs = Number(effect.timeoutMs);
        slot.timeoutId = this.setTimeoutFn(() => {
            this.finish(effect.requestId, { status: "timeout", result: new Map() });
        }, timeoutMs);

        let task = null;
        try {
            task = handler.start(effect, (outcome) => {
                this.finish(effect.requestId, outcome);
            });
        } catch (err) {
            this.finish(effect.requestId, failureOutcome(err?.message ?? String(err)));
            return;
        }

        if (!slot.finished) {
            slot.task = task ?? null;
        } else if (task && typeof task.cancel === "function") {
            task.cancel();
        }
    }

    finish(requestId, outcome) {
        const slot = this.slots.get(requestId);
        if (!slot || slot.finished) return;
        slot.finished = true;
        this.slots.delete(requestId);
        this.completedIds.add(requestId);
        if (slot.timeoutId !== null) this.clearTimeoutFn(slot.timeoutId);
        if (slot.task && typeof slot.task.cancel === "function") {
            try { slot.task.cancel(); } catch { /* Cancellation cleanup errors must not suppress result delivery. */ }
        }
        this.emitResult(makeEvent.effectResult(slot.effect.requestId, outcome.status, outcome.result ?? new Map()));
    }

    cancelScopes(aliveScopes) {
        const toCancel = [];
        for (const [id, slot] of this.slots.entries()) {
            if (!aliveScopes.has(slot.effect.scope)) toCancel.push(id);
        }
        for (const id of toCancel) {
            this.finish(id, { status: "cancelled", result: new Map() });
        }
    }

    cancelAll() {
        const toCancel = Array.from(this.slots.keys());
        for (const id of toCancel) {
            this.finish(id, { status: "cancelled", result: new Map() });
        }
    }
}

export function createHttpRequestHandler({ fetchImpl = globalThis.fetch } = {}) {
    return {
        start(effect, finish) {
            const rawUrl = propStr(effect.payload, "url") ?? "";
            let parsed;
            try {
                parsed = new URL(rawUrl);
            } catch {
                finish(failureOutcome("Invalid HTTPS URL."));
                return null;
            }
            if (parsed.protocol !== "https:") {
                finish(failureOutcome("Only HTTPS URLs are allowed."));
                return null;
            }
            const method = (propStr(effect.payload, "method") ?? "GET").toUpperCase();
            if (!ALLOWED_HTTP_METHODS.has(method)) {
                finish(failureOutcome(`HTTP method '${method}' is not allowed.`));
                return null;
            }
            if (typeof fetchImpl !== "function") {
                finish(failureOutcome("Fetch API is unavailable in this environment."));
                return null;
            }

            const controller = new AbortController();
            const body = propStr(effect.payload, "body");
            const init = { method, redirect: "manual", signal: controller.signal };
            if (body !== undefined && method !== "GET") init.body = body;

            fetchImpl(parsed.toString(), init)
                .then(async (response) => {
                    if (response.type === "opaqueredirect" || (response.status >= 300 && response.status < 400)) {
                        finish(failureOutcome("HTTPS redirect blocked by manual redirect policy."));
                        return;
                    }
                    const buffer = await response.arrayBuffer();
                    if (response.status >= 200 && response.status < 300) {
                        finish(successOutcome({ status: V.u64(response.status), bytes: V.u64(buffer.byteLength) }));
                    } else {
                        finish(failureOutcome(`HTTP status ${response.status}`));
                    }
                })
                .catch((err) => {
                    if (err?.name === "AbortError") {
                        finish({ status: "cancelled", result: new Map() });
                    } else {
                        finish(failureOutcome(err?.message ?? String(err)));
                    }
                });

            return { cancel: () => controller.abort() };
        },
    };
}

export function createStorageHandlers({ storage = globalThis.localStorage, prefix = "serum." } = {}) {
    const start = (effect, finish) => {
        const key = propStr(effect.payload, "key") ?? "";
        if (!key) {
            finish(failureOutcome("Storage key is missing."));
            return null;
        }
        if (!storage) {
            finish(failureOutcome("localStorage is unavailable."));
            return null;
        }
        const fullKey = `${prefix}${key}`;
        try {
            if (effect.kind === EFFECT_STORAGE_GET) {
                const value = storage.getItem(fullKey);
                if (value === null) finish(failureOutcome(`No value for key '${key}'.`));
                else finish(successOutcome({ value: V.str(value) }));
            } else if (effect.kind === EFFECT_STORAGE_SET) {
                storage.setItem(fullKey, propStr(effect.payload, "value") ?? "");
                finish(successOutcome());
            } else if (effect.kind === EFFECT_STORAGE_REMOVE) {
                storage.removeItem(fullKey);
                finish(successOutcome());
            } else {
                finish(failureOutcome(`Unsupported storage effect '${effect.kind}'.`));
            }
        } catch (err) {
            finish(failureOutcome(err?.message ?? String(err)));
        }
        return null;
    };
    return { start };
}

export function createSecretHandlers() {
    return {
        start(_effect, finish) {
            finish(failureOutcome(SECRET_REFUSAL_MESSAGE));
            return null;
        },
    };
}

export function createAttentionHandler({ announce = () => {} } = {}) {
    return {
        start(_effect, finish) {
            try {
                announce("Attention requested by Serum app.");
                finish(successOutcome());
            } catch (err) {
                finish(failureOutcome(err?.message ?? String(err)));
            }
            return null;
        },
    };
}

export function makeWebRegistry({ fetchImpl, storage, announce } = {}) {
    const registry = new EffectRegistry();
    registry.register(EFFECT_HTTP_REQUEST, createHttpRequestHandler({ fetchImpl }));
    const storageHandler = createStorageHandlers({ storage });
    registry.register(EFFECT_STORAGE_GET, storageHandler);
    registry.register(EFFECT_STORAGE_SET, storageHandler);
    registry.register(EFFECT_STORAGE_REMOVE, storageHandler);
    const secretHandler = createSecretHandlers();
    registry.register(EFFECT_SECRET_GET, secretHandler);
    registry.register(EFFECT_SECRET_SET, secretHandler);
    registry.register(EFFECT_SECRET_DELETE, secretHandler);
    registry.register("reference.attention", createAttentionHandler({ announce }));
    return registry;
}
