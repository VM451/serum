package org.serum.reference;

import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Base64;
import android.util.Log;

import androidx.activity.EdgeToEdge;
import androidx.activity.OnBackPressedCallback;
import androidx.appcompat.app.AppCompatActivity;

import com.google.android.material.color.DynamicColors;

import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends AppCompatActivity {
    private static final String TAG = "Serum";
    private static final long WATCHDOG_MS = 2_000L;
    private static final int MAX_RECOVERY_ATTEMPTS = 4;

    private final ExecutorService core = Executors.newSingleThreadExecutor(runnable -> {
        Thread thread = new Thread(runnable, "serum-core");
        thread.setDaemon(true);
        return thread;
    });
    private final Handler main = new Handler(Looper.getMainLooper());

    private AppShell shell;
    private ViewRenderer renderer;
    private SharedPreferences appPrefs;
    private Effects effects;

    private long session;
    private long appliedSequence;
    private byte[] lastGoodSnapshot;
    private int recoveryAttempts;
    private boolean restoreAttempted;
    private volatile boolean closing;

    @Override
    protected void onCreate(Bundle state) {
        EdgeToEdge.enable(this);
        super.onCreate(state);
        DynamicColors.applyToActivityIfAvailable(this);

        appPrefs = getSharedPreferences("serum", MODE_PRIVATE);
        SharedPreferences storagePrefs = getSharedPreferences("serum.storage", MODE_PRIVATE);
        SharedPreferences secretPrefs = getSharedPreferences("serum.secrets", MODE_PRIVATE);

        shell = new AppShell(this, this::handleBackNavigation, nodeId -> {
            if (closing) return;
            core.execute(() -> dispatchOnCore(nodeId,
                    () -> NativeCore.dispatch(session, NativeCore.EVENT_PRESS,
                            NativeCore.utf8(nodeId), null, 0, 0)));
        });
        setContentView(shell.root());
        shell.attachInsets();

        renderer = new ViewRenderer(this, new ViewRenderer.EventSink() {
            @Override
            public void send(int kind, String node, String text, long num1, long num2) {
                if (closing) return;
                core.execute(() -> dispatchOnCore(node,
                        () -> NativeCore.dispatch(session, kind, NativeCore.utf8(node),
                                NativeCore.utf8(text), num1, num2)));
            }

            @Override
            public void sendToggle(String node, boolean checked) {
                if (closing) return;
                core.execute(() -> dispatchOnCore(node,
                        () -> NativeCore.dispatchToggle(session, NativeCore.utf8(node), checked)));
            }
        });
        renderer.setChrome(shell::updateToolbar, shell.chromeSlots());

        effects = new Effects(storagePrefs, secretPrefs, new Effects.Result() {
            @Override
            public void complete(long id, String status, String value, String message) {
                if (closing) return;
                core.execute(() -> dispatchOnCore("app",
                        () -> NativeCore.dispatchEffectResult(session, id, NativeCore.utf8(status),
                                NativeCore.utf8(value), NativeCore.utf8(message))));
            }

            @Override
            public void completeHttp(long id, String status, long httpStatus, long bytes) {
                if (closing) return;
                core.execute(() -> dispatchOnCore("app",
                        () -> NativeCore.dispatchHttpResult(session, id, NativeCore.utf8(status),
                                httpStatus, bytes)));
            }
        }, () -> main.post(() -> {
            if (!closing && shell != null) shell.showNotice("Attention requested");
        }));

        getOnBackPressedDispatcher().addCallback(this, new OnBackPressedCallback(true) {
            @Override
            public void handleOnBackPressed() {
                if (!handleBackNavigation()) {
                    setEnabled(false);
                    getOnBackPressedDispatcher().onBackPressed();
                    setEnabled(true);
                }
            }
        });

        byte[] saved = decodeSavedSnapshot(appPrefs.getString("snapshot", null));
        lastGoodSnapshot = saved;
        core.execute(() -> startSession(saved, saved == null ? "start" : "resume"));
    }

    @FunctionalInterface
    private interface CoreCall {
        byte[] run();
    }

    private void startSession(byte[] saved, String lifecycleName) {
        if (closing) return;
        try {
            Configuration config = getResources().getConfiguration();
            boolean dark = (config.uiMode & Configuration.UI_MODE_NIGHT_MASK)
                    == Configuration.UI_MODE_NIGHT_YES;
            long textScale = Math.max(50L, Math.min(300L, Math.round(config.fontScale * 100f)));
            boolean reduceMotion = Settings.Global.getFloat(
                    getContentResolver(), Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f;
            long created = NativeCore.create(
                    saved, NativeCore.utf8(currentLocaleTag()), dark, textScale, reduceMotion, false);
            session = created;
            dispatchOnCore("app", () -> NativeCore.dispatchLifecycle(
                    session, NativeCore.utf8(lifecycleName), null, null));
        } catch (NativeCore.CoreTrapException trap) {
            handleTrap(trap);
        } catch (Exception error) {
            report(error);
        }
    }

    private void dispatchOnCore(String node, CoreCall call) {
        if (closing || session == 0) return;
        Runnable watchdog = () -> Log.w(TAG,
                "Dispatch watchdog exceeded " + WATCHDOG_MS + "ms for node " + node);
        main.postDelayed(watchdog, WATCHDOG_MS);
        try {
            byte[] output = call.run();
            if (output == null || output.length == 0) {
                throw new IllegalStateException("Serum core rejected event for node " + node);
            }
            JSONObject frame = new JSONObject(new String(output, StandardCharsets.UTF_8));
            byte[] snapshot = NativeCore.snapshot(session);
            if (snapshot != null && snapshot.length > 0) lastGoodSnapshot = snapshot;
            recoveryAttempts = 0;
            restoreAttempted = false;
            main.post(() -> apply(frame));
        } catch (NativeCore.CoreTrapException trap) {
            handleTrap(trap);
        } catch (Exception error) {
            report(error);
        } finally {
            main.removeCallbacks(watchdog);
        }
    }

    private void handleTrap(NativeCore.CoreTrapException trap) {
        Log.e(TAG, "Core trap (code " + trap.trapCode + "): " + trap.getMessage());
        if (session != 0) {
            NativeCore.destroy(session);
            session = 0;
        }
        effects.reset();
        recoveryAttempts++;
        if (recoveryAttempts > MAX_RECOVERY_ATTEMPTS) {
            showTerminalError("Serum core stopped after " + MAX_RECOVERY_ATTEMPTS
                    + " trap recovery attempts: " + trap.getMessage());
            return;
        }
        byte[] nextSnapshot;
        if (restoreAttempted) {
            quarantineBadSnapshot(lastGoodSnapshot);
            lastGoodSnapshot = null;
            restoreAttempted = false;
            nextSnapshot = null;
        } else {
            restoreAttempted = true;
            nextSnapshot = lastGoodSnapshot;
        }
        main.post(() -> {
            if (closing || isFinishing() || isDestroyed()) return;
            appliedSequence = 0;
            renderer.clearState();
            if (shell != null) shell.showNotice("Core trapped; attempting recovery");
        });
        startSession(nextSnapshot, "resume");
    }

    private void quarantineBadSnapshot(byte[] bad) {
        if (bad == null || bad.length == 0) return;
        File target = new File(getFilesDir(), "state.bad.snap");
        try (FileOutputStream out = new FileOutputStream(target)) {
            out.write(bad);
        } catch (Exception error) {
            Log.w(TAG, "Could not write state.bad.snap: " + error.getMessage());
        }
    }

    private void apply(JSONObject frame) {
        if (closing) return;
        try {
            long sequence = frame.getLong("sequence");
            if (sequence <= appliedSequence) return;
            JSONObject root = frame.getJSONObject("root");
            renderer.renderRoot(shell.content(), root);
            appliedSequence = sequence;
            effects.apply(root, frame.optJSONArray("effects"));
        } catch (Exception error) {
            report(error);
        }
    }

    private void report(Exception error) {
        Log.e(TAG, "Host error: " + error.getMessage(), error);
        main.post(() -> {
            if (closing || isFinishing() || isDestroyed() || shell == null) return;
            String message = error.getMessage();
            shell.showError(message == null ? error.getClass().getSimpleName() : message);
        });
    }

    private void showTerminalError(String message) {
        main.post(() -> {
            if (closing || isFinishing() || isDestroyed() || shell == null) return;
            renderer.clearState();
            shell.showTerminalError(message);
        });
    }

    private boolean handleBackNavigation() {
        if (renderer == null) return false;
        if (renderer.hasOpenDialog()) {
            renderer.cancelDialog();
            return true;
        }
        String navId = renderer.activeNavId();
        if (navId != null && renderer.activeNavDepth() > 1 && !closing) {
            core.execute(() -> dispatchOnCore(navId,
                    () -> NativeCore.dispatch(session, NativeCore.EVENT_BACK,
                            NativeCore.utf8(navId), null, 0, 0)));
            return true;
        }
        return false;
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (closing) return;
        boolean dark = (newConfig.uiMode & Configuration.UI_MODE_NIGHT_MASK)
                == Configuration.UI_MODE_NIGHT_YES;
        String locale = newConfig.getLocales().isEmpty()
                ? currentLocaleTag()
                : sanitizeLocaleTag(newConfig.getLocales().get(0).toLanguageTag());
        core.execute(() -> {
            dispatchOnCore("app", () -> NativeCore.dispatchLifecycle(
                    session, NativeCore.utf8("appearance"),
                    NativeCore.utf8("appearance"),
                    NativeCore.utf8(dark ? "dark" : "light")));
            dispatchOnCore("app", () -> NativeCore.dispatchLifecycle(
                    session, NativeCore.utf8("locale"),
                    NativeCore.utf8("locale"),
                    NativeCore.utf8(locale)));
        });
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (closing) return;
        core.execute(() -> {
            if (session == 0) return;
            try {
                byte[] snapshot = NativeCore.snapshot(session);
                if (snapshot != null && snapshot.length > 0) {
                    lastGoodSnapshot = snapshot;
                    appPrefs.edit()
                            .putString("snapshot", Base64.encodeToString(snapshot, Base64.NO_WRAP))
                            .commit();
                }
            } catch (Exception error) {
                Log.w(TAG, "Snapshot save failed: " + error.getMessage());
            }
        });
    }

    @Override
    protected void onDestroy() {
        closing = true;
        if (renderer != null) renderer.clearState();
        if (effects != null) effects.close();
        core.execute(() -> {
            if (session != 0) {
                NativeCore.destroy(session);
                session = 0;
            }
        });
        core.shutdown();
        super.onDestroy();
    }

    private static byte[] decodeSavedSnapshot(String encoded) {
        if (encoded == null || encoded.isEmpty()) return null;
        try {
            return Base64.decode(encoded, Base64.NO_WRAP);
        } catch (IllegalArgumentException error) {
            Log.w(TAG, "Ignoring malformed saved snapshot");
            return null;
        }
    }

    private static String currentLocaleTag() {
        return sanitizeLocaleTag(Locale.getDefault().toLanguageTag());
    }

    private static String sanitizeLocaleTag(String tag) {
        return (tag == null || tag.isEmpty() || "und".equals(tag)) ? "en-US" : tag;
    }
}
