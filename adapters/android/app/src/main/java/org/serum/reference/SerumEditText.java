package org.serum.reference;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;

import com.google.android.material.textfield.TextInputEditText;

final class SerumEditText extends TextInputEditText {
    interface OnCompositionFinished {
        void finished(String text);
    }

    private final Handler main = new Handler(Looper.getMainLooper());
    private OnCompositionFinished onCompositionFinished;

    SerumEditText(Context context) {
        super(context);
    }

    void setOnCompositionFinished(OnCompositionFinished listener) {
        this.onCompositionFinished = listener;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        InputConnection base = super.onCreateInputConnection(outAttrs);
        if (base == null) return null;
        return new InputConnectionWrapper(base, false) {
            @Override
            public boolean finishComposingText() {
                boolean result = super.finishComposingText();
                notifyIfCompositionEnded();
                return result;
            }

            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                boolean result = super.commitText(text, newCursorPosition);
                notifyIfCompositionEnded();
                return result;
            }
        };
    }

    private void notifyIfCompositionEnded() {
        main.post(() -> {
            OnCompositionFinished listener = onCompositionFinished;
            if (listener == null) return;
            Editable editable = getText();
            if (editable == null || BaseInputConnection.getComposingSpanStart(editable) < 0) {
                listener.finished(editable == null ? "" : editable.toString());
            }
        });
    }
}
