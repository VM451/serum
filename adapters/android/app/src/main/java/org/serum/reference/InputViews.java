package org.serum.reference;

import android.content.Context;
import android.os.Build;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.BaseInputConnection;
import android.widget.ArrayAdapter;
import android.widget.Filter;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.core.widget.TextViewCompat;

import com.google.android.material.R;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.divider.MaterialDivider;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.textfield.MaterialAutoCompleteTextView;
import com.google.android.material.textfield.TextInputLayout;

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
        final TextInputLayout layout;
        final SerumEditText input;
        final FieldSync sync;
        boolean suppressWatcher;

        FieldState(TextInputLayout layout, SerumEditText input, FieldSync sync) {
            this.layout = layout;
            this.input = input;
            this.sync = sync;
        }
    }

    private static final class PickerState {
        final TextInputLayout layout;
        final MaterialAutoCompleteTextView dropdown;
        String signature;
        String selectedKey;
        String[] keys = new String[0];

        PickerState(TextInputLayout layout, MaterialAutoCompleteTextView dropdown) {
            this.layout = layout;
            this.dropdown = dropdown;
        }
    }

    private static final class NoFilterAdapter extends ArrayAdapter<String> {
        private final String[] items;

        NoFilterAdapter(Context context, String[] items) {
            super(context, android.R.layout.simple_dropdown_item_1line, items);
            this.items = items;
        }

        @Override
        public Filter getFilter() {
            return new Filter() {
                @Override
                protected FilterResults performFiltering(CharSequence constraint) {
                    FilterResults results = new FilterResults();
                    results.values = items;
                    results.count = items.length;
                    return results;
                }

                @Override
                protected void publishResults(CharSequence constraint, FilterResults results) {
                    notifyDataSetChanged();
                }
            };
        }
    }

    private final ViewStore store;
    private final Map<String, FieldState> fields = new HashMap<>();
    private final Map<String, PickerState> pickers = new HashMap<>();
    private final Map<String, Long> listRequestedFirst = new HashMap<>();

    InputViews(ViewStore store) {
        this.store = store;
    }

    void retainAll(Set<String> seenIds) {
        fields.keySet().retainAll(seenIds);
        pickers.keySet().retainAll(seenIds);
        listRequestedFirst.keySet().retainAll(seenIds);
    }

    void clear() {
        fields.clear();
        pickers.clear();
        listRequestedFirst.clear();
    }

    View renderField(String id, String kind, JSONObject props, boolean secure) {
        TextInputLayout layout = (TextInputLayout) store.get(id, kind);
        FieldState state = fields.get(id);
        if (layout == null || state == null) {
            layout = new TextInputLayout(store.context, null, R.attr.textInputOutlinedStyle);
            layout.setBoxBackgroundMode(TextInputLayout.BOX_BACKGROUND_OUTLINE);
            SerumEditText input = new SerumEditText(layout.getContext());
            input.setId(View.generateViewId());
            input.setMinHeight(store.dp(48));
            input.setMinimumHeight(store.dp(48));
            if (secure) {
                input.setInputType(InputType.TYPE_CLASS_TEXT
                        | InputType.TYPE_TEXT_VARIATION_PASSWORD);
                layout.setEndIconMode(TextInputLayout.END_ICON_PASSWORD_TOGGLE);
            }
            layout.addView(input, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            FieldState created = new FieldState(layout, input, new FieldSync(
                    secure ? "" : props.optString("text"), props.optLong("revision")));
            wireFieldListeners(id, created, secure);
            fields.put(id, created);
            store.put(id, kind, layout);
            state = created;
            if (!secure) setFieldTextQuietly(state, props.optString("text"));
        }

        String label = props.optString("label");
        String placeholder = props.optString("placeholder");
        boolean enabled = props.optBoolean("enabled", true);
        state.layout.setHint(label);
        state.layout.setPlaceholderText(placeholder.isEmpty() ? null : placeholder);
        state.layout.setEnabled(enabled);
        state.input.setEnabled(enabled);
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
        return state.layout;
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
        MaterialSwitch toggle = (MaterialSwitch) store.get(id, "toggle");
        if (toggle == null) {
            toggle = new MaterialSwitch(store.context);
            toggle.setMinHeight(store.dp(48));
            toggle.setMinimumHeight(store.dp(48));
            store.put(id, "toggle", toggle);
        }
        toggle.setOnCheckedChangeListener(null);
        toggle.setText(props.optString("label"));
        toggle.setEnabled(props.optBoolean("enabled", true));
        toggle.setChecked(props.optBoolean("checked"));
        toggle.setOnCheckedChangeListener((view, checked) -> store.sink.sendToggle(id, checked));
        return toggle;
    }

    View renderPicker(String id, JSONObject props) throws JSONException {
        TextInputLayout layout = (TextInputLayout) store.get(id, "picker");
        PickerState state = pickers.get(id);
        if (layout == null || state == null) {
            layout = new TextInputLayout(
                    store.context, null, R.attr.textInputOutlinedExposedDropdownMenuStyle);
            layout.setBoxBackgroundMode(TextInputLayout.BOX_BACKGROUND_OUTLINE);
            MaterialAutoCompleteTextView dropdown =
                    new MaterialAutoCompleteTextView(layout.getContext());
            dropdown.setId(View.generateViewId());
            dropdown.setInputType(InputType.TYPE_NULL);
            dropdown.setKeyListener(null);
            dropdown.setMinimumHeight(store.dp(48));
            layout.addView(dropdown, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            state = new PickerState(layout, dropdown);
            PickerState bound = state;
            dropdown.setOnItemClickListener((parent, view, position, rowId) -> {
                if (position < 0 || position >= bound.keys.length) return;
                String chosen = bound.keys[position];
                if (chosen.equals(bound.selectedKey)) return;
                bound.selectedKey = chosen;
                store.sink.send(NativeCore.EVENT_SELECT, id, chosen, 0, 0);
            });
            pickers.put(id, state);
            store.put(id, "picker", layout);
        }

        String label = props.optString("label");
        boolean enabled = props.optBoolean("enabled", true);
        state.layout.setHint(label);
        state.layout.setEnabled(enabled);
        state.dropdown.setContentDescription(label);
        state.dropdown.setEnabled(enabled);

        JSONArray choices = props.optJSONArray("options");
        String selected = props.optString("selected");
        if (choices == null || choices.length() == 0) {
            state.keys = new String[0];
            state.selectedKey = selected;
            state.dropdown.setText("", false);
            return state.layout;
        }

        String[] labels = new String[choices.length()];
        String[] keys = new String[choices.length()];
        StringBuilder sig = new StringBuilder();
        String selectedLabel = "";
        for (int i = 0; i < choices.length(); i++) {
            JSONObject item = choices.getJSONObject(i);
            labels[i] = item.optString("label");
            keys[i] = item.optString("key");
            sig.append(keys[i]).append('\0').append(labels[i]).append('\n');
            if (keys[i].equals(selected)) selectedLabel = labels[i];
        }

        String signature = sig.toString();
        if (!signature.equals(state.signature)) {
            state.dropdown.setAdapter(new NoFilterAdapter(state.layout.getContext(), labels));
            state.signature = signature;
        }
        state.keys = keys;
        state.selectedKey = selected;
        String current = state.dropdown.getText() == null ? "" : state.dropdown.getText().toString();
        if (!current.equals(selectedLabel)) {
            state.dropdown.setText(selectedLabel, false);
        }
        return state.layout;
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
        int rowCount = rows == null ? 0 : rows.length();
        long requestedFirst = listRequestedFirst.getOrDefault(id, first);
        if (requestedFirst < first || requestedFirst >= first + rowCount) {
            requestedFirst = first;
            listRequestedFirst.put(id, requestedFirst);
        }
        final long currentRequest = requestedFirst;

        List<View> desired = new ArrayList<>();
        TextView summary = new TextView(store.context);
        int summaryStyle = store.themeResId(R.attr.textAppearanceBodySmall);
        if (summaryStyle != 0) TextViewCompat.setTextAppearance(summary, summaryStyle);
        summary.setTextColor(store.themeColor(R.attr.colorOnSurfaceVariant, 0xFF40484B));
        summary.setPadding(store.dp(16), store.dp(8), store.dp(16), store.dp(8));
        summary.setText((rowCount == 0 || count == 0)
                ? "No rows in this list"
                : "Rows " + (first + 1) + "-" + (first + rowCount) + " of " + count);
        desired.add(summary);

        if (rows != null) {
            int bodyStyle = store.themeResId(R.attr.textAppearanceBodyLarge);
            int rippleRes = store.themeResId(android.R.attr.selectableItemBackground);
            int selectedBg = store.themeColor(R.attr.colorSecondaryContainer, 0xFFCFE6EE);
            int selectedFg = store.themeColor(R.attr.colorOnSecondaryContainer, 0xFF071E24);
            int normalFg = store.themeColor(R.attr.colorOnSurface, 0xFF171C1E);
            for (int i = 0; i < rowCount; i++) {
                JSONObject row = rows.getJSONObject(i);
                String rowKey = row.optString("key");
                String rowLabel = row.optString("label");
                boolean isSelected = rowKey.equals(selectedKey);

                TextView rowView = new TextView(store.context);
                if (bodyStyle != 0) TextViewCompat.setTextAppearance(rowView, bodyStyle);
                rowView.setText(rowLabel);
                rowView.setGravity(Gravity.CENTER_VERTICAL);
                rowView.setMinHeight(store.dp(48));
                rowView.setMinimumHeight(store.dp(48));
                rowView.setPadding(store.dp(16), store.dp(12), store.dp(16), store.dp(12));
                rowView.setClickable(true);
                rowView.setFocusable(true);
                rowView.setSelected(isSelected);
                if (isSelected) {
                    rowView.setBackgroundColor(selectedBg);
                    rowView.setTextColor(selectedFg);
                } else {
                    if (rippleRes != 0) rowView.setBackgroundResource(rippleRes);
                    rowView.setTextColor(normalFg);
                }
                if (Build.VERSION.SDK_INT >= 30) {
                    rowView.setStateDescription(isSelected ? "Selected" : null);
                } else if (isSelected) {
                    rowView.setContentDescription(rowLabel + ", selected");
                }
                rowView.setOnClickListener(v -> store.sink.send(
                        NativeCore.EVENT_SELECT, id, rowKey, 0, 0));
                desired.add(rowView);
                if (i + 1 < rowCount) {
                    desired.add(new MaterialDivider(store.context));
                }
            }
        }
        LinearLayout pager = buildPager(id, first, count, rowCount, currentRequest);
        if (pager.getChildCount() > 0) desired.add(pager);
        ViewStore.reconcile(container, desired);
        return container;
    }

    private LinearLayout buildPager(String id, long first, long count, int len, long currentRequest) {
        LinearLayout pager = new LinearLayout(store.context);
        pager.setOrientation(LinearLayout.HORIZONTAL);
        pager.setPadding(store.dp(8), store.dp(8), store.dp(8), store.dp(8));
        if (first > 0) {
            MaterialButton prev = new MaterialButton(
                    store.context, null, R.attr.materialButtonOutlinedStyle);
            prev.setMinHeight(store.dp(48));
            prev.setAllCaps(false);
            prev.setText("Previous rows");
            prev.setOnClickListener(v -> {
                long target = Math.max(0L, currentRequest - DEFAULT_LIST_VISIBLE);
                listRequestedFirst.put(id, target);
                store.sink.send(NativeCore.EVENT_RANGE, id, null, target, DEFAULT_LIST_VISIBLE);
            });
            pager.addView(prev);
        }
        if (first + len < count) {
            MaterialButton next = new MaterialButton(
                    store.context, null, R.attr.materialButtonOutlinedStyle);
            next.setMinHeight(store.dp(48));
            next.setAllCaps(false);
            next.setText("Next rows");
            next.setOnClickListener(v -> {
                long target = Math.min(count - 1, currentRequest + DEFAULT_LIST_VISIBLE);
                listRequestedFirst.put(id, target);
                store.sink.send(NativeCore.EVENT_RANGE, id, null, target, DEFAULT_LIST_VISIBLE);
            });
            pager.addView(next);
        }
        ViewStore.applySpacing(pager, true, store.dp(8));
        return pager;
    }
}
