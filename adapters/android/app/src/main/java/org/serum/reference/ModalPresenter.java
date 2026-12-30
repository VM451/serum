package org.serum.reference;

import android.app.AlertDialog;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

final class ModalPresenter {
    private final ViewStore store;
    private AlertDialog activeDialog;
    private String activeDialogId;

    ModalPresenter(ViewStore store) {
        this.store = store;
    }

    boolean hasOpenDialog() {
        return activeDialog != null && activeDialog.isShowing();
    }

    void cancelDialog() {
        if (activeDialog != null) {
            AlertDialog dialog = activeDialog;
            activeDialog = null;
            activeDialogId = null;
            dialog.cancel();
        }
    }

    void dismissDialog() {
        if (activeDialog != null) {
            AlertDialog dialog = activeDialog;
            activeDialog = null;
            activeDialogId = null;
            dialog.dismiss();
        }
    }

    void showDialog(String id, JSONObject props) throws JSONException {
        if (id.equals(activeDialogId) && hasOpenDialog()) return;
        dismissDialog();
        JSONArray actions = props.optJSONArray("actions");
        AlertDialog.Builder builder = new AlertDialog.Builder(store.context)
                .setTitle(props.optString("title"))
                .setMessage(props.optString("message"));
        if (actions != null && actions.length() > 0 && actions.length() <= 3) {
            assignDialogButtons(builder, id, actions);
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
            activeDialog = null;
            activeDialogId = null;
            store.sink.send(NativeCore.EVENT_DISMISS, id, null, 0, 0);
        });
        activeDialogId = id;
        activeDialog = builder.show();
    }

    void showSheet(String id, JSONObject props, List<View> children) {
        if (id.equals(activeDialogId) && hasOpenDialog()) return;
        dismissDialog();
        LinearLayout body = new LinearLayout(store.context);
        body.setOrientation(LinearLayout.VERTICAL);
        int pad = store.dp(16);
        body.setPadding(pad, pad, pad, pad);
        ViewStore.reconcile(body, children);
        ScrollView scroll = new ScrollView(store.context);
        scroll.addView(body);
        AlertDialog.Builder builder = new AlertDialog.Builder(store.context)
                .setTitle(props.optString("title"))
                .setView(scroll)
                .setOnCancelListener(dialog -> {
                    activeDialog = null;
                    activeDialogId = null;
                    store.sink.send(NativeCore.EVENT_DISMISS, id, null, 0, 0);
                });
        activeDialogId = id;
        activeDialog = builder.show();
    }

    private void assignDialogButtons(AlertDialog.Builder builder, String id, JSONArray actions)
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
            builder.setPositiveButton(slots[0].optString("label"), (d, w) -> sendAction(id, key));
        }
        if (slots[1] != null) {
            String key = slots[1].optString("key");
            builder.setNegativeButton(slots[1].optString("label"), (d, w) -> sendAction(id, key));
        }
        if (slots[2] != null) {
            String key = slots[2].optString("key");
            builder.setNeutralButton(slots[2].optString("label"), (d, w) -> sendAction(id, key));
        }
    }

    private void sendAction(String id, String key) {
        activeDialog = null;
        activeDialogId = null;
        store.sink.send(NativeCore.EVENT_ACTION, id, key, 0, 0);
    }
}
