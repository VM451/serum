import { toU64 } from "./protocol.js";

/**
 * Host-owned text field synchronization matching FieldSync.swift.
 * Defers core overwrites while an IME composition (such as Thai or CJK) is active.
 */
export class FieldSyncModel {
    constructor(text = "", revision = 0n) {
        this.text = text;
        this.revision = toU64(revision);
        this.composing = false;
        this.syncedText = text;
        this.pendingCoreText = null;
        this.pendingCoreRevision = 0n;
    }

    get hasUnsyncedText() {
        return this.text !== this.syncedText;
    }

    beginComposition() {
        this.composing = true;
    }

    localEdit(newText) {
        this.text = newText;
        if (this.composing) return null;
        if (newText === this.syncedText) return null;
        const base = this.revision > this.pendingCoreRevision ? this.revision : this.pendingCoreRevision;
        this.revision = base + 1n;
        this.pendingCoreText = null;
        this.pendingCoreRevision = 0n;
        this.syncedText = newText;
        return { text: newText, revision: this.revision };
    }

    endComposition(finalText) {
        this.composing = false;
        if (finalText !== null && finalText !== undefined) {
            this.text = finalText;
        } else if (this.pendingCoreText !== null) {
            this.text = this.pendingCoreText;
            this.revision = this.revision > this.pendingCoreRevision ? this.revision : this.pendingCoreRevision;
            this.syncedText = this.pendingCoreText;
            this.pendingCoreText = null;
            this.pendingCoreRevision = 0n;
            return { kind: "noChange", adoptText: this.text };
        }

        if (this.text === this.syncedText) {
            if (this.pendingCoreText !== null) {
                this.text = this.pendingCoreText;
                this.revision = this.revision > this.pendingCoreRevision ? this.revision : this.pendingCoreRevision;
                this.syncedText = this.pendingCoreText;
                this.pendingCoreText = null;
                this.pendingCoreRevision = 0n;
                return { kind: "noChange", adoptText: this.text };
            }
            return { kind: "noChange", adoptText: null };
        }

        const base = this.revision > this.pendingCoreRevision ? this.revision : this.pendingCoreRevision;
        this.revision = base + 1n;
        this.pendingCoreText = null;
        this.pendingCoreRevision = 0n;
        this.syncedText = this.text;
        return { kind: "change", change: { text: this.text, revision: this.revision } };
    }

    applyCoreText(newText, coreRevision) {
        const rev = toU64(coreRevision);
        if (rev <= this.revision) return "ignored";
        if (this.composing) {
            this.pendingCoreText = newText;
            this.pendingCoreRevision = rev;
            return "deferred";
        }
        this.text = newText;
        this.revision = rev;
        this.syncedText = newText;
        this.pendingCoreText = null;
        this.pendingCoreRevision = 0n;
        return "applied";
    }

    applyCoreSecureRevision(coreRevision) {
        return this.applyCoreText("", coreRevision);
    }
}
