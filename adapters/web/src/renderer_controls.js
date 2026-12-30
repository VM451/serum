import {
    LIST_DEFAULT_VISIBLE,
    LIST_VIRTUALIZE_THRESHOLD,
    PLATFORM_WEB,
    propBool,
    propNum,
    propStr,
    propStrs,
    propTable,
} from "./protocol.js";

const IMAGE_SIZES = { small: 32, medium: 64, large: 128 };

export function formatShortcutHint(shortcut, isMac) {
    if (!shortcut) return "";
    return shortcut.replaceAll("CmdOrCtrl", isMac ? "Cmd" : "Ctrl");
}

export function collectShortcuts(root, out = []) {
    if (!root) return out;
    const shortcut = propStr(root.props, "shortcut");
    if (shortcut && [3, 17, 19].includes(root.kind)) out.push({ id: root.id, shortcut });
    for (const child of root.children) collectShortcuts(child, out);
    return out;
}

export function parseShortcut(shortcut, isMac) {
    const parts = shortcut.split("+").map((p) => p.trim()).filter(Boolean);
    if (parts.length === 0) return null;
    const spec = { key: parts[parts.length - 1].toLowerCase(), meta: false, ctrl: false, alt: false, shift: false };
    for (let i = 0; i < parts.length - 1; i += 1) {
        const mod = parts[i].toLowerCase();
        if (mod === "cmdorctrl") { if (isMac) spec.meta = true; else spec.ctrl = true; }
        else if (mod === "cmd" || mod === "meta") spec.meta = true;
        else if (mod === "ctrl" || mod === "control") spec.ctrl = true;
        else if (mod === "alt" || mod === "option") spec.alt = true;
        else if (mod === "shift") spec.shift = true;
    }
    return spec;
}

export function shortcutMatches(event, spec) {
    return (
        event.metaKey === spec.meta &&
        event.ctrlKey === spec.ctrl &&
        event.altKey === spec.alt &&
        event.shiftKey === spec.shift &&
        event.key.toLowerCase() === spec.key
    );
}

export function isEditableElement(el) {
    if (!el) return false;
    const tag = el.tagName;
    return tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT" || el.isContentEditable;
}

export function renderFieldControl(node, ctx) {
    const secure = node.kind === 5;
    const labelText = propStr(node.props, "label") ?? node.id;
    const placeholder = propStr(node.props, "placeholder") ?? "";
    const enabled = propBool(node.props, "enabled") ?? true;

    const wrapper = document.createElement("div");
    wrapper.className = "serum-field";

    const label = document.createElement("label");
    const inputId = `field-${node.id.replace(/[^A-Za-z0-9_-]/g, "_")}`;
    label.htmlFor = inputId;
    label.className = "serum-field-label";
    label.textContent = labelText;

    let input = ctx.fieldElements.get(node.id);
    if (!input || input.type !== (secure ? "password" : "text")) {
        input = document.createElement("input");
        input.type = secure ? "password" : "text";
        input.id = inputId;
        input.dataset.nodeId = node.id;
        input.className = "serum-input";
        if (secure) input.autocomplete = "off";

        input.addEventListener("compositionstart", () => {
            ctx.onCompositionStart(node.id);
        });
        input.addEventListener("compositionend", (event) => {
            ctx.onCompositionEnd(node.id, input.value, event.data !== null);
        });
        input.addEventListener("input", () => {
            ctx.onFieldInput(node.id, input.value);
        });
        input.addEventListener("keydown", (event) => {
            if (event.key === "Enter" && !event.isComposing) {
                event.preventDefault();
                ctx.onFieldSubmit(node.id);
            }
        });
        input.addEventListener("focus", () => {
            if (!secure) ctx.onFieldFocus(node.id);
        });
        ctx.fieldElements.set(node.id, input);
    }

    input.placeholder = placeholder;
    input.disabled = !enabled;
    input.setAttribute("aria-label", labelText);

    const syncedText = ctx.getFieldText(node.id);
    if (!ctx.isFieldComposing(node.id) && input.value !== syncedText) {
        const start = input.selectionStart;
        const end = input.selectionEnd;
        input.value = syncedText;
        if (document.activeElement === input && start !== null && end !== null) {
            const clampedStart = Math.min(start, syncedText.length);
            const clampedEnd = Math.min(end, syncedText.length);
            try { input.setSelectionRange(clampedStart, clampedEnd); } catch { /* Input type may reject selection. */ }
        }
    }

    wrapper.append(label, input);
    return wrapper;
}

export function renderListControl(node, ctx) {
    const labelText = propStr(node.props, "label") ?? "List";
    const count = propNum(node.props, "count") ?? 0;
    const first = propNum(node.props, "first") ?? 0;
    const selected = propStr(node.props, "selected") ?? "";
    const rows = propTable(node.props, "rows") ?? [];
    const windowed = count > LIST_VIRTUALIZE_THRESHOLD;

    const section = document.createElement("section");
    section.className = "serum-list-section";
    section.setAttribute("aria-label", labelText);

    const listEl = document.createElement("ul");
    listEl.className = "serum-list";
    listEl.id = `list-${node.id.replace(/[^A-Za-z0-9_-]/g, "_")}`;
    listEl.setAttribute("role", "listbox");
    listEl.setAttribute("aria-label", labelText);

    if (rows.length === 0) {
        const empty = document.createElement("li");
        empty.className = "serum-empty-row";
        empty.textContent = "No rows in this range.";
        listEl.append(empty);
    } else {
        for (const row of rows) {
            const key = propStr(row, "key") ?? "";
            const rowLabel = propStr(row, "label") ?? key;
            const li = document.createElement("li");
            li.setAttribute("role", "option");
            li.setAttribute("aria-selected", key === selected ? "true" : "false");

            const btn = document.createElement("button");
            btn.type = "button";
            btn.className = key === selected ? "serum-list-row is-selected" : "serum-list-row";
            btn.dataset.nodeId = `${node.id}:${key}`;
            btn.textContent = rowLabel;
            btn.addEventListener("click", () => ctx.onSelect(node.id, key));
            li.append(btn);
            listEl.append(li);
        }
    }

    section.append(listEl);

    if (windowed) {
        const pager = document.createElement("div");
        pager.className = "serum-pager";
        const visible = LIST_DEFAULT_VISIBLE;
        const shownEnd = Math.min(count, first + rows.length);
        const summary = document.createElement("p");
        summary.className = "serum-range-summary";
        summary.textContent = `Showing rows ${first + 1} to ${shownEnd} of ${count.toLocaleString()}`;

        const controls = document.createElement("div");
        controls.className = "serum-pager-actions";

        const prevBtn = document.createElement("button");
        prevBtn.type = "button";
        prevBtn.className = "serum-btn";
        prevBtn.textContent = "Previous rows";
        prevBtn.disabled = first <= 0;
        prevBtn.setAttribute("aria-controls", listEl.id);
        prevBtn.addEventListener("click", () => {
            ctx.onRange(node.id, Math.max(0, first - visible), visible);
        });

        const nextBtn = document.createElement("button");
        nextBtn.type = "button";
        nextBtn.className = "serum-btn";
        nextBtn.textContent = "Next rows";
        nextBtn.disabled = shownEnd >= count;
        nextBtn.setAttribute("aria-controls", listEl.id);
        nextBtn.addEventListener("click", () => {
            ctx.onRange(node.id, Math.min(Math.max(0, count - visible), first + visible), visible);
        });

        controls.append(prevBtn, nextBtn);
        pager.append(summary, controls);
        section.append(pager);
    }

    return section;
}

export function renderImageControl(node) {
    const asset = propStr(node.props, "asset") ?? "";
    const alt = propStr(node.props, "alt") ?? "";
    const size = propStr(node.props, "size") ?? "medium";
    const px = IMAGE_SIZES[size] ?? 64;

    if (!asset) {
        const placeholder = document.createElement("div");
        placeholder.className = "serum-image-placeholder";
        placeholder.setAttribute("role", "img");
        placeholder.setAttribute("aria-label", alt);
        placeholder.textContent = alt;
        return placeholder;
    }

    const img = document.createElement("img");
    img.className = size === "fill" ? "serum-image is-fill" : "serum-image";
    img.src = asset;
    img.alt = alt;
    if (size !== "fill") {
        img.width = px;
        img.height = px;
    } else {
        img.width = 640;
        img.height = 360;
    }
    return img;
}

export function renderProgressControl(node) {
    const labelText = propStr(node.props, "label") ?? "Progress";
    const indeterminate = propBool(node.props, "indeterminate") ?? false;
    const value = propNum(node.props, "value") ?? 0;

    const wrap = document.createElement("div");
    wrap.className = "serum-progress";

    const id = `prog-${node.id.replace(/[^A-Za-z0-9_-]/g, "_")}`;
    const label = document.createElement("label");
    label.htmlFor = id;
    label.className = "serum-field-label";
    label.textContent = indeterminate ? labelText : `${labelText} (${value}%)`;

    const bar = document.createElement("progress");
    bar.id = id;
    bar.className = "serum-progress-bar";
    bar.max = 100;
    if (!indeterminate) bar.value = value;
    bar.setAttribute("aria-label", labelText);

    wrap.append(label, bar);
    return wrap;
}

export function renderCustomControl(node) {
    const name = propStr(node.props, "name") ?? "";
    if (name === "reference.status") {
        const state = propStr(node.props, "state") ?? "ok";
        const label = propStr(node.props, "label") ?? "Status";
        const detail = propStr(node.props, "detail") ?? "";
        const output = document.createElement("output");
        output.className = "serum-status";
        output.setAttribute("role", "status");
        output.dataset.state = state;
        const marker = document.createElement("span");
        marker.className = "serum-status-marker";
        marker.setAttribute("aria-hidden", "true");
        const text = document.createElement("span");
        text.textContent = detail ? `${label}: ${detail}` : label;
        output.append(marker, text);
        return output;
    }

    const err = document.createElement("p");
    err.className = "serum-inline-error";
    err.setAttribute("role", "alert");
    err.textContent = `Missing custom view '${name}' for platform ${PLATFORM_WEB}.`;
    return err;
}

export function renderNavigationControl(node, ctx, renderNode) {
    const items = propTable(node.props, "items") ?? [];
    const path = propStrs(node.props, "path") ?? [];
    const current = path[0] ?? "";

    const shell = document.createElement("div");
    shell.className = "serum-nav-shell";

    const nav = document.createElement("nav");
    nav.className = "serum-nav";
    nav.setAttribute("aria-label", "Sections");

    const desktopList = document.createElement("ul");
    desktopList.className = "serum-nav-list";
    for (const item of items) {
        const key = propStr(item, "key") ?? "";
        const label = propStr(item, "label") ?? key;
        const li = document.createElement("li");
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = key === current ? "serum-nav-btn is-active" : "serum-nav-btn";
        btn.dataset.nodeId = `${node.id}:${key}`;
        btn.textContent = label;
        if (key === current) btn.setAttribute("aria-current", "page");
        btn.addEventListener("click", () => ctx.onSelect(node.id, key));
        li.append(btn);
        desktopList.append(li);
    }

    const mobileWrap = document.createElement("div");
    mobileWrap.className = "serum-nav-mobile";
    const mobileLabel = document.createElement("label");
    mobileLabel.className = "serum-field-label";
    const safeNavId = `nav-select-${node.id.replace(/[^A-Za-z0-9_-]/g, "_")}`;
    mobileLabel.htmlFor = safeNavId;
    mobileLabel.textContent = "Section";
    const mobileSelect = document.createElement("select");
    mobileSelect.id = safeNavId;
    mobileSelect.className = "serum-select";
    for (const item of items) {
        const key = propStr(item, "key") ?? "";
        const opt = document.createElement("option");
        opt.value = key;
        opt.textContent = propStr(item, "label") ?? key;
        opt.selected = key === current;
        mobileSelect.append(opt);
    }
    mobileSelect.addEventListener("change", () => ctx.onSelect(node.id, mobileSelect.value));
    mobileWrap.append(mobileLabel, mobileSelect);

    nav.append(desktopList, mobileWrap);

    const main = document.createElement("main");
    main.className = "serum-main";
    main.id = "main-content";
    main.tabIndex = -1;

    if (path.length > 1) {
        const backBtn = document.createElement("button");
        backBtn.type = "button";
        backBtn.className = "serum-btn serum-back-btn";
        backBtn.textContent = "Back";
        backBtn.addEventListener("click", () => ctx.onBack(node.id));
        main.append(backBtn);
    }

    for (const child of node.children) {
        main.append(renderNode(child));
    }

    shell.append(nav, main);
    return shell;
}
