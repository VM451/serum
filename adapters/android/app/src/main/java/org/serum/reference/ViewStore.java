package org.serum.reference;

import android.content.Context;
import android.content.res.ColorStateList;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;

import androidx.core.content.ContextCompat;

import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class ViewStore {
    static final class CachedView {
        final String kind;
        final View view;
        String signature;
        String selectedKey;

        CachedView(String kind, View view) {
            this.kind = kind;
            this.view = view;
        }
    }

    final Context context;
    final ViewRenderer.EventSink sink;
    private final Map<String, CachedView> cache = new HashMap<>();

    ViewStore(Context context, ViewRenderer.EventSink sink) {
        this.context = context;
        this.sink = sink;
    }

    View get(String id, String kind) {
        CachedView entry = cache.get(id);
        return (entry != null && entry.kind.equals(kind)) ? entry.view : null;
    }

    CachedView entry(String id) {
        return cache.get(id);
    }

    void put(String id, String kind, View view) {
        cache.put(id, new CachedView(kind, view));
    }

    void retainAll(Set<String> seenIds) {
        cache.keySet().retainAll(seenIds);
    }

    void clear() {
        cache.clear();
    }

    static void reconcile(ViewGroup parent, List<View> desired) {
        for (int i = 0; i < desired.size(); i++) {
            View want = desired.get(i);
            if (i < parent.getChildCount() && parent.getChildAt(i) == want) continue;
            if (want.getParent() instanceof ViewGroup) {
                ((ViewGroup) want.getParent()).removeView(want);
            }
            parent.addView(want, i);
        }
        while (parent.getChildCount() > desired.size()) {
            parent.removeViewAt(parent.getChildCount() - 1);
        }
    }

    static void applySpacing(LinearLayout group, boolean horizontal, int gap) {
        for (int i = 0; i < group.getChildCount(); i++) {
            View child = group.getChildAt(i);
            ViewGroup.LayoutParams raw = child.getLayoutParams();
            LinearLayout.LayoutParams params = raw instanceof LinearLayout.LayoutParams
                    ? (LinearLayout.LayoutParams) raw
                    : new LinearLayout.LayoutParams(
                            horizontal ? ViewGroup.LayoutParams.WRAP_CONTENT
                                    : ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.WRAP_CONTENT);
            int right = horizontal && i + 1 < group.getChildCount() ? gap : 0;
            int bottom = !horizontal && i + 1 < group.getChildCount() ? gap : 0;
            params.setMargins(0, 0, right, bottom);
            child.setLayoutParams(params);
        }
    }

    int themeColor(int attr, int fallback) {
        TypedValue value = new TypedValue();
        if (!context.getTheme().resolveAttribute(attr, value, true)) {
            return fallback;
        }
        if (value.type >= TypedValue.TYPE_FIRST_COLOR_INT
                && value.type <= TypedValue.TYPE_LAST_COLOR_INT) {
            return value.data;
        }
        if (value.resourceId != 0) {
            return ContextCompat.getColor(context, value.resourceId);
        }
        return value.data;
    }

    ColorStateList themeColorState(int attr, int fallback) {
        return ColorStateList.valueOf(themeColor(attr, fallback));
    }

    int themeResId(int attr) {
        TypedValue value = new TypedValue();
        return context.getTheme().resolveAttribute(attr, value, true) ? value.resourceId : 0;
    }

    int dp(int value) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, context.getResources().getDisplayMetrics()));
    }
}
