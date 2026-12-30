package org.serum.reference;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.util.Log;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

final class ViewRenderer {
    private static final String TAG = "SerumView";
    private static final int[] SPACING_DP = {0, 4, 8, 12, 16, 24, 32};

    interface EventSink {
        void send(int kind, String node, String text, long num1, long num2);
        void sendToggle(String node, boolean checked);
    }

    private final ViewStore store;
    private final InputViews inputs;
    private final ModalPresenter modals;

    ViewRenderer(Context context, EventSink sink) {
        this.store = new ViewStore(context, sink);
        this.inputs = new InputViews(store);
        this.modals = new ModalPresenter(store);
    }

    String activeNavId() {
        return inputs.activeNavId();
    }

    int activeNavDepth() {
        return inputs.activeNavDepth();
    }

    boolean hasOpenDialog() {
        return modals.hasOpenDialog();
    }

    void cancelDialog() {
        modals.cancelDialog();
    }

    void clearState() {
        modals.dismissDialog();
        store.clear();
        inputs.clear();
    }

    void renderRoot(LinearLayout container, JSONObject root) throws JSONException {
        Set<String> seenIds = new HashSet<>();
        String[] modalId = new String[1];
        inputs.resetNav();

        List<View> desired = renderChildren(root.getJSONArray("children"), seenIds, modalId);
        ViewStore.reconcile(container, desired);

        if (modalId[0] == null) modals.dismissDialog();
        store.retainAll(seenIds);
        inputs.retainAll(seenIds);
    }

    private List<View> renderChildren(JSONArray nodes, Set<String> seenIds, String[] modalId)
            throws JSONException {
        List<View> out = new ArrayList<>();
        for (int i = 0; i < nodes.length(); i++) {
            View child = renderNode(nodes.getJSONObject(i), seenIds, modalId);
            if (child != null) out.add(child);
        }
        return out;
    }

    private View renderNode(JSONObject node, Set<String> seenIds, String[] modalId)
            throws JSONException {
        String id = node.getString("id");
        String kind = node.getString("kind");
        JSONObject props = node.getJSONObject("props");
        JSONArray children = node.getJSONArray("children");
        seenIds.add(id);

        switch (kind) {
            case "root":
            case "stack":
                return renderStack(id, kind, props, children, seenIds, modalId);
            case "toolbar":
            case "menu":
                return renderBar(id, kind, children, seenIds, modalId);
            case "scroll":
                return renderScroll(id, props, children, seenIds, modalId);
            case "text":
                return renderText(id, props);
            case "button":
            case "toolbarItem":
            case "menuItem":
                return renderButton(id, kind, props);
            case "textField":
            case "secureField":
                return inputs.renderField(id, kind, props, "secureField".equals(kind));
            case "toggle":
                return inputs.renderToggle(id, props);
            case "picker":
                return inputs.renderPicker(id, props);
            case "navigation":
                return inputs.renderNavigation(id, props, renderChildren(children, seenIds, modalId));
            case "list":
                return inputs.renderList(id, props);
            case "image":
                return renderImage(id, props);
            case "progress":
                return renderProgress(id, props);
            case "spacer":
                return renderSpacer(id);
            case "dialog":
                modalId[0] = id;
                modals.showDialog(id, props);
                return null;
            case "sheet":
                modalId[0] = id;
                modals.showSheet(id, props, renderChildren(children, seenIds, modalId));
                return null;
            case "custom":
                return renderCustom(id, props);
            default:
                throw new IllegalStateException("Unsupported Android node: " + kind);
        }
    }

    private View renderStack(String id, String kind, JSONObject props, JSONArray children,
                             Set<String> seenIds, String[] modalId) throws JSONException {
        boolean horizontal = "horizontal".equals(props.optString("direction"));
        int step = (int) Math.max(0, Math.min(props.optLong("spacing", 0), SPACING_DP.length - 1));
        int gap = store.dp(SPACING_DP[step]);

        View wrapper = store.get(id, kind);
        LinearLayout inner;
        if (wrapper == null) {
            inner = new LinearLayout(store.context);
            if (horizontal) {
                HorizontalScrollView hScroll = new HorizontalScrollView(store.context);
                hScroll.setFillViewport(false);
                hScroll.addView(inner);
                wrapper = hScroll;
            } else {
                wrapper = inner;
            }
            store.put(id, kind, wrapper);
        } else {
            inner = wrapper instanceof HorizontalScrollView
                    ? (LinearLayout) ((HorizontalScrollView) wrapper).getChildAt(0)
                    : (LinearLayout) wrapper;
        }
        inner.setOrientation(horizontal ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        if (id.startsWith("screen.")) {
            int pad = store.dp(16);
            inner.setPadding(pad, pad, pad, pad);
        }
        ViewStore.reconcile(inner, renderChildren(children, seenIds, modalId));
        ViewStore.applySpacing(inner, horizontal, gap);
        return wrapper;
    }

    private View renderBar(String id, String kind, JSONArray children,
                           Set<String> seenIds, String[] modalId) throws JSONException {
        View wrapper = store.get(id, kind);
        LinearLayout row;
        if (wrapper == null) {
            row = new LinearLayout(store.context);
            row.setOrientation(LinearLayout.HORIZONTAL);
            int pad = store.dp(4);
            row.setPadding(pad, pad, pad, pad);
            HorizontalScrollView scroll = new HorizontalScrollView(store.context);
            scroll.setContentDescription("toolbar".equals(kind) ? "Toolbar" : "Menu");
            scroll.addView(row);
            wrapper = scroll;
            store.put(id, kind, wrapper);
        } else {
            row = (LinearLayout) ((HorizontalScrollView) wrapper).getChildAt(0);
        }
        ViewStore.reconcile(row, renderChildren(children, seenIds, modalId));
        ViewStore.applySpacing(row, true, store.dp(4));
        return wrapper;
    }

    private View renderScroll(String id, JSONObject props, JSONArray children,
                              Set<String> seenIds, String[] modalId) throws JSONException {
        String axis = props.optString("axis", "vertical");
        View wrapper = store.get(id, "scroll");
        LinearLayout inner;
        if (wrapper == null) {
            inner = new LinearLayout(store.context);
            inner.setOrientation(LinearLayout.VERTICAL);
            if ("horizontal".equals(axis)) {
                HorizontalScrollView h = new HorizontalScrollView(store.context);
                h.addView(inner);
                wrapper = h;
            } else if ("both".equals(axis)) {
                ScrollView v = new ScrollView(store.context);
                HorizontalScrollView h = new HorizontalScrollView(store.context);
                h.addView(inner);
                v.addView(h);
                wrapper = v;
            } else {
                ScrollView v = new ScrollView(store.context);
                v.addView(inner);
                wrapper = v;
            }
            store.put(id, "scroll", wrapper);
        } else {
            View child = ((ViewGroup) wrapper).getChildAt(0);
            inner = child instanceof HorizontalScrollView
                    ? (LinearLayout) ((HorizontalScrollView) child).getChildAt(0)
                    : (LinearLayout) child;
        }
        ViewStore.reconcile(inner, renderChildren(children, seenIds, modalId));
        return wrapper;
    }

    private View renderText(String id, JSONObject props) {
        TextView view = (TextView) store.get(id, "text");
        if (view == null) {
            view = new TextView(store.context);
            store.put(id, "text", view);
        }
        view.setText(props.optString("text"));
        switch (props.optString("style", "body")) {
            case "title":
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
                view.setTypeface(Typeface.DEFAULT_BOLD);
                break;
            case "subtitle":
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
                view.setTypeface(Typeface.DEFAULT);
                break;
            case "headline":
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
                view.setTypeface(Typeface.DEFAULT_BOLD);
                break;
            case "caption":
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
                view.setTypeface(Typeface.DEFAULT);
                break;
            case "mono":
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
                view.setTypeface(Typeface.MONOSPACE);
                break;
            default:
                view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
                view.setTypeface(Typeface.DEFAULT);
                break;
        }
        return view;
    }

    private View renderButton(String id, String kind, JSONObject props) {
        String emphasis = props.optString("emphasis", "normal");
        String cacheKind = kind + ":" + emphasis;
        Button button = (Button) store.get(id, cacheKind);
        if (button == null) {
            button = "quiet".equals(emphasis)
                    ? new Button(store.context, null, android.R.attr.borderlessButtonStyle)
                    : new Button(store.context);
            button.setMinHeight(store.dp(48));
            button.setMinimumHeight(store.dp(48));
            button.setMinWidth(store.dp(48));
            button.setMinimumWidth(store.dp(48));
            button.setAllCaps(false);
            button.setOnClickListener(v -> store.sink.send(NativeCore.EVENT_PRESS, id, null, 0, 0));
            store.put(id, cacheKind, button);
        }
        button.setText(props.optString("label"));
        button.setEnabled(props.optBoolean("enabled", true));
        String role = props.optString("role", "normal");
        if ("destructive".equals(role)) {
            button.setTextColor(store.themeColor(android.R.attr.colorError, 0xFFB3261E));
            button.setTypeface(Typeface.DEFAULT);
        } else if ("primary".equals(role)) {
            button.setTextColor(store.themeColor(android.R.attr.textColorPrimary, 0xFF000000));
            button.setTypeface(Typeface.DEFAULT_BOLD);
        } else {
            button.setTextColor(store.themeColor(android.R.attr.textColorPrimary, 0xFF000000));
            button.setTypeface(Typeface.DEFAULT);
        }
        return button;
    }

    private View renderImage(String id, JSONObject props) {
        String asset = props.optString("asset", "");
        String alt = props.optString("alt", asset);
        int resId = store.context.getResources().getIdentifier(
                asset, "drawable", store.context.getPackageName());
        if (resId == 0) {
            Log.w(TAG, "Missing Android drawable asset: " + asset);
            TextView fallback = (TextView) store.get(id, "image:missing");
            if (fallback == null) {
                fallback = new TextView(store.context);
                store.put(id, "image:missing", fallback);
            }
            fallback.setText("[Image: " + alt + "]");
            fallback.setContentDescription(alt);
            return fallback;
        }
        ImageView image = (ImageView) store.get(id, "image");
        if (image == null) {
            image = new ImageView(store.context);
            store.put(id, "image", image);
        }
        image.setImageResource(resId);
        image.setContentDescription(alt);
        String size = props.optString("size", "medium");
        int dim = "small".equals(size) ? store.dp(24)
                : "large".equals(size) ? store.dp(128)
                : "fill".equals(size) ? ViewGroup.LayoutParams.MATCH_PARENT
                : store.dp(64);
        image.setLayoutParams(new LinearLayout.LayoutParams(
                dim, "fill".equals(size) ? ViewGroup.LayoutParams.WRAP_CONTENT : dim));
        return image;
    }

    private View renderProgress(String id, JSONObject props) {
        ProgressBar bar = (ProgressBar) store.get(id, "progress");
        if (bar == null) {
            bar = new ProgressBar(store.context, null, android.R.attr.progressBarStyleHorizontal);
            bar.setMax(100);
            store.put(id, "progress", bar);
        }
        bar.setContentDescription(props.optString("label"));
        boolean indeterminate = props.optBoolean("indeterminate", false);
        bar.setIndeterminate(indeterminate);
        if (!indeterminate) {
            bar.setProgress((int) Math.max(0, Math.min(100, props.optLong("value", 0))));
        }
        return bar;
    }

    private View renderSpacer(String id) {
        View space = store.get(id, "spacer");
        if (space == null) {
            space = new View(store.context);
            space.setMinimumHeight(store.dp(8));
            space.setLayoutParams(new LinearLayout.LayoutParams(store.dp(8), store.dp(8), 1f));
            store.put(id, "spacer", space);
        }
        return space;
    }

    private View renderCustom(String id, JSONObject props) {
        String name = props.optString("name", "");
        if (!"reference.status".equals(name)) {
            throw new IllegalStateException(
                    "Missing custom view '" + name + "' for platform android");
        }
        TextView status = (TextView) store.get(id, "custom:" + name);
        if (status == null) {
            status = new TextView(store.context);
            status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            store.put(id, "custom:" + name, status);
        }
        String label = props.optString("label", "Status");
        String state = props.optString("state", "ok");
        String detail = props.optString("detail", "");
        String text = detail.isEmpty() ? label + " (" + state + ")"
                : label + " (" + state + "): " + detail;
        status.setText(text);
        status.setContentDescription(props.optString("accessibility_label", text));
        int color = "error".equals(state)
                ? store.themeColor(android.R.attr.colorError, 0xFFB3261E)
                : store.themeColor(android.R.attr.textColorPrimary, 0xFF000000);
        status.setTextColor(ColorStateList.valueOf(color));
        return status;
    }
}
