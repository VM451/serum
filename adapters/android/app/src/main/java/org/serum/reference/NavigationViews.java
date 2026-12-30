package org.serum.reference;

import android.os.Build;
import android.view.Menu;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;

import com.google.android.material.R;
import com.google.android.material.bottomnavigation.BottomNavigationView;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.navigation.NavigationBarView;
import com.google.android.material.navigationrail.NavigationRailView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class NavigationViews {
    private static final int COMPACT_BREAKPOINT_DP = 600;
    private static final int MAX_BAR_DESTINATIONS = 5;

    interface ChromeSlots {
        void setBottomBar(View view);
        void setRailBar(View view);
    }

    private static final class BarState {
        final boolean rail;
        final NavigationBarView bar;
        String signature;
        String selectedKey;
        String[] keys = new String[0];

        BarState(boolean rail, NavigationBarView bar) {
            this.rail = rail;
            this.bar = bar;
        }
    }

    private final ViewStore store;
    private final Map<String, LinearLayout> detailHosts = new HashMap<>();
    private final Map<String, BarState> bars = new HashMap<>();
    private ChromeSlots chromeSlots;
    private String activeNavId;
    private String activeNavTitle;
    private int activeNavDepth;
    private boolean seenNav;
    private boolean barMounted;
    private boolean suppressSelection;

    NavigationViews(ViewStore store) {
        this.store = store;
    }

    void setChromeSlots(ChromeSlots slots) {
        this.chromeSlots = slots;
    }

    String activeNavId() {
        return activeNavId;
    }

    String activeNavTitle() {
        return activeNavTitle;
    }

    int activeNavDepth() {
        return activeNavDepth;
    }

    void resetNav() {
        activeNavId = null;
        activeNavTitle = null;
        activeNavDepth = 0;
        seenNav = false;
        barMounted = false;
    }

    void finishFrame() {
        if (chromeSlots != null && (!seenNav || !barMounted)) {
            chromeSlots.setBottomBar(null);
            chromeSlots.setRailBar(null);
        }
    }

    void retainAll(Set<String> seenIds) {
        detailHosts.keySet().retainAll(seenIds);
        bars.keySet().retainAll(seenIds);
    }

    void clear() {
        detailHosts.clear();
        bars.clear();
        resetNav();
        if (chromeSlots != null) {
            chromeSlots.setBottomBar(null);
            chromeSlots.setRailBar(null);
        }
    }

    View renderNavigation(String id, JSONObject props, List<View> detailChildren)
            throws JSONException {
        JSONArray path = props.optJSONArray("path");
        JSONArray items = props.optJSONArray("items");
        String selected = (path != null && path.length() > 0) ? path.optString(0) : "";

        activeNavId = id;
        activeNavDepth = path == null ? 0 : path.length();
        seenNav = true;
        activeNavTitle = resolveTitle(props, items, selected);

        LinearLayout detailHost = detailHosts.get(id);
        if (detailHost == null) {
            detailHost = new LinearLayout(store.context);
            detailHost.setOrientation(LinearLayout.VERTICAL);
            detailHosts.put(id, detailHost);
        }
        ViewStore.reconcile(detailHost, detailChildren);

        int count = items == null ? 0 : items.length();
        if (count == 0) {
            barMounted = false;
            clearChrome();
            detach(detailHost);
            return detailHost;
        }
        if (count <= MAX_BAR_DESTINATIONS && chromeSlots != null) {
            boolean useRail = store.context.getResources().getConfiguration().screenWidthDp
                    >= COMPACT_BREAKPOINT_DP;
            mountAdaptiveBar(id, items, selected, useRail);
            barMounted = true;
            detach(detailHost);
            return detailHost;
        }

        barMounted = false;
        clearChrome();
        return renderOverflowRow(id, items, selected, detailHost);
    }

    private void mountAdaptiveBar(String id, JSONArray items, String selected, boolean useRail)
            throws JSONException {
        BarState state = bars.get(id);
        if (state == null || state.rail != useRail) {
            NavigationBarView bar = useRail
                    ? new NavigationRailView(store.context)
                    : new BottomNavigationView(store.context);
            bar.setLabelVisibilityMode(NavigationBarView.LABEL_VISIBILITY_LABELED);
            bar.setItemIconSize(0);
            bar.setContentDescription("Navigation");
            bar.setLayoutParams(useRail
                    ? new FrameLayout.LayoutParams(
                            ViewGroup.LayoutParams.WRAP_CONTENT,
                            ViewGroup.LayoutParams.MATCH_PARENT)
                    : new FrameLayout.LayoutParams(
                            ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.WRAP_CONTENT));
            state = new BarState(useRail, bar);
            BarState bound = state;
            bar.setOnItemSelectedListener(menuItem -> {
                if (suppressSelection) return true;
                int idx = menuItem.getItemId() - Menu.FIRST;
                if (idx < 0 || idx >= bound.keys.length) return false;
                String chosen = bound.keys[idx];
                if (chosen.equals(bound.selectedKey)) return true;
                bound.selectedKey = chosen;
                store.sink.send(NativeCore.EVENT_SELECT, id, chosen, 0, 0);
                return true;
            });
            bars.put(id, state);
        }

        int count = items.length();
        String[] keys = new String[count];
        StringBuilder sig = new StringBuilder();
        int selectedIndex = 0;
        for (int i = 0; i < count; i++) {
            JSONObject item = items.getJSONObject(i);
            String key = item.optString("key");
            String label = item.optString("label");
            keys[i] = key;
            sig.append(key).append('\0').append(label).append('\n');
            if (key.equals(selected)) selectedIndex = i;
        }

        String signature = sig.toString();
        if (!signature.equals(state.signature)) {
            Menu menu = state.bar.getMenu();
            menu.clear();
            for (int i = 0; i < count; i++) {
                JSONObject item = items.getJSONObject(i);
                menu.add(Menu.NONE, Menu.FIRST + i, i, item.optString("label"))
                        .setIcon(android.R.color.transparent);
            }
            state.signature = signature;
        }
        state.keys = keys;
        state.selectedKey = selected;

        suppressSelection = true;
        int desiredId = Menu.FIRST + selectedIndex;
        if (state.bar.getSelectedItemId() != desiredId) {
            state.bar.setSelectedItemId(desiredId);
        }
        suppressSelection = false;

        if (useRail) {
            chromeSlots.setBottomBar(null);
            chromeSlots.setRailBar(state.bar);
        } else {
            chromeSlots.setRailBar(null);
            chromeSlots.setBottomBar(state.bar);
        }
    }

    private View renderOverflowRow(String id, JSONArray items, String selected,
                                   LinearLayout detailHost) throws JSONException {
        LinearLayout container = new LinearLayout(store.context);
        container.setOrientation(LinearLayout.VERTICAL);

        HorizontalScrollView scroll = new HorizontalScrollView(store.context);
        scroll.setContentDescription("Navigation");
        LinearLayout row = new LinearLayout(store.context);
        row.setOrientation(LinearLayout.HORIZONTAL);
        int pad = store.dp(8);
        row.setPadding(pad, pad, pad, pad);

        List<View> buttons = new ArrayList<>();
        for (int i = 0; i < items.length(); i++) {
            JSONObject item = items.getJSONObject(i);
            String key = item.optString("key");
            String label = item.optString("label");
            boolean isSelected = key.equals(selected);
            int styleAttr = isSelected
                    ? R.attr.materialButtonTonalStyle
                    : androidx.appcompat.R.attr.borderlessButtonStyle;
            MaterialButton button = new MaterialButton(store.context, null, styleAttr);
            button.setText(label);
            button.setAllCaps(false);
            button.setMinHeight(store.dp(48));
            button.setMinimumHeight(store.dp(48));
            button.setSelected(isSelected);
            if (Build.VERSION.SDK_INT >= 30) {
                button.setStateDescription(isSelected ? "Selected" : null);
            } else if (isSelected) {
                button.setContentDescription(label + ", selected");
            }
            button.setOnClickListener(v -> {
                if (!key.equals(selected)) {
                    store.sink.send(NativeCore.EVENT_SELECT, id, key, 0, 0);
                }
            });
            buttons.add(button);
        }
        ViewStore.reconcile(row, buttons);
        ViewStore.applySpacing(row, true, store.dp(4));
        scroll.addView(row);

        detach(detailHost);
        container.addView(scroll, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        container.addView(detailHost, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return container;
    }

    private void clearChrome() {
        if (chromeSlots != null) {
            chromeSlots.setBottomBar(null);
            chromeSlots.setRailBar(null);
        }
    }

    private static void detach(View view) {
        if (view.getParent() instanceof ViewGroup) {
            ((ViewGroup) view.getParent()).removeView(view);
        }
    }

    private static String resolveTitle(JSONObject props, JSONArray items, String selected) {
        String explicit = props.optString("title", "");
        if (!explicit.isEmpty()) return explicit;
        if (items == null) return null;
        for (int i = 0; i < items.length(); i++) {
            JSONObject item = items.optJSONObject(i);
            if (item != null && selected.equals(item.optString("key"))) {
                String label = item.optString("label", "");
                if (!label.isEmpty()) return label;
            }
        }
        return null;
    }
}
