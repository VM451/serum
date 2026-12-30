package org.serum.reference;

import android.content.Context;
import android.graphics.Typeface;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.core.widget.TextViewCompat;

import com.google.android.material.R;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.chip.Chip;
import com.google.android.material.progressindicator.LinearProgressIndicator;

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

    interface ToolbarHost {
        void updateToolbar(String title, List<AppShell.ToolbarAction> actions, boolean showBack);
    }

    private final ViewStore store;
    private final InputViews inputs;
    private final NavigationViews navigation;
    private final ModalPresenter modals;
    private ToolbarHost toolbarHost;

    ViewRenderer(Context context, EventSink sink) {
        this.store = new ViewStore(context, sink);
        this.inputs = new InputViews(store);
        this.navigation = new NavigationViews(store);
        this.modals = new ModalPresenter(store);
    }

    void setChrome(ToolbarHost toolbarHost, NavigationViews.ChromeSlots navSlots) {
        this.toolbarHost = toolbarHost;
        this.navigation.setChromeSlots(navSlots);
    }

    String activeNavId() {
        return navigation.activeNavId();
    }

    int activeNavDepth() {
        return navigation.activeNavDepth();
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
        navigation.clear();
    }

    void renderRoot(LinearLayout container, JSONObject root) throws JSONException {
        Set<String> seenIds = new HashSet<>();
        String[] modalId = new String[1];
        List<AppShell.ToolbarAction> actions = new ArrayList<>();
        String[] explicitTitle = new String[1];
        JSONObject rootProps = root.optJSONObject("props");
        if (rootProps != null) {
            String t = rootProps.optString("title", "");
            if (!t.isEmpty()) explicitTitle[0] = t;
        }
        navigation.resetNav();

        List<View> desired = renderChildren(
                root.getJSONArray("children"), seenIds, modalId, actions, explicitTitle);
        ViewStore.reconcile(container, desired);
        navigation.finishFrame();

        if (toolbarHost != null) {
            String title = explicitTitle[0] != null ? explicitTitle[0]
                    : navigation.activeNavTitle() != null ? navigation.activeNavTitle()
                    : "Serum Reference";
            toolbarHost.updateToolbar(title, actions, navigation.activeNavDepth() > 1);
        }
        if (modalId[0] == null) modals.dismissDialog();
        store.retainAll(seenIds);
        inputs.retainAll(seenIds);
        navigation.retainAll(seenIds);
    }

    private List<View> renderChildren(JSONArray nodes, Set<String> seenIds, String[] modalId,
                                      List<AppShell.ToolbarAction> actions, String[] explicitTitle)
            throws JSONException {
        List<View> out = new ArrayList<>();
        for (int i = 0; i < nodes.length(); i++) {
            View child = renderNode(nodes.getJSONObject(i), seenIds, modalId, actions, explicitTitle);
            if (child != null) out.add(child);
        }
        return out;
    }

    private View renderNode(JSONObject node, Set<String> seenIds, String[] modalId,
                            List<AppShell.ToolbarAction> actions, String[] explicitTitle)
            throws JSONException {
        String id = node.getString("id");
        String kind = node.getString("kind");
        JSONObject props = node.getJSONObject("props");
        JSONArray children = node.getJSONArray("children");
        seenIds.add(id);

        switch (kind) {
            case "root":
            case "stack":
                return renderStack(id, kind, props, children, seenIds, modalId, actions, explicitTitle);
            case "toolbar":
            case "menu":
                return promoteToolbarOrMenu(kind, props, children, seenIds, modalId, actions, explicitTitle);
            case "scroll":
                return renderScroll(id, props, children, seenIds, modalId, actions, explicitTitle);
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
                return navigation.renderNavigation(
                        id, props, renderChildren(children, seenIds, modalId, actions, explicitTitle));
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
                modals.showSheet(
                        id, props, renderChildren(children, seenIds, modalId, actions, explicitTitle));
                return null;
            case "custom":
                return renderCustom(id, props);
            default:
                throw new IllegalStateException("Unsupported Android node: " + kind);
        }
    }

    private View promoteToolbarOrMenu(String kind, JSONObject props, JSONArray children,
                                      Set<String> seenIds, String[] modalId,
                                      List<AppShell.ToolbarAction> actions, String[] explicitTitle)
            throws JSONException {
        if ("toolbar".equals(kind) && explicitTitle[0] == null) {
            String title = props.optString("title", "");
            if (!title.isEmpty()) explicitTitle[0] = title;
        }
        boolean defaultOverflow = "menu".equals(kind);
        List<View> fallback = new ArrayList<>();
        for (int i = 0; i < children.length(); i++) {
            JSONObject child = children.getJSONObject(i);
            String childKind = child.getString("kind");
            if ("toolbarItem".equals(childKind) || "menuItem".equals(childKind)) {
                String childId = child.getString("id");
                JSONObject childProps = child.getJSONObject("props");
                seenIds.add(childId);
                boolean overflow = defaultOverflow || "menuItem".equals(childKind);
                actions.add(new AppShell.ToolbarAction(
                        childId,
                        childProps.optString("label"),
                        overflow,
                        childProps.optBoolean("enabled", true),
                        "destructive".equals(childProps.optString("role"))));
            } else {
                View rendered = renderNode(child, seenIds, modalId, actions, explicitTitle);
                if (rendered != null) fallback.add(rendered);
            }
        }
        if (fallback.isEmpty()) return null;
        LinearLayout row = new LinearLayout(store.context);
        row.setOrientation(LinearLayout.HORIZONTAL);
        ViewStore.reconcile(row, fallback);
        ViewStore.applySpacing(row, true, store.dp(8));
        return row;
    }

    private View renderStack(String id, String kind, JSONObject props, JSONArray children,
                             Set<String> seenIds, String[] modalId,
                             List<AppShell.ToolbarAction> actions, String[] explicitTitle)
            throws JSONException {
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
        ViewStore.reconcile(
                inner, renderChildren(children, seenIds, modalId, actions, explicitTitle));
        ViewStore.applySpacing(inner, horizontal, gap);
        return wrapper;
    }

    private View renderScroll(String id, JSONObject props, JSONArray children,
                              Set<String> seenIds, String[] modalId,
                              List<AppShell.ToolbarAction> actions, String[] explicitTitle)
            throws JSONException {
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
        ViewStore.reconcile(
                inner, renderChildren(children, seenIds, modalId, actions, explicitTitle));
        return wrapper;
    }

    private View renderText(String id, JSONObject props) {
        TextView view = (TextView) store.get(id, "text");
        if (view == null) {
            view = new TextView(store.context);
            store.put(id, "text", view);
        }
        view.setText(props.optString("text"));
        String style = props.optString("style", "body");
        int appearanceAttr;
        boolean secondaryColor = false;
        switch (style) {
            case "title":
                appearanceAttr = R.attr.textAppearanceHeadlineMedium;
                break;
            case "subtitle":
                appearanceAttr = R.attr.textAppearanceTitleLarge;
                secondaryColor = true;
                break;
            case "headline":
                appearanceAttr = R.attr.textAppearanceTitleMedium;
                break;
            case "caption":
                appearanceAttr = R.attr.textAppearanceBodySmall;
                secondaryColor = true;
                break;
            default:
                appearanceAttr = R.attr.textAppearanceBodyLarge;
                break;
        }
        int resId = store.themeResId(appearanceAttr);
        if (resId != 0) TextViewCompat.setTextAppearance(view, resId);
        if ("mono".equals(style)) view.setTypeface(Typeface.MONOSPACE);
        view.setTextColor(secondaryColor
                ? store.themeColor(R.attr.colorOnSurfaceVariant, 0xFF40484B)
                : store.themeColor(R.attr.colorOnSurface, 0xFF171C1E));
        return view;
    }

    private View renderButton(String id, String kind, JSONObject props) {
        String emphasis = props.optString("emphasis", "normal");
        String role = props.optString("role", "normal");
        String cacheKind = kind + ":" + emphasis + ":" + role;
        MaterialButton button = (MaterialButton) store.get(id, cacheKind);
        if (button == null) {
            boolean quiet = "quiet".equals(emphasis);
            boolean primary = "primary".equals(role);
            boolean destructive = "destructive".equals(role);
            int styleAttr = quiet
                    ? androidx.appcompat.R.attr.borderlessButtonStyle
                    : (primary || destructive)
                    ? R.attr.materialButtonStyle
                    : R.attr.materialButtonTonalStyle;
            button = new MaterialButton(store.context, null, styleAttr);
            button.setMinHeight(store.dp(48));
            button.setMinimumHeight(store.dp(48));
            button.setMinWidth(store.dp(48));
            button.setMinimumWidth(store.dp(48));
            button.setAllCaps(false);
            if (destructive) {
                if (quiet) {
                    button.setTextColor(store.themeColor(R.attr.colorError, 0xFFBA1A1A));
                } else {
                    button.setBackgroundTintList(
                            store.themeColorState(R.attr.colorError, 0xFFBA1A1A));
                    button.setTextColor(store.themeColor(R.attr.colorOnError, 0xFFFFFFFF));
                }
            }
            button.setOnClickListener(v -> store.sink.send(NativeCore.EVENT_PRESS, id, null, 0, 0));
            store.put(id, cacheKind, button);
        }
        button.setText(props.optString("label"));
        button.setEnabled(props.optBoolean("enabled", true));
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
                int smallStyle = store.themeResId(R.attr.textAppearanceBodySmall);
                if (smallStyle != 0) TextViewCompat.setTextAppearance(fallback, smallStyle);
                fallback.setTextColor(store.themeColor(R.attr.colorOnSurfaceVariant, 0xFF40484B));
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
        LinearProgressIndicator bar = (LinearProgressIndicator) store.get(id, "progress");
        if (bar == null) {
            bar = new LinearProgressIndicator(store.context);
            bar.setMax(100);
            store.put(id, "progress", bar);
        }
        bar.setContentDescription(props.optString("label"));
        boolean indeterminate = props.optBoolean("indeterminate", false);
        if (bar.isIndeterminate() != indeterminate) {
            int previousVisibility = bar.getVisibility();
            bar.setVisibility(View.INVISIBLE);
            bar.setIndeterminate(indeterminate);
            bar.setVisibility(previousVisibility);
        }
        if (!indeterminate) {
            bar.setProgressCompat(
                    (int) Math.max(0, Math.min(100, props.optLong("value", 0))), true);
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
        Chip chip = (Chip) store.get(id, "custom:" + name);
        if (chip == null) {
            chip = new Chip(store.context);
            chip.setCheckable(false);
            chip.setClickable(false);
            chip.setFocusable(true);
            store.put(id, "custom:" + name, chip);
        }
        String label = props.optString("label", "Status");
        String state = props.optString("state", "ok");
        String detail = props.optString("detail", "");
        String text = detail.isEmpty() ? label + " (" + state + ")"
                : label + " (" + state + "): " + detail;
        chip.setText(text);
        chip.setContentDescription(props.optString("accessibility_label", text));
        if ("error".equals(state)) {
            chip.setChipBackgroundColor(
                    store.themeColorState(R.attr.colorErrorContainer, 0xFFFFDAD6));
            chip.setTextColor(store.themeColor(R.attr.colorOnErrorContainer, 0xFF410002));
        } else if ("ok".equals(state)) {
            chip.setChipBackgroundColor(
                    store.themeColorState(R.attr.colorPrimaryContainer, 0xFFBCEBF9));
            chip.setTextColor(store.themeColor(R.attr.colorOnPrimaryContainer, 0xFF001F27));
        } else {
            chip.setChipBackgroundColor(
                    store.themeColorState(R.attr.colorSecondaryContainer, 0xFFCFE6EE));
            chip.setTextColor(store.themeColor(R.attr.colorOnSecondaryContainer, 0xFF071E24));
        }
        return chip;
    }
}
