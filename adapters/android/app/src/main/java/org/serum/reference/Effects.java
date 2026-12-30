package org.serum.reference;

import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

final class Effects {
    private static final String TAG = "SerumEffects";
    private static final long MIN_TIMEOUT_MS = 1L;
    private static final long MAX_TIMEOUT_MS = 600_000L;
    private static final int MAX_SOCKET_TIMEOUT_MS = 30_000;
    private static final Set<String> ALLOWED_METHODS = Set.of(
            "GET", "POST", "PUT", "PATCH", "DELETE");

    interface Result {
        void complete(long id, String status, String value, String message);
        void completeHttp(long id, String status, long httpStatus, long bytes);
    }

    private static final class Request {
        final long id;
        final String scope;
        final long timeoutMs;
        final Runnable timeout;
        final AtomicReference<HttpURLConnection> connection = new AtomicReference<>();
        volatile boolean cancelled;
        volatile Future<?> future;

        Request(long id, String scope, long timeoutMs, Runnable timeout) {
            this.id = id;
            this.scope = scope;
            this.timeoutMs = timeoutMs;
            this.timeout = timeout;
        }
    }

    private static ThreadFactory daemonFactory(String prefix) {
        return runnable -> {
            Thread thread = new Thread(runnable, prefix);
            thread.setDaemon(true);
            return thread;
        };
    }

    private final ExecutorService storageWorkers =
            Executors.newSingleThreadExecutor(daemonFactory("serum-storage"));
    private final ExecutorService httpWorkers =
            Executors.newFixedThreadPool(2, daemonFactory("serum-http"));
    private final ExecutorService disconnectors;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Map<Long, Request> active = new HashMap<>();
    private final Set<Long> completed = new HashSet<>();
    private final SharedPreferences storage;
    private final SecretStore secrets;
    private final Result result;
    private final Runnable attention;
    private boolean closed;

    Effects(SharedPreferences storage, SharedPreferences secretPrefs,
            Result result, Runnable attention) {
        this.storage = storage;
        this.secrets = new SecretStore(secretPrefs);
        this.result = result;
        this.attention = attention;
        ThreadPoolExecutor pool = new ThreadPoolExecutor(
                0, 1, 30L, TimeUnit.SECONDS,
                new LinkedBlockingQueue<>(),
                daemonFactory("serum-http-cancel"));
        pool.allowCoreThreadTimeOut(true);
        this.disconnectors = pool;
    }

    void apply(JSONObject root, JSONArray effects) {
        Set<String> alive = new HashSet<>();
        alive.add("app");
        collect(root, alive);

        List<Request> toCancel = new ArrayList<>();
        synchronized (this) {
            if (closed) return;
            for (Request request : active.values()) {
                if (request.scope.startsWith("screen.") && !alive.contains(request.scope)) {
                    toCancel.add(request);
                }
            }
        }
        for (Request request : toCancel) {
            finish(request, "cancelled", null, null, false, 0, 0);
        }
        if (effects == null) return;
        for (int i = 0; i < effects.length(); i++) {
            JSONObject effect = effects.optJSONObject(i);
            if (effect != null) submit(effect);
        }
    }

    private static void collect(JSONObject node, Set<String> alive) {
        if (node == null) return;
        String id = node.optString("id", "");
        if (!id.isEmpty()) alive.add(id);
        JSONArray children = node.optJSONArray("children");
        if (children == null) return;
        for (int i = 0; i < children.length(); i++) {
            collect(children.optJSONObject(i), alive);
        }
    }

    private void submit(JSONObject effect) {
        long id = effect.optLong("request_id", 0L);
        if (id <= 0L) {
            Log.w(TAG, "Ignoring effect with invalid request_id: " + id);
            return;
        }
        long timeoutMs = Math.max(MIN_TIMEOUT_MS,
                Math.min(effect.optLong("timeout_ms", 10_000L), MAX_TIMEOUT_MS));
        String scope = effect.optString("scope", "app");
        String kind = effect.optString("kind", "");
        JSONObject payload = effect.optJSONObject("payload");

        final Request[] holder = new Request[1];
        Request request = new Request(id, scope, timeoutMs, () -> {
            Request current = holder[0];
            if (current != null) finish(current, "timeout", null, null, false, 0, 0);
        });
        holder[0] = request;

        synchronized (this) {
            if (closed || active.containsKey(id) || completed.contains(id)) return;
            active.put(id, request);
        }
        main.postDelayed(request.timeout, timeoutMs);

        if ("reference.attention".equals(kind)) {
            try {
                attention.run();
                finish(request, "success", null, null, false, 0, 0);
            } catch (Exception error) {
                finish(request, "failure", null, errorMessage(error), false, 0, 0);
            }
            return;
        }

        ExecutorService executor = "http.request".equals(kind) ? httpWorkers : storageWorkers;
        try {
            Future<?> future = executor.submit(() -> run(request, kind, payload));
            boolean cancelNow;
            synchronized (this) {
                request.future = future;
                cancelNow = request.cancelled;
            }
            if (cancelNow) cancelTransport(request);
        } catch (RejectedExecutionException error) {
            finish(request, "cancelled", null, null, false, 0, 0);
        }
    }

    private void run(Request request, String kind, JSONObject payload) {
        try {
            if (request.cancelled || Thread.currentThread().isInterrupted()) return;
            if (payload == null) throw new IllegalArgumentException("Missing effect payload");
            String value = null;
            switch (kind) {
                case "storage.set":
                    setStorage(requireString(payload, "key", true),
                            requireString(payload, "value", false));
                    break;
                case "storage.get":
                    value = storage.getString("value." + requireString(payload, "key", true), null);
                    if (value == null) throw new IllegalStateException("No stored value");
                    break;
                case "storage.remove":
                    if (!storage.edit().remove("value." + requireString(payload, "key", true)).commit()) {
                        throw new IllegalStateException("Could not remove value");
                    }
                    break;
                case "secret.set":
                    secrets.put(requireString(payload, "key", true),
                            requireString(payload, "value", false));
                    break;
                case "secret.get":
                    value = secrets.get(requireString(payload, "key", true));
                    break;
                case "secret.delete":
                    secrets.delete(requireString(payload, "key", true));
                    break;
                case "http.request": {
                    long[] response = http(request, payload);
                    finish(request, "success", null, null, true, response[0], response[1]);
                    return;
                }
                default:
                    throw new IllegalArgumentException(
                            "Unsupported effect '" + kind + "' on android.");
            }
            finish(request, "success", value, null, false, 0, 0);
        } catch (Exception error) {
            if (!request.cancelled) {
                finish(request, "failure", null, errorMessage(error), false, 0, 0);
            }
        }
    }

    private void setStorage(String key, String value) {
        if (!storage.edit().putString("value." + key, value).commit()) {
            throw new IllegalStateException("Could not save value");
        }
    }

    private static String requireString(JSONObject payload, String name, boolean nonEmpty) {
        Object raw = payload.opt(name);
        if (!(raw instanceof String)) {
            throw new IllegalArgumentException("Effect prop '" + name + "' must be a string");
        }
        String text = (String) raw;
        if (nonEmpty && text.isEmpty()) {
            throw new IllegalArgumentException("Effect prop '" + name + "' must not be empty");
        }
        return text;
    }

    private long[] http(Request request, JSONObject payload) throws Exception {
        String rawUrl = requireString(payload, "url", true);
        URL url = new URL(rawUrl);
        if (!"https".equalsIgnoreCase(url.getProtocol())
                || url.getHost() == null || url.getHost().isEmpty()) {
            throw new IllegalArgumentException("HTTPS URL with host required");
        }
        String method = payload.optString("method", "GET");
        if (!ALLOWED_METHODS.contains(method)) {
            throw new IllegalArgumentException("Unsupported HTTP method: " + method);
        }
        checkCancelled(request);
        int socketTimeout = (int) Math.max(1L, Math.min(request.timeoutMs, MAX_SOCKET_TIMEOUT_MS));
        HttpURLConnection connection = (HttpURLConnection) url.openConnection();
        request.connection.set(connection);
        connection.setInstanceFollowRedirects(false);
        connection.setConnectTimeout(socketTimeout);
        connection.setReadTimeout(socketTimeout);
        connection.setRequestMethod(method);
        try {
            checkCancelled(request);
            String body = payload.has("body") && !payload.isNull("body")
                    ? payload.optString("body", "") : "";
            if (!body.isEmpty() && ("POST".equals(method) || "PUT".equals(method) || "PATCH".equals(method))) {
                byte[] bodyBytes = body.getBytes(StandardCharsets.UTF_8);
                connection.setDoOutput(true);
                connection.setFixedLengthStreamingMode(bodyBytes.length);
                try (OutputStream output = connection.getOutputStream()) {
                    checkCancelled(request);
                    output.write(bodyBytes);
                }
            }
            int status = connection.getResponseCode();
            if (status < 200 || status >= 300) {
                throw new IllegalStateException("HTTP " + status);
            }
            long count = 0;
            try (InputStream input = connection.getInputStream()) {
                if (input != null) {
                    byte[] buffer = new byte[8192];
                    int read;
                    while ((read = input.read(buffer)) != -1) {
                        checkCancelled(request);
                        count += read;
                    }
                }
            }
            checkCancelled(request);
            return new long[]{status, count};
        } finally {
            request.connection.compareAndSet(connection, null);
            connection.disconnect();
        }
    }

    private static void checkCancelled(Request request) throws InterruptedException {
        if (request.cancelled || Thread.currentThread().isInterrupted()) {
            throw new InterruptedException("Effect cancelled");
        }
    }

    private void cancelTransport(Request request) {
        Future<?> future = request.future;
        if (future != null) future.cancel(true);
        HttpURLConnection connection = request.connection.getAndSet(null);
        if (connection != null) {
            try {
                disconnectors.execute(connection::disconnect);
            } catch (RejectedExecutionException ignored) {
                // Executor already shut down during activity teardown.
            }
        }
    }

    private void finish(Request request, String status, String value, String message,
                        boolean isHttp, long httpStatus, long bytes) {
        synchronized (this) {
            if (active.remove(request.id) != request) return;
            completed.add(request.id);
            request.cancelled = true;
        }
        main.removeCallbacks(request.timeout);
        if (!"success".equals(status)) cancelTransport(request);
        if (isHttp) {
            result.completeHttp(request.id, status, httpStatus, bytes);
        } else {
            result.complete(request.id, status, value, message);
        }
    }

    void cancelAll() {
        List<Request> pending;
        synchronized (this) {
            pending = new ArrayList<>(active.values());
            active.clear();
            for (Request request : pending) {
                request.cancelled = true;
                completed.add(request.id);
            }
        }
        for (Request request : pending) {
            main.removeCallbacks(request.timeout);
            cancelTransport(request);
        }
    }

    void reset() {
        cancelAll();
        synchronized (this) {
            completed.clear();
        }
    }

    void close() {
        synchronized (this) {
            closed = true;
        }
        cancelAll();
        storageWorkers.shutdownNow();
        httpWorkers.shutdownNow();
        disconnectors.shutdown();
    }

    private static String errorMessage(Exception error) {
        String message = error.getMessage();
        return (message == null || message.isEmpty()) ? error.getClass().getSimpleName() : message;
    }
}
