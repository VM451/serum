package org.serum.reference;

import android.content.Context;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.util.TypedValue;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.content.ContextCompat;
import androidx.core.graphics.Insets;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.widget.TextViewCompat;

import com.google.android.material.R;
import com.google.android.material.appbar.MaterialToolbar;
import com.google.android.material.divider.MaterialDivider;
import com.google.android.material.snackbar.Snackbar;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

final class AppShell {
    static final class ToolbarAction {
        final String id;
        final String label;
        final boolean overflow;
        final boolean enabled;
        final boolean destructive;

        ToolbarAction(String id, String label, boolean overflow,
                      boolean enabled, boolean destructive) {
            this.id = id;
            this.label = label;
            this.overflow = overflow;
            this.enabled = enabled;
            this.destructive = destructive;
        }
    }

    interface ActionListener {
        void onAction(String nodeId);
    }

    private final Context context;
    private final Map<Integer, String> toolbarItemIds = new HashMap<>();
    private final LinearLayout root;
    private final MaterialToolbar toolbar;
    private final FrameLayout railSlot;
    private final View railDivider;
    private final MaterialDivider bottomDivider;
    private final FrameLayout bottomBarSlot;
    private final LinearLayout content;
    private final Runnable onBack;
    private String currentTitle = "";
    private String toolbarSignature = "";

    AppShell(Context context, Runnable onBack, ActionListener onAction) {
        this.context = context;
        this.onBack = onBack;

        root = new LinearLayout(context);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(resolveColor(R.attr.colorSurface, 0xFFF7FAFB));

        toolbar = new MaterialToolbar(context);
        toolbar.setTitle("Serum Reference");
        toolbar.setMinimumHeight(dp(56));
        toolbar.setOnMenuItemClickListener(item -> {
            String nodeId = toolbarItemIds.get(item.getItemId());
            if (nodeId == null) return false;
            onAction.onAction(nodeId);
            return true;
        });
        root.addView(toolbar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(new MaterialDivider(context), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout bodyRow = new LinearLayout(context);
        bodyRow.setOrientation(LinearLayout.HORIZONTAL);
        railSlot = new FrameLayout(context);
        railSlot.setVisibility(View.GONE);
        bodyRow.addView(railSlot, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));

        railDivider = new View(context);
        railDivider.setBackgroundColor(resolveColor(R.attr.colorOutlineVariant, 0xFFC0C8CC));
        railDivider.setVisibility(View.GONE);
        bodyRow.addView(railDivider, new LinearLayout.LayoutParams(
                dp(1), ViewGroup.LayoutParams.MATCH_PARENT));

        content = new LinearLayout(context);
        content.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        scroll.addView(content, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        bodyRow.addView(scroll, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        root.addView(bodyRow, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        bottomDivider = new MaterialDivider(context);
        bottomDivider.setVisibility(View.GONE);
        root.addView(bottomDivider, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        bottomBarSlot = new FrameLayout(context);
        bottomBarSlot.setVisibility(View.GONE);
        root.addView(bottomBarSlot, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    View root() {
        return root;
    }

    LinearLayout content() {
        return content;
    }

    void attachInsets() {
        ViewCompat.setOnApplyWindowInsetsListener(root, (view, windowInsets) -> {
            Insets insets = windowInsets.getInsets(
                    WindowInsetsCompat.Type.systemBars()
                            | WindowInsetsCompat.Type.displayCutout()
                            | WindowInsetsCompat.Type.ime());
            view.setPadding(insets.left, insets.top, insets.right, insets.bottom);
            return WindowInsetsCompat.CONSUMED;
        });
    }

    NavigationViews.ChromeSlots chromeSlots() {
        return new NavigationViews.ChromeSlots() {
            @Override
            public void setBottomBar(View view) {
                mountSlot(bottomBarSlot, bottomDivider, view);
            }

            @Override
            public void setRailBar(View view) {
                mountSlot(railSlot, railDivider, view);
            }
        };
    }

    void updateToolbar(String title, List<ToolbarAction> actions, boolean showBack) {
        if (!title.equals(currentTitle)) {
            currentTitle = title;
            toolbar.setTitle(title);
        }
        if (showBack) {
            int arrowRes = resolveResId(androidx.appcompat.R.attr.homeAsUpIndicator);
            if (arrowRes != 0) {
                Drawable raw = AppCompatResources.getDrawable(context, arrowRes);
                if (raw != null) {
                    Drawable icon = DrawableCompat.wrap(raw.mutate());
                    DrawableCompat.setTint(icon, resolveColor(R.attr.colorOnSurface, 0xFF171C1E));
                    toolbar.setNavigationIcon(icon);
                }
            }
            toolbar.setNavigationContentDescription("Back");
            toolbar.setNavigationOnClickListener(v -> onBack.run());
        } else {
            toolbar.setNavigationIcon(null);
            toolbar.setNavigationOnClickListener(null);
        }

        StringBuilder sig = new StringBuilder();
        for (ToolbarAction action : actions) {
            sig.append(action.id).append('\0').append(action.overflow ? '1' : '0')
                    .append('\0').append(action.label).append('\0')
                    .append(action.enabled ? '1' : '0').append('\0')
                    .append(action.destructive ? '1' : '0').append('\n');
        }
        String nextSig = sig.toString();
        if (nextSig.equals(toolbarSignature)) return;
        toolbarSignature = nextSig;

        Menu menu = toolbar.getMenu();
        menu.clear();
        toolbarItemIds.clear();
        int errorColor = resolveColor(R.attr.colorError, 0xFFBA1A1A);
        for (int i = 0; i < actions.size(); i++) {
            ToolbarAction action = actions.get(i);
            int itemId = Menu.FIRST + i;
            CharSequence label = action.label;
            if (action.destructive) {
                SpannableString tinted = new SpannableString(label);
                tinted.setSpan(new ForegroundColorSpan(errorColor),
                        0, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                label = tinted;
            }
            MenuItem item = menu.add(Menu.NONE, itemId, i, label);
            item.setEnabled(action.enabled);
            item.setShowAsAction(action.overflow
                    ? MenuItem.SHOW_AS_ACTION_NEVER
                    : MenuItem.SHOW_AS_ACTION_IF_ROOM);
            toolbarItemIds.put(itemId, action.id);
        }
    }

    void showNotice(String message) {
        Snackbar.make(root, message, Snackbar.LENGTH_SHORT).show();
        root.announceForAccessibility(message);
    }

    void showError(String message) {
        Snackbar bar = Snackbar.make(root, message, Snackbar.LENGTH_LONG);
        int errorBg = resolveColor(R.attr.colorError, 0xFFBA1A1A);
        int errorFg = resolveColor(R.attr.colorOnError, 0xFFFFFFFF);
        bar.setBackgroundTint(errorBg);
        bar.setTextColor(errorFg);
        bar.setActionTextColor(errorFg);
        bar.setAction("Dismiss", v -> bar.dismiss());
        bar.show();
        root.announceForAccessibility(message);
    }

    void showTerminalError(String message) {
        content.removeAllViews();
        LinearLayout banner = new LinearLayout(context);
        banner.setOrientation(LinearLayout.VERTICAL);
        banner.setBackgroundColor(resolveColor(R.attr.colorErrorContainer, 0xFFFFDAD6));
        int pad = dp(16);
        banner.setPadding(pad, pad, pad, pad);
        int fg = resolveColor(R.attr.colorOnErrorContainer, 0xFF410002);

        TextView heading = new TextView(context);
        int headingStyle = resolveResId(R.attr.textAppearanceTitleMedium);
        if (headingStyle != 0) TextViewCompat.setTextAppearance(heading, headingStyle);
        heading.setTextColor(fg);
        heading.setText("Core stopped");

        TextView body = new TextView(context);
        int bodyStyle = resolveResId(R.attr.textAppearanceBodyLarge);
        if (bodyStyle != 0) TextViewCompat.setTextAppearance(body, bodyStyle);
        body.setTextColor(fg);
        body.setPadding(0, dp(4), 0, 0);
        body.setText(message);

        banner.addView(heading);
        banner.addView(body);
        content.addView(banner);
    }

    private static void mountSlot(FrameLayout slot, View divider, View view) {
        if (view == null) {
            if (slot.getChildCount() > 0) slot.removeAllViews();
            slot.setVisibility(View.GONE);
            divider.setVisibility(View.GONE);
            return;
        }
        if (slot.getChildCount() != 1 || slot.getChildAt(0) != view) {
            if (view.getParent() instanceof ViewGroup) {
                ((ViewGroup) view.getParent()).removeView(view);
            }
            slot.removeAllViews();
            slot.addView(view);
        }
        slot.setVisibility(View.VISIBLE);
        divider.setVisibility(View.VISIBLE);
    }

    private int resolveColor(int attr, int fallback) {
        TypedValue value = new TypedValue();
        if (!context.getTheme().resolveAttribute(attr, value, true)) return fallback;
        if (value.type >= TypedValue.TYPE_FIRST_COLOR_INT
                && value.type <= TypedValue.TYPE_LAST_COLOR_INT) {
            return value.data;
        }
        return value.resourceId != 0
                ? ContextCompat.getColor(context, value.resourceId)
                : value.data;
    }

    private int resolveResId(int attr) {
        TypedValue value = new TypedValue();
        return context.getTheme().resolveAttribute(attr, value, true) ? value.resourceId : 0;
    }

    private int dp(int value) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, context.getResources().getDisplayMetrics()));
    }
}
