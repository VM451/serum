package org.serum.reference;

import android.os.Build;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.BaseInputConnection;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class InputViews {
    private static final int DEFAULT_LIST_VISIBLE = 20;

    private static final class FieldState {
        final SerumEditText input;
        final FieldSync sync;
        boolean suppressWatcher;

        FieldState(SerumEditText input, FieldSync sync) {
            this.input = input;
            this.sync = sync;
        }
    }

    private final ViewStore store;
    private final Map<String, FieldState> fields = new HashMap<>();
    private final Map<String, Long> listRequestedFirst = new HashMap<>();
    private String activeNavId;
    private int activeNavDepth;

    InputViews(ViewStore store) {
        this.store = store;
    }

    String activeNavId() {
        return activeNavId;
    }

    int activeNavDepth() {
        return activeNavDepth;
    }

    void resetNav() {
        activeNavId = null;
        activeNavDepth = 0;
    }

    void retainAll(Set<String> seenIds) {
        fields.keySet().retainAll(seenIds);
        listRequestedFirst.keySet().retainAll(seenIds);
    }

    void clear() {
        fields.clear();
        listRequestedFirst.clear();
        resetNav();
    }

    View renderField(String id, String kind, JSONObject props, boolean secure) {
        LinearLayout container = (LinearLayout) store.get(id, kind);
        TextView labelView;
        FieldState state = fields.get(id);
        if (container == null || state == null) {
            container = new LinearLayout(store.context);
            container.setOrientation(LinearLayout.VERTICAL);
            labelView = new TextView(store.context);
            labelView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
            SerumEditText input = new SerumEditText(store.context);
            input.setId(View.generateViewId());
            input.setMinHeight(store.dp(48));
            input.setMinimumHeight(store.dp(48));
            if (secure) {
                input.setInputType(InputType.TYPE_CLASS_TEXT
                        | InputType.TYPE_TEXT_VARIATION_PASSWORD);
            }
            labelView.setLabelFor(input.getId());
            FieldState created = new FieldState(input, new FieldSync(
                    secure ? "" : props.optString("text"), props.optLong("revision")));
            wireFieldListeners(id, created, secure);
            container.addView(labelView);
            container.addView(input, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            fields.put(id, created);
            store.put(id, kind, container);
            state = created;
            if (!secure) setFieldTextQuietly(state, props.optString("text"));
        } else {
            labelView = (TextView) container.getChildAt(0);
        }

        labelView.setText(props.optString("label"));
        state.input.setHint(props.optString("placeholder"));
        state.input.setEnabled(props.optBoolean("enabled", true));
        long coreRevision = props.optLong("revision");
        if (secure) {
            if (coreRevision > state.sync.revision()) {
                state.sync.applyCoreText("", coreRevision);
                setFieldTextQuietly(state, "");
            }
        } else {
            FieldSync.CoreApply applied = state.sync.applyCoreText(
                    props.optString("text"), coreRevision);
            if (applied == FieldSync.CoreApply.APPLIED) {
                setFieldTextQuietly(state, props.optString("text"));
            }
        }
        return container;
    }

    private void wireFieldListeners(String id, FieldState state, boolean secure) {
        state.input.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int st, int c, int a) {}
            public void onTextChanged(CharSequence s, int st, int b, int c) {}
            public void afterTextChanged(Editable text) {
                if (state.suppressWatcher) return;
                boolean composing = BaseInputConnection.getComposingSpanStart(text) >= 0;
                String value = text.toString();
                if (composing) {
                    state.sync.beginComposition();
                    state.sync.localEdit(value);
                    return;
                }
                if (state.sync.isComposing()) {
                    flushComposition(id, state, value);
                    return;
                }
                FieldSync.TextChange change = state.sync.localEdit(value);
                if (change != null) {
                    store.sink.send(NativeCore.EVENT_CHANGE, id, change.text, change.revision, 0);
                }
            }
        });
        state.input.setOnCompositionFinished(value -> {
            if (!state.suppressWatcher && state.sync.isComposing()) {
                flushComposition(id, state, value);
            }
        });
        state.input.setOnEditorActionListener((v, actionId, event) -> {
            store.sink.send(NativeCore.EVENT_SUBMIT, id, null, 0, 0);
            return false;
        });
        state.input.setOnFocusChangeListener((v, hasFocus) -> {
            if (hasFocus && !secure) store.sink.send(NativeCore.EVENT_FOCUS, id, null, 0, 0);
        });
    }

    private void flushComposition(String id, FieldState state, String finalText) {
        FieldSync.CompositionEnd end = state.sync.endComposition(finalText);
        if (end.adoptText != null) setFieldTextQuietly(state, end.adoptText);
        if (end.change != null) {
            store.sink.send(NativeCore.EVENT_CHANGE, id, end.change.text, end.change.revision, 0);
        }
    }

    private static void setFieldTextQuietly(FieldState state, String text) {
        String current = state.input.getText() == null ? "" : state.input.getText().toString();
        if (current.equals(text)) return;
        state.suppressWatcher = true;
        state.input.setText(text);
        state.input.setSelection(state.input.length());
        state.suppressWatcher = false;
    }

    View renderToggle(String id, JSONObject props) {
        CheckBox box = (CheckBox) store.get(id, "toggle");
        if (box == null) {
            box = new CheckBox(store.context);
            box.setMinHeight(store.dp(48));
            box.setMinimumHeight(store.dp(48));
            store.put(id, "toggle", box);
        }
        box.setOnCheckedChangeListener(null);
        box.setText(props.optString("label"));
        box.setChecked(props.optBoolean("checked"));
        box.setOnCheckedChangeListener((view, checked) -> store.sink.sendToggle(id, checked));
        return box;
    }

    View renderPicker(String id, JSONObject props) throws JSONException {
        LinearLayout container = (LinearLayout) store.get(id, "picker");
        TextView labelView;
        Spinner spinner;
        if (container == null) {
            container = new LinearLayout(store.context);
            container.setOrientation(LinearLayout.VERTICAL);
            labelView = new TextView(store.context);
            labelView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
            spinner = new Spinner(store.context);
            spinner.setId(View.generateViewId());
            spinner.setMinimumHeight(store.dp(48));
            labelView.setLabelFor(spinner.getId());
            container.addView(labelView);
            container.addView(spinner);
            store.put(id, "picker", container);
        } else {
            labelView = (TextView) container.getChildAt(0);
            spinner = (Spinner) container.getChildAt(1);
        }
        String label = props.optString("label");
        labelView.setText(label);
        bindChoices(id, spinner, props.optJSONArray("options"), props.optString("selected"), label);
        return container;
    }

    View renderNavigation(String id, JSONObject props, List<View> detailChildren)
            throws JSONException {
        JSONArray path = props.optJSONArray("path");
        activeNavId = id;
        activeNavDepth = path == null ? 0 : path.length();

        LinearLayout container = (LinearLayout) store.get(id, "navigation");
        Spinner spinner;
        LinearLayout detailHost;
        if (container == null) {
            container = new LinearLayout(store.context);
            container.setOrientation(LinearLayout.VERTICAL);
            spinner = new Spinner(store.context);
            spinner.setMinimumHeight(store.dp(48));
            detailHost = new LinearLayout(store.context);
            detailHost.setOrientation(LinearLayout.VERTICAL);
            container.addView(spinner);
            container.addView(detailHost);
            store.put(id, "navigation", container);
        } else {
            spinner = (Spinner) container.getChildAt(0);
            detailHost = (LinearLayout) container.getChildAt(1);
        }
        String selected = path != null && path.length() > 0 ? path.optString(0) : "";
        bindChoices(id, spinner, props.optJSONArray("items"), selected, "Navigation");
        ViewStore.reconcile(detailHost, detailChildren);
        return container;
    }

    private void bindChoices(String id, Spinner spinner, JSONArray choices,
                             String selected, String label) throws JSONException {
        if (choices == null || choices.length() == 0) return;
        String[] labels = new String[choices.length()];
        String[] keys = new String[choices.length()];
        StringBuilder sig = new StringBuilder();
        int selectedIndex = 0;
        for (int i = 0; i < choices.length(); i++) {
            JSONObject item = choices.getJSONObject(i);
            labels[i] = item.optString("label");
            keys[i] = item.optString("key");
            sig.append(keys[i]).append('\0').append(labels[i]).append('\n');
            if (keys[i].equals(selected)) selectedIndex = i;
        }
        ViewStore.CachedView entry = store.entry(id);
        spinner.setContentDescription(label);
        String signature = sig.toString();
        if (entry == null || !signature.equals(entry.signature)) {
            spinner.setAdapter(new ArrayAdapter<>(
                    store.context, android.R.layout.simple_spinner_dropdown_item, labels));
            if (entry != null) entry.signature = signature;
        }
        if (entry != null) entry.selectedKey = selected;
        spinner.setOnItemSelectedListener(null);
        if (spinner.getSelectedItemPosition() != selectedIndex) {
            spinner.setSelection(selectedIndex, false);
        }
        spinner.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            public void onNothingSelected(AdapterView<?> parent) {}
            public void onItemSelected(AdapterView<?> p, View v, int position, long itemId) {
                if (position < 0 || position >= keys.length) return;
                String chosen = keys[position];
                if (entry != null && chosen.equals(entry.selectedKey)) return;
                if (entry != null) entry.selectedKey = chosen;
                store.sink.send(NativeCore.EVENT_SELECT, id, chosen, 0, 0);
            }
        });
    }

    View renderList(String id, JSONObject props) throws JSONException {
        LinearLayout container = (LinearLayout) store.get(id, "list");
        if (container == null) {
            container = new LinearLayout(store.context);
            container.setOrientation(LinearLayout.VERTICAL);
            store.put(id, "list", container);
        }
        container.setContentDescription(props.optString("label"));
        JSONArray rows = props.optJSONArray("rows");
        long first = props.optLong("first", 0L);
        long count = props.optLong("count", 0L);
        String selectedKey = props.optString("selected", "");
        long requestedFirst = listRequestedFirst.getOrDefault(id, first);
        if (requestedFirst < first || requestedFirst >= first + (rows == null ? 0 : rows.length())) {
            requestedFirst = first;
            listRequestedFirst.put(id, requestedFirst);
        }
        final long currentRequest = requestedFirst;

        List<View> desired = new ArrayList<>();
        TextView summary = new TextView(store.context);
        summary.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        summary.setText((rows == null || rows.length() == 0 || count == 0)
                ? "No rows"
                : "Rows " + (first + 1) + "-" + (first + rows.length()) + " of " + count);
        desired.add(summary);

        if (rows != null) {
            for (int i = 0; i < rows.length(); i++) {
                JSONObject row = rows.getJSONObject(i);
                String rowKey = row.optString("key");
                String rowLabel = row.optString("label");
                Button rowButton = new Button(store.context, null, android.R.attr.borderlessButtonStyle);
                rowButton.setMinHeight(store.dp(48));
                rowButton.setMinimumHeight(store.dp(48));
                rowButton.setAllCaps(false);
                rowButton.setText(rowLabel);
                boolean isSelected = rowKey.equals(selectedKey);
                rowButton.setSelected(isSelected);
                if (Build.VERSION.SDK_INT >= 30) {
                    rowButton.setStateDescription(isSelected ? "Selected" : null);
                } else if (isSelected) {
                    rowButton.setContentDescription(rowLabel + ", selected");
                }
                rowButton.setOnClickListener(v -> store.sink.send(
                        NativeCore.EVENT_SELECT, id, rowKey, 0, 0));
                desired.add(rowButton);
            }
        }
        LinearLayout pager = buildPager(id, first, count, rows == null ? 0 : rows.length(), currentRequest);
        if (pager.getChildCount() > 0) desired.add(pager);
        ViewStore.reconcile(container, desired);
        return container;
    }

    private LinearLayout buildPager(String id, long first, long count, int len, long currentRequest) {
        LinearLayout pager = new LinearLayout(store.context);
        pager.setOrientation(LinearLayout.HORIZONTAL);
        if (first > 0) {
            Button prev = new Button(store.context);
            prev.setMinHeight(store.dp(48));
            prev.setText("Previous rows");
            prev.setOnClickListener(v -> {
                long target = Math.max(0L, currentRequest - DEFAULT_LIST_VISIBLE);
                listRequestedFirst.put(id, target);
                store.sink.send(NativeCore.EVENT_RANGE, id, null, target, DEFAULT_LIST_VISIBLE);
            });
            pager.addView(prev);
        }
        if (first + len < count) {
            Button next = new Button(store.context);
            next.setMinHeight(store.dp(48));
            next.setText("Next rows");
            next.setOnClickListener(v -> {
                long target = Math.min(count - 1, currentRequest + DEFAULT_LIST_VISIBLE);
                listRequestedFirst.put(id, target);
                store.sink.send(NativeCore.EVENT_RANGE, id, null, target, DEFAULT_LIST_VISIBLE);
            });
            pager.addView(next);
        }
        return pager;
    }
}
