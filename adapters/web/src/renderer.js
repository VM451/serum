import { NodeKind, SPACING_PX, propBool, propNum, propStr, propTable } from "./protocol.js";
import {
    collectShortcuts,
    formatShortcutHint,
    isEditableElement,
    parseShortcut,
    renderCustomControl,
    renderFieldControl,
    renderImageControl,
    renderListControl,
    renderNavigationControl,
    renderProgressControl,
    shortcutMatches,
} from "./renderer_controls.js";

function findFirstByKind(root, kind) {
    if (!root) return undefined;
    if (root.kind === kind) return root;
    for (const child of root.children) {
        const hit = findFirstByKind(child, kind);
        if (hit) return hit;
    }
    return undefined;
}

export class WebRenderer {
    constructor({ container, headerEl, bannerEl, attentionEl, handlers }) {
        this.container = container;
        this.headerEl = headerEl;
        this.bannerEl = bannerEl;
        this.attentionEl = attentionEl;
        this.handlers = handlers;
        this.fieldElements = new Map();
        this.isMac = /Mac|iPhone|iPad|iPod/i.test(globalThis.navigator?.platform ?? "");
        this.activeModalKey = null;
        this.dialogEl = null;
        this.shortcuts = [];
        this.pendingRender = null;

        this.keydownListener = (event) => this.handleKeydown(event);
        document.addEventListener("keydown", this.keydownListener);
    }

    dispose() {
        document.removeEventListener("keydown", this.keydownListener);
        this.closeModal();
    }

    handleKeydown(event) {
        if (isEditableElement(document.activeElement)) return;
        for (const entry of this.shortcuts) {
            const spec = parseShortcut(entry.shortcut, this.isMac);
            if (spec && shortcutMatches(event, spec)) {
                event.preventDefault();
                this.handlers.onPress(entry.id);
                return;
            }
        }
    }

    announceAttention(message) {
        if (!this.attentionEl) return;
        this.attentionEl.textContent = "";
        globalThis.setTimeout(() => {
            this.attentionEl.textContent = message;
        }, 10);
    }

    renderBanner({ notification, busy }) {
        if (!this.bannerEl) return;
        this.bannerEl.replaceChildren();
        this.container.setAttribute("aria-busy", busy ? "true" : "false");

        if (notification) {
            const alert = document.createElement("div");
            alert.className = "serum-banner";
            alert.setAttribute("role", "alert");
            const text = document.createElement("p");
            text.textContent = notification;
            const dismiss = document.createElement("button");
            dismiss.type = "button";
            dismiss.className = "serum-btn";
            dismiss.textContent = "Dismiss";
            dismiss.addEventListener("click", () => this.handlers.onDismissNotification());
            alert.append(text, dismiss);
            this.bannerEl.append(alert);
        }

        if (busy) {
            const status = document.createElement("div");
            status.className = "serum-busy";
            status.setAttribute("role", "status");
            status.textContent = "Serum core is processing...";
            this.bannerEl.append(status);
        }
    }

    renderStartupError(message) {
        this.closeModal();
        this.headerEl.replaceChildren();
        const title = document.createElement("h1");
        title.className = "serum-brand";
        title.textContent = "Serum Reference";
        this.headerEl.append(title);

        const panel = document.createElement("main");
        panel.className = "serum-error-panel";
        panel.id = "main-content";
        const heading = document.createElement("h2");
        heading.textContent = "Serum could not start";
        const detail = document.createElement("p");
        detail.textContent = message;
        const meta = document.createElement("p");
        meta.className = "serum-caption";
        meta.textContent = "Platform: web";
        panel.append(heading, detail, meta);
        this.container.replaceChildren(panel);
    }

    renderFrame(frame, fieldCtx) {
        if (fieldCtx.isAnyFieldComposing?.()) {
            this.pendingRender = { frame, fieldCtx };
            return;
        }
        this.pendingRender = null;
        const prevFocusId = document.activeElement?.dataset?.nodeId ?? null;
        const locale = propStr(frame.root.props, "locale") ?? "en-US";
        const title = propStr(frame.root.props, "title") ?? "Serum";
        document.documentElement.lang = locale.split("-")[0] || "en";
        document.title = title;

        this.shortcuts = collectShortcuts(frame.root);
        let usedH1 = false;

        const ctx = {
            fieldElements: this.fieldElements,
            ...fieldCtx,
            onPress: (id) => this.handlers.onPress(id),
            onToggle: (id, checked) => this.handlers.onToggle(id, checked),
            onSelect: (id, key) => this.handlers.onSelect(id, key),
            onRange: (id, first, visible) => this.handlers.onRange(id, first, visible),
            onBack: (id) => this.handlers.onBack(id),
        };

        const renderNode = (node) => {
            switch (node.kind) {
                case NodeKind.text: {
                    const style = propStr(node.props, "style") ?? "body";
                    let el;
                    if (style === "title" && !usedH1) {
                        el = document.createElement("h1");
                        usedH1 = true;
                    } else if (style === "title") {
                        el = document.createElement("h2");
                    } else if (style === "subtitle" || style === "headline") {
                        el = document.createElement("h3");
                    } else if (style === "mono") {
                        el = document.createElement("code");
                    } else {
                        el = document.createElement("p");
                    }
                    el.className = `serum-text serum-text-${style}`;
                    el.textContent = propStr(node.props, "text") ?? "";
                    return el;
                }
                case NodeKind.button: {
                    const btn = document.createElement("button");
                    btn.type = "button";
                    btn.dataset.nodeId = node.id;
                    const role = propStr(node.props, "role") ?? "normal";
                    const emphasis = propStr(node.props, "emphasis") ?? "normal";
                    btn.className = `serum-btn serum-role-${role} serum-emphasis-${emphasis}`;
                    btn.disabled = propBool(node.props, "enabled") === false;
                    const label = propStr(node.props, "label") ?? "";
                    const shortcut = formatShortcutHint(propStr(node.props, "shortcut") ?? "", this.isMac);
                    btn.textContent = shortcut ? `${label} (${shortcut})` : label;
                    btn.setAttribute("aria-label", label);
                    btn.addEventListener("click", () => ctx.onPress(node.id));
                    return btn;
                }
                case NodeKind.textField:
                case NodeKind.secureField:
                    return renderFieldControl(node, ctx);
                case NodeKind.toggle: {
                    const label = document.createElement("label");
                    label.className = "serum-toggle";
                    const input = document.createElement("input");
                    input.type = "checkbox";
                    input.dataset.nodeId = node.id;
                    input.checked = propBool(node.props, "checked") ?? false;
                    input.addEventListener("change", () => ctx.onToggle(node.id, input.checked));
                    const span = document.createElement("span");
                    span.textContent = propStr(node.props, "label") ?? "";
                    label.append(input, span);
                    return label;
                }
                case NodeKind.picker: {
                    const wrap = document.createElement("div");
                    wrap.className = "serum-field";
                    const label = document.createElement("label");
                    const id = `picker-${node.id.replace(/[^A-Za-z0-9_-]/g, "_")}`;
                    label.htmlFor = id;
                    label.className = "serum-field-label";
                    label.textContent = propStr(node.props, "label") ?? "";
                    const select = document.createElement("select");
                    select.id = id;
                    select.dataset.nodeId = node.id;
                    select.className = "serum-select";
                    const selected = propStr(node.props, "selected") ?? "";
                    for (const row of propTable(node.props, "options") ?? []) {
                        const key = propStr(row, "key") ?? "";
                        const opt = document.createElement("option");
                        opt.value = key;
                        opt.textContent = propStr(row, "label") ?? key;
                        opt.selected = key === selected;
                        select.append(opt);
                    }
                    select.addEventListener("change", () => ctx.onSelect(node.id, select.value));
                    wrap.append(label, select);
                    return wrap;
                }
                case NodeKind.list:
                    return renderListControl(node, ctx);
                case NodeKind.stack: {
                    const dir = propStr(node.props, "direction") ?? "vertical";
                    const step = propNum(node.props, "spacing") ?? 2;
                    const div = document.createElement("div");
                    div.className = `serum-stack serum-stack-${dir}`;
                    if (node.id.startsWith("screen.")) div.classList.add("serum-screen");
                    div.style.gap = `${SPACING_PX[step] ?? 8}px`;
                    for (const child of node.children) div.append(renderNode(child));
                    return div;
                }
                case NodeKind.spacer: {
                    const spacer = document.createElement("div");
                    spacer.className = "serum-spacer";
                    spacer.setAttribute("aria-hidden", "true");
                    return spacer;
                }
                case NodeKind.scroll: {
                    const axis = propStr(node.props, "axis") ?? "vertical";
                    const scroll = document.createElement("div");
                    scroll.className = `serum-scroll serum-scroll-${axis}`;
                    for (const child of node.children) scroll.append(renderNode(child));
                    return scroll;
                }
                case NodeKind.image:
                    return renderImageControl(node);
                case NodeKind.progress:
                    return renderProgressControl(node);
                case NodeKind.navigation:
                    return renderNavigationControl(node, ctx, renderNode);
                case NodeKind.custom:
                    return renderCustomControl(node);
                default:
                    return document.createDocumentFragment();
            }
        };

        const toolbar = findFirstByKind(frame.root, NodeKind.toolbar);
        const menu = findFirstByKind(frame.root, NodeKind.menu);
        this.renderHeader(title, toolbar, menu, ctx);

        const activeFieldIds = new Set();
        const markFields = (n) => {
            if (n.kind === NodeKind.textField || n.kind === NodeKind.secureField) activeFieldIds.add(n.id);
            for (const c of n.children) markFields(c);
        };
        markFields(frame.root);
        for (const id of this.fieldElements.keys()) {
            if (!activeFieldIds.has(id)) this.fieldElements.delete(id);
        }

        const content = document.createDocumentFragment();
        for (const child of frame.root.children) {
            if ([NodeKind.toolbar, NodeKind.menu, NodeKind.dialog, NodeKind.sheet].includes(child.kind)) continue;
            content.append(renderNode(child));
        }
        this.container.replaceChildren(content);

        if (!usedH1) {
            const fallbackHeading = this.headerEl.querySelector(".serum-brand");
            if (fallbackHeading) {
                const h1 = document.createElement("h1");
                h1.className = "serum-brand";
                h1.textContent = fallbackHeading.textContent;
                fallbackHeading.replaceWith(h1);
            }
        }

        if (prevFocusId) {
            const match = Array.from(document.querySelectorAll("[data-node-id]")).find(
                (el) => el.dataset.nodeId === prevFocusId
            );
            if (match && document.activeElement !== match) {
                try { match.focus({ preventScroll: true }); } catch { /* Focus restore is best effort. */ }
            }
        }

        const dialog = findFirstByKind(frame.root, NodeKind.dialog);
        const sheet = findFirstByKind(frame.root, NodeKind.sheet);
        this.syncModal(dialog ?? sheet ?? null, renderNode);
    }

    flushPendingRender() {
        if (!this.pendingRender) return;
        const { frame, fieldCtx } = this.pendingRender;
        this.pendingRender = null;
        this.renderFrame(frame, fieldCtx);
    }

    renderHeader(title, toolbar, menu, ctx) {
        this.headerEl.replaceChildren();
        const brand = document.createElement("span");
        brand.className = "serum-brand";
        brand.textContent = title;
        this.headerEl.append(brand);

        const navWrap = document.createElement("div");
        navWrap.className = "serum-header-actions";
        if (toolbar) {
            for (const item of toolbar.children) {
                const btn = document.createElement("button");
                btn.type = "button";
                btn.dataset.nodeId = item.id;
                const role = propStr(item.props, "role") ?? "normal";
                btn.className = `serum-btn serum-toolbar-btn serum-role-${role}`;
                const label = propStr(item.props, "label") ?? "";
                const shortcut = formatShortcutHint(propStr(item.props, "shortcut") ?? "", this.isMac);
                btn.textContent = label;
                if (shortcut) btn.title = `${label} (${shortcut})`;
                btn.addEventListener("click", () => ctx.onPress(item.id));
                navWrap.append(btn);
            }
        }
        if (menu && menu.children.length > 0) {
            const details = document.createElement("details");
            details.className = "serum-menu";
            const summary = document.createElement("summary");
            summary.className = "serum-btn";
            summary.textContent = "Menu";
            const menuList = document.createElement("div");
            menuList.className = "serum-menu-list";
            menuList.setAttribute("role", "menu");
            for (const item of menu.children) {
                const btn = document.createElement("button");
                btn.type = "button";
                btn.setAttribute("role", "menuitem");
                btn.className = `serum-menu-item serum-role-${propStr(item.props, "role") ?? "normal"}`;
                btn.textContent = propStr(item.props, "label") ?? "";
                btn.addEventListener("click", () => {
                    details.open = false;
                    ctx.onPress(item.id);
                });
                menuList.append(btn);
            }
            details.append(summary, menuList);
            navWrap.append(details);
        }
        const inspectBtn = document.createElement("button");
        inspectBtn.type = "button";
        inspectBtn.className = "serum-btn";
        inspectBtn.textContent = "Inspect";
        inspectBtn.addEventListener("click", () => this.handlers.onInspect());
        navWrap.append(inspectBtn);

        this.headerEl.append(navWrap);
    }

    syncModal(modalNode, renderNode) {
        if (!modalNode) {
            this.closeModal();
            return;
        }
        const title = propStr(modalNode.props, "title") ?? "";
        const key = `${modalNode.kind}:${modalNode.id}:${title}`;
        if (this.activeModalKey === key && this.dialogEl?.open) return;
        this.closeModal();

        const el = document.createElement("dialog");
        el.className = modalNode.kind === NodeKind.sheet ? "serum-dialog serum-sheet" : "serum-dialog";
        el.setAttribute("aria-label", title);
        el.addEventListener("cancel", (event) => {
            event.preventDefault();
            this.handlers.onDismissModal(modalNode.id);
        });

        const heading = document.createElement("h2");
        heading.textContent = title;
        el.append(heading);

        if (modalNode.kind === NodeKind.dialog) {
            const msg = document.createElement("p");
            msg.textContent = propStr(modalNode.props, "message") ?? "";
            const actions = document.createElement("div");
            actions.className = "serum-dialog-actions";
            for (const act of propTable(modalNode.props, "actions") ?? []) {
                const actKey = propStr(act, "key") ?? "";
                const btn = document.createElement("button");
                btn.type = "button";
                btn.className = `serum-btn serum-role-${propStr(act, "role") ?? "normal"}`;
                btn.textContent = propStr(act, "label") ?? actKey;
                btn.addEventListener("click", () => this.handlers.onDialogAction(modalNode.id, actKey));
                actions.append(btn);
            }
            el.append(msg, actions);
        } else {
            for (const child of modalNode.children) el.append(renderNode(child));
            const actions = document.createElement("div");
            actions.className = "serum-dialog-actions";
            const closeBtn = document.createElement("button");
            closeBtn.type = "button";
            closeBtn.className = "serum-btn";
            closeBtn.textContent = "Close";
            closeBtn.addEventListener("click", () => this.handlers.onDismissModal(modalNode.id));
            actions.append(closeBtn);
            el.append(actions);
        }

        document.body.append(el);
        this.dialogEl = el;
        this.activeModalKey = key;
        if (typeof el.showModal === "function") el.showModal();
        else el.setAttribute("open", "");
    }

    closeModal() {
        if (this.dialogEl) {
            try { if (this.dialogEl.open && typeof this.dialogEl.close === "function") this.dialogEl.close(); } catch { /* Already closed. */ }
            this.dialogEl.remove();
            this.dialogEl = null;
        }
        this.activeModalKey = null;
    }

    showInspector(jsonText) {
        const dialog = document.createElement("dialog");
        dialog.className = "serum-dialog serum-inspector";
        dialog.setAttribute("aria-label", "Serum tree inspector");
        const header = document.createElement("div");
        header.className = "serum-inspector-header";
        const heading = document.createElement("h2");
        heading.textContent = "Tree inspector";
        const closeBtn = document.createElement("button");
        closeBtn.type = "button";
        closeBtn.className = "serum-btn";
        closeBtn.textContent = "Close";
        closeBtn.addEventListener("click", () => dialog.close());
        header.append(heading, closeBtn);
        const pre = document.createElement("pre");
        pre.className = "serum-inspector-pre";
        pre.textContent = jsonText;
        dialog.append(header, pre);
        dialog.addEventListener("close", () => dialog.remove());
        document.body.append(dialog);
        if (typeof dialog.showModal === "function") dialog.showModal();
        else dialog.setAttribute("open", "");
    }
}
