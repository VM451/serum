import { EffectExecutor, makeWebRegistry } from "./effects.js";
import { FieldSyncModel } from "./field_sync.js";
import {
    MAX_RECOVERY_ATTEMPTS,
    NodeKind,
    PLATFORM_WEB,
    WATCHDOG_MS,
    V,
    aliveScopes,
    makeEvent,
    makeHostInfo,
    propStr,
    propU64,
} from "./protocol.js";
import { LocalStorageSnapshotStore, Reconciler, RecoveryPolicy } from "./recovery.js";
import { WebRenderer } from "./renderer.js";
import { WasmCoreSession, loadWasmModule } from "./session.js";

const CUSTOM_VIEWS = new Set(["reference.status"]);

class WebAppController {
    constructor() {
        this.rootEl = document.getElementById("app");
        this.headerEl = document.getElementById("app-header");
        this.bannerEl = document.getElementById("app-banner");
        this.attentionEl = document.getElementById("app-attention");
        this.snapshotStore = new LocalStorageSnapshotStore();
        this.policy = new RecoveryPolicy(this.snapshotStore.load(), MAX_RECOVERY_ATTEMPTS);
        this.reconciler = new Reconciler();
        this.fields = new Map();
        this.pendingEvents = [];
        this.draining = false;
        this.notification = null;
        this.busy = false;
        this.persistTimer = null;
        this.pendingPersist = null;
        this.wasmModule = null;
        this.session = null;

        this.renderer = new WebRenderer({
            container: this.rootEl,
            headerEl: this.headerEl,
            bannerEl: this.bannerEl,
            attentionEl: this.attentionEl,
            handlers: {
                onPress: (id) => this.submit(makeEvent.press(id)),
                onToggle: (id, checked) => this.submit(makeEvent.changeToggle(id, checked)),
                onSelect: (id, key) => this.submit(makeEvent.select(id, key)),
                onRange: (id, first, visible) => this.submit(makeEvent.range(id, first, visible)),
                onBack: (id) => this.submit(makeEvent.back(id)),
                onDialogAction: (id, key) => this.submit(makeEvent.action(id, key)),
                onDismissModal: (id) => this.submit(makeEvent.dismiss(id)),
                onDismissNotification: () => {
                    this.notification = null;
                    this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
                },
                onInspect: () => this.openInspector(),
            },
        });

        this.registry = makeWebRegistry({
            announce: (msg) => this.renderer.announceAttention(msg),
        });
        this.executor = new EffectExecutor({
            registry: this.registry,
            emitResult: (event) => this.submit(event),
            emitDiagnostic: (msg) => console.warn(`Serum [web]: ${msg}`),
        });
    }

    currentHostInfo() {
        const darkQuery = globalThis.matchMedia?.("(prefers-color-scheme: dark)");
        const motionQuery = globalThis.matchMedia?.("(prefers-reduced-motion: reduce)");
        const contrastQuery = globalThis.matchMedia?.("(prefers-contrast: more)");
        return makeHostInfo({
            platform: PLATFORM_WEB,
            locale: globalThis.navigator?.language || "en-US",
            appearance: darkQuery?.matches ? "dark" : "light",
            textScale: 100,
            reduceMotion: Boolean(motionQuery?.matches),
            highContrast: Boolean(contrastQuery?.matches),
        });
    }

    async start() {
        if (globalThis.location?.protocol === "file:") {
            this.renderer.renderStartupError(
                "WebAssembly cannot be fetched from file://. Build adapters/web/dist/serum.wasm and serve adapters/web over local HTTP (for example: python3 -m http.server 8080 -d adapters/web)."
            );
            return;
        }
        try {
            this.host = this.currentHostInfo();
            this.wasmModule = await loadWasmModule("./dist/serum.wasm");
            this.session = await WasmCoreSession.createFromModule({
                wasmModule: this.wasmModule,
                host: this.host,
                savedSnapshot: this.snapshotStore.load(),
                registeredViews: CUSTOM_VIEWS,
                registeredEffects: this.registry.kinds,
            });
            const frame = await this.session.dispatch(makeEvent.lifecycle("start"));
            await this.applyFrame(frame);
            this.bindHostListeners();
            this.ready = true;
            if (this.pendingEvents.length > 0 && !this.draining) this.drain();
        } catch (err) {
            this.renderer.renderStartupError(
                `${err?.message ?? String(err)} Build dist/serum.wasm with ./build-core.sh and serve adapters/web over HTTP.`
            );
        }
    }

    bindHostListeners() {
        const darkQuery = globalThis.matchMedia?.("(prefers-color-scheme: dark)");
        if (darkQuery?.addEventListener) {
            darkQuery.addEventListener("change", (ev) => {
                this.submit(makeEvent.lifecycle("appearance", { appearance: V.str(ev.matches ? "dark" : "light") }));
            });
        }
        document.addEventListener("visibilitychange", () => {
            if (document.visibilityState === "hidden") this.persistNow();
        });
        globalThis.addEventListener("pagehide", () => this.persistNow());
    }

    submit(event) {
        if (!this.ready) return;
        this.pendingEvents.push(event);
        if (!this.draining) this.drain();
    }

    async drain() {
        if (this.draining) return;
        this.draining = true;
        while (this.pendingEvents.length > 0) {
            const event = this.pendingEvents.shift();
            await this.process(event);
        }
        this.draining = false;
    }

    async process(event) {
        if (!this.session) return;
        let watchdogFired = false;
        const timer = globalThis.setTimeout(() => {
            watchdogFired = true;
            this.busy = true;
            console.warn(`Serum [web]: dispatch exceeded ${WATCHDOG_MS} ms for node '${event.node}'.`);
            this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
        }, WATCHDOG_MS);

        try {
            const frame = await this.session.dispatch(event);
            globalThis.clearTimeout(timer);
            if (watchdogFired) {
                this.busy = false;
                this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
            }
            await this.applyFrame(frame);
        } catch (err) {
            globalThis.clearTimeout(timer);
            this.busy = false;
            if (err?.code === "Trap") {
                console.error(`Serum [web]: core trap detected: ${err.message}`);
                await this.recoverFromTrap();
            } else if (err?.code === "BadFrame") {
                console.error(`Serum [web]: invalid frame dropped: ${err.message}`);
                this.notification = "Serum received an invalid frame and kept the last good UI.";
                this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
            } else {
                console.warn(`Serum [web]: dispatch error: ${err?.message ?? err}`);
                this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
            }
        }
    }

    async applyFrame(frame) {
        const update = this.reconciler.apply(frame);
        if (!update.accepted) return;
        this.syncFields(frame);
        this.renderer.renderFrame(frame, this.fieldContext());
        this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
        this.executor.cancelScopes(aliveScopes(frame));
        for (const effect of frame.effects) this.executor.submit(effect);
        try {
            const snap = await this.session.snapshot();
            this.policy.noteHealthy(snap);
            this.schedulePersist(snap);
        } catch (err) {
            console.warn(`Serum [web]: snapshot failed: ${err?.message ?? err}`);
        }
    }

    fieldContext() {
        return {
            getFieldText: (id) => this.fields.get(id)?.text ?? "",
            isFieldComposing: (id) => Boolean(this.fields.get(id)?.composing),
            isAnyFieldComposing: () => Array.from(this.fields.values()).some((m) => m.composing),
            onCompositionStart: (id) => {
                const model = this.ensureField(id);
                model.beginComposition();
            },
            onCompositionEnd: (id, value, committed) => {
                const model = this.ensureField(id);
                const result = model.endComposition(committed ? value : null);
                this.renderer.flushPendingRender();
                if (result.kind === "change") {
                    this.submit(makeEvent.changeText(id, result.change.revision, result.change.text));
                }
            },
            onFieldInput: (id, value) => {
                const model = this.ensureField(id);
                const change = model.localEdit(value);
                if (change) this.submit(makeEvent.changeText(id, change.revision, change.text));
            },
            onFieldSubmit: (id) => this.submit(makeEvent.submit(id)),
            onFieldFocus: (id) => this.submit(makeEvent.focus(id)),
        };
    }

    ensureField(id) {
        let model = this.fields.get(id);
        if (!model) {
            model = new FieldSyncModel();
            this.fields.set(id, model);
        }
        return model;
    }

    syncFields(frame) {
        const seen = new Set();
        const walk = (node) => {
            if (node.kind === NodeKind.textField) {
                seen.add(node.id);
                const text = propStr(node.props, "text") ?? "";
                const rev = propU64(node.props, "revision") ?? 0n;
                const existing = this.fields.get(node.id);
                if (existing) existing.applyCoreText(text, rev);
                else this.fields.set(node.id, new FieldSyncModel(text, rev));
            } else if (node.kind === NodeKind.secureField) {
                seen.add(node.id);
                const rev = propU64(node.props, "revision") ?? 0n;
                const existing = this.fields.get(node.id);
                if (existing) existing.applyCoreSecureRevision(rev);
                else this.fields.set(node.id, new FieldSyncModel("", rev));
            }
            for (const child of node.children) walk(child);
        };
        walk(frame.root);
        for (const id of this.fields.keys()) {
            if (!seen.has(id)) this.fields.delete(id);
        }
    }

    async recoverFromTrap() {
        await this.session?.destroy();
        this.session = null;
        this.executor.cancelAll();
        this.reconciler.reset();

        let plan = this.policy.noteTrap();
        let attempts = 0;
        while (attempts < MAX_RECOVERY_ATTEMPTS) {
            attempts += 1;
            const snapshot = plan.action === "restore" ? plan.snapshot : null;
            if (plan.action === "startClean") {
                if (plan.badSnapshot) this.snapshotStore.saveBadSnapshot(plan.badSnapshot);
                this.notification = "Serum trapped while restoring. Started clean and kept the bad snapshot in localStorage ('serum.state.bad.snap').";
            } else {
                this.notification = "Serum core trapped. Re-instantiated WASM and restored the last saved snapshot.";
            }
            try {
                this.session = await WasmCoreSession.createFromModule({
                    wasmModule: this.wasmModule,
                    host: this.host,
                    savedSnapshot: snapshot,
                    registeredViews: CUSTOM_VIEWS,
                    registeredEffects: this.registry.kinds,
                });
                const frame = await this.session.dispatch(makeEvent.lifecycle("resume"));
                await this.applyFrame(frame);
                return;
            } catch (err) {
                if (err?.code === "Trap") plan = this.policy.noteTrap();
                else if (plan.action === "restore") plan = this.policy.noteRestoreFailed();
                else {
                    this.ready = false;
                    this.renderer.renderStartupError(`Serum could not recover: ${err?.message ?? err}`);
                    return;
                }
            }
        }
        this.ready = false;
        this.renderer.renderStartupError("Serum core kept trapping during recovery. Bad snapshot quarantined.");
    }

    async openInspector() {
        if (!this.session) return;
        try {
            const json = await this.session.inspect();
            this.renderer.showInspector(json);
        } catch (err) {
            this.notification = `Could not inspect tree: ${err?.message ?? err}`;
            this.renderer.renderBanner({ notification: this.notification, busy: this.busy });
        }
    }

    schedulePersist(bytes) {
        this.pendingPersist = bytes;
        if (this.persistTimer !== null) return;
        this.persistTimer = globalThis.setTimeout(() => {
            this.persistTimer = null;
            if (this.pendingPersist) {
                this.snapshotStore.save(this.pendingPersist);
                this.pendingPersist = null;
            }
        }, 250);
    }

    persistNow() {
        if (this.persistTimer !== null) {
            globalThis.clearTimeout(this.persistTimer);
            this.persistTimer = null;
        }
        const bytes = this.pendingPersist ?? this.policy.lastGoodSnapshot;
        if (bytes) {
            this.snapshotStore.save(bytes);
            this.pendingPersist = null;
        }
    }
}

const app = new WebAppController();
app.start();
