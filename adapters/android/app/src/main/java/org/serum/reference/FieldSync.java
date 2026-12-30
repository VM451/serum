package org.serum.reference;

final class FieldSync {
    static final class TextChange {
        final String text;
        final long revision;

        TextChange(String text, long revision) {
            this.text = text;
            this.revision = revision;
        }
    }

    static final class CompositionEnd {
        final String adoptText;
        final TextChange change;

        CompositionEnd(String adoptText, TextChange change) {
            this.adoptText = adoptText;
            this.change = change;
        }
    }

    enum CoreApply { IGNORED, APPLIED, DEFERRED }

    private String text;
    private long revision;
    private boolean composing;
    private String syncedText;
    private String pendingCoreText;
    private long pendingCoreRevision;

    FieldSync(String text, long revision) {
        this.text = text == null ? "" : text;
        this.revision = revision;
        this.syncedText = this.text;
    }

    long revision() {
        return revision;
    }

    boolean isComposing() {
        return composing;
    }

    void beginComposition() {
        composing = true;
    }

    TextChange localEdit(String newText) {
        String next = newText == null ? "" : newText;
        text = next;
        if (composing || next.equals(syncedText)) return null;
        long base = Math.max(revision, pendingCoreRevision);
        revision = base + 1;
        pendingCoreText = null;
        pendingCoreRevision = 0;
        syncedText = next;
        return new TextChange(next, revision);
    }

    CompositionEnd endComposition(String finalText) {
        composing = false;
        if (finalText != null) {
            text = finalText;
        } else if (pendingCoreText != null) {
            return adoptPending();
        }
        if (text.equals(syncedText)) {
            return pendingCoreText != null ? adoptPending() : new CompositionEnd(null, null);
        }
        long base = Math.max(revision, pendingCoreRevision);
        revision = base + 1;
        pendingCoreText = null;
        pendingCoreRevision = 0;
        syncedText = text;
        return new CompositionEnd(null, new TextChange(text, revision));
    }

    CoreApply applyCoreText(String newText, long coreRevision) {
        if (coreRevision <= revision) return CoreApply.IGNORED;
        String next = newText == null ? "" : newText;
        if (composing) {
            pendingCoreText = next;
            pendingCoreRevision = coreRevision;
            return CoreApply.DEFERRED;
        }
        text = next;
        revision = coreRevision;
        syncedText = next;
        pendingCoreText = null;
        pendingCoreRevision = 0;
        return CoreApply.APPLIED;
    }

    private CompositionEnd adoptPending() {
        text = pendingCoreText;
        revision = Math.max(revision, pendingCoreRevision);
        syncedText = text;
        pendingCoreText = null;
        pendingCoreRevision = 0;
        return new CompositionEnd(text, null);
    }
}
