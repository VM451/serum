package org.serum.reference;

import android.app.Dialog;
import android.content.DialogInterface;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.appcompat.app.AlertDialog;
import androidx.core.widget.NestedScrollView;
import androidx.core.widget.TextViewCompat;

import com.google.android.material.R;
import com.google.android.material.bottomsheet.BottomSheetDialog;
import com.google.android.material.bottomsheet.BottomSheetDragHandleView;
import com.google.android.material.button.MaterialButton;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

final class ModalPresenter {
    private static final int[] BUTTON_IDS = {
            DialogInterface.BUTTON_POSITIVE,
            DialogInterface.BUTTON_NEGATIVE,
            DialogInterface.BUTTON_NEUTRAL
    };

    private final ViewStore store;
    private Dialog activeDialog;
    private String activeDialogId;

    ModalPresenter(ViewStore store) {
        this.store = store;
    }

    boolean hasOpenDialog() {
        return activeDialog != null && activeDialog.isShowing();
    }

    void cancelDialog() {
        if (activeDialog != null) {
            activeDialog.cancel();
        }
    }

    void dismissDialog() {
        if (activeDialog != null) {
            Dialog dialog = activeDialog;
            activeDialog = null;
            activeDialogId = null;
            dialog.setOnCancelListener(null);
            dialog.dismiss();
        }
    }

    void showDialog(String id, JSONObject props) throws JSONException {
        if (id.equals(activeDialogId) && hasOpenDialog()) return;
        dismissDialog();
        JSONArray actions = props.optJSONArray("actions");
        MaterialAlertDialogBuilder builder = new MaterialAlertDialogBuilder(store.context)
                .setTitle(props.optString("title"))
                .setMessage(props.optString("message"));
        boolean[] destructiveSlots = new boolean[3];
        if (actions != null && actions.length() > 0 && actions.length() <= 3) {
            assignDialogButtons(builder, id, actions, destructiveSlots);
        } else if (actions != null && actions.length() > 3) {
            String[] labels = new String[actions.length()];
            String[] keys = new String[actions.length()];
            for (int i = 0; i < actions.length(); i++) {
                JSONObject action = actions.getJSONObject(i);
                labels[i] = action.optString("label");
                keys[i] = action.optString("key");
            }
            builder.setItems(labels, (dialog, which) -> sendAction(id, keys[which]));
        }
        builder.setOnCancelListener(dialog -> {
            if (!id.equals(activeDialogId)) return;
            activeDialog = null;
            activeDialogId = null;
            store.sink.send(NativeCore.EVENT_DISMISS, id, null, 0, 0);
        });
        activeDialogId = id;
        AlertDialog dialog = builder.show();
        activeDialog = dialog;
        int errorColor = store.themeColor(R.attr.colorError, 0xFFBA1A1A);
        for (int i = 0; i < BUTTON_IDS.length; i++) {
            if (destructiveSlots[i]) {
                Button button = dialog.getButton(BUTTON_IDS[i]);
                if (button != null) button.setTextColor(errorColor);
            }
        }
    }

    void showSheet(String id, JSONObject props, List<View> children) {
        if (id.equals(activeDialogId) && hasOpenDialog()) return;
        dismissDialog();

        BottomSheetDialog dialog = new BottomSheetDialog(store.context);
        LinearLayout root = new LinearLayout(dialog.getContext());
        root.setOrientation(LinearLayout.VERTICAL);

        BottomSheetDragHandleView handle = new BottomSheetDragHandleView(dialog.getContext());
        root.addView(handle, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        String title = props.optString("title");
        if (!title.isEmpty()) {
            TextView titleView = new TextView(dialog.getContext());
            int titleStyle = store.themeResId(R.attr.textAppearanceTitleLarge);
            if (titleStyle != 0) TextViewCompat.setTextAppearance(titleView, titleStyle);
            titleView.setTextColor(store.themeColor(R.attr.colorOnSurface, 0xFF171C1E));
            titleView.setText(title);
            titleView.setPadding(store.dp(24), 0, store.dp(24), store.dp(12));
            root.addView(titleView, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }

        LinearLayout body = new LinearLayout(dialog.getContext());
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(store.dp(24), 0, store.dp(24), store.dp(12));
        ViewStore.reconcile(body, children);

        NestedScrollView scroll = new NestedScrollView(dialog.getContext());
        scroll.addView(body, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(scroll, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        LinearLayout footer = new LinearLayout(dialog.getContext());
        footer.setOrientation(LinearLayout.HORIZONTAL);
        footer.setGravity(Gravity.END);
        footer.setPadding(store.dp(16), store.dp(8), store.dp(16), store.dp(16));
        MaterialButton close = new MaterialButton(
                dialog.getContext(), null, androidx.appcompat.R.attr.borderlessButtonStyle);
        close.setText("Close");
        close.setAllCaps(false);
        close.setMinHeight(store.dp(48));
        close.setOnClickListener(v -> dialog.cancel());
        footer.addView(close);
        root.addView(footer, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        dialog.setCancelable(true);
        dialog.setCanceledOnTouchOutside(true);
        dialog.setOnCancelListener(d -> {
            if (!id.equals(activeDialogId)) return;
            activeDialog = null;
            activeDialogId = null;
            store.sink.send(NativeCore.EVENT_DISMISS, id, null, 0, 0);
        });
        dialog.setContentView(root);
        activeDialogId = id;
        activeDialog = dialog;
        dialog.show();
    }

    private void assignDialogButtons(MaterialAlertDialogBuilder builder, String id,
                                     JSONArray actions, boolean[] destructiveSlots)
            throws JSONException {
        JSONObject[] slots = new JSONObject[3];
        List<JSONObject> unassigned = new ArrayList<>();
        for (int i = 0; i < actions.length(); i++) {
            JSONObject action = actions.getJSONObject(i);
            String role = action.optString("role", "normal");
            if ("primary".equals(role) && slots[0] == null) slots[0] = action;
            else if ("destructive".equals(role) && slots[1] == null) slots[1] = action;
            else unassigned.add(action);
        }
        for (JSONObject action : unassigned) {
            for (int s = 0; s < slots.length; s++) {
                if (slots[s] == null) {
                    slots[s] = action;
                    break;
                }
            }
        }
        if (slots[0] != null) {
            String key = slots[0].optString("key");
            destructiveSlots[0] = "destructive".equals(slots[0].optString("role"));
            builder.setPositiveButton(slots[0].optString("label"), (d, w) -> sendAction(id, key));
        }
        if (slots[1] != null) {
            String key = slots[1].optString("key");
            destructiveSlots[1] = "destructive".equals(slots[1].optString("role"));
            builder.setNegativeButton(slots[1].optString("label"), (d, w) -> sendAction(id, key));
        }
        if (slots[2] != null) {
            String key = slots[2].optString("key");
            destructiveSlots[2] = "destructive".equals(slots[2].optString("role"));
            builder.setNeutralButton(slots[2].optString("label"), (d, w) -> sendAction(id, key));
        }
    }

    private void sendAction(String id, String key) {
        activeDialog = null;
        activeDialogId = null;
        store.sink.send(NativeCore.EVENT_ACTION, id, key, 0, 0);
    }
}
