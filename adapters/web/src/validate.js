import {
    EFFECT_HTTP_REQUEST,
    EFFECT_SECRET_DELETE,
    EFFECT_SECRET_GET,
    EFFECT_SECRET_SET,
    EFFECT_STORAGE_GET,
    EFFECT_STORAGE_REMOVE,
    EFFECT_STORAGE_SET,
    EventKind,
    LIST_VIRTUALIZE_THRESHOLD,
    MAX_EFFECT_TIMEOUT_MS,
    MAX_FRAME_NODES,
    MAX_NODE_DEPTH,
    MIN_EFFECT_TIMEOUT_MS,
    MODALS_ALLOWED,
    NODE_KIND_NAMES,
    NodeKind,
    PROTOCOL_VERSION,
    DecodeError,
    propBool,
    propStr,
    propTable,
    propU64,
} from "./protocol.js";

const encoder = new TextEncoder();

const RAW_STYLE_KEYS = new Set([
    "color", "colour", "background", "foreground", "font", "font_size", "font_family", "tint", "accent",
]);

const ALLOWED_PROPS = Object.freeze({
    [NodeKind.root]: new Set(["title", "appearance", "locale"]),
    [NodeKind.text]: new Set(["text", "style"]),
    [NodeKind.button]: new Set(["label", "role", "emphasis", "shortcut", "enabled"]),
    [NodeKind.textField]: new Set(["label", "text", "revision", "placeholder", "enabled"]),
    [NodeKind.secureField]: new Set(["label", "revision", "enabled"]),
    [NodeKind.toggle]: new Set(["label", "checked"]),
    [NodeKind.picker]: new Set(["label", "options", "selected"]),
    [NodeKind.list]: new Set(["label", "count", "first", "rows", "selected"]),
    [NodeKind.stack]: new Set(["direction", "spacing"]),
    [NodeKind.spacer]: new Set(),
    [NodeKind.scroll]: new Set(["axis"]),
    [NodeKind.image]: new Set(["asset", "alt", "size"]),
    [NodeKind.progress]: new Set(["label", "value", "indeterminate"]),
    [NodeKind.dialog]: new Set(["title", "message", "actions", "kind"]),
    [NodeKind.sheet]: new Set(["title"]),
    [NodeKind.toolbar]: new Set(),
    [NodeKind.toolbarItem]: new Set(["label", "shortcut", "role"]),
    [NodeKind.menu]: new Set(),
    [NodeKind.menuItem]: new Set(["label", "shortcut", "role"]),
    [NodeKind.navigation]: new Set(["items", "path"]),
    [NodeKind.custom]: null,
});

const EXPECTED_EVENTS = Object.freeze({
    [NodeKind.button]: [EventKind.press],
    [NodeKind.toolbarItem]: [EventKind.press],
    [NodeKind.menuItem]: [EventKind.press],
    [NodeKind.textField]: [EventKind.change, EventKind.submit, EventKind.focus],
    [NodeKind.secureField]: [EventKind.change, EventKind.submit],
    [NodeKind.toggle]: [EventKind.change],
    [NodeKind.picker]: [EventKind.select],
    [NodeKind.list]: [EventKind.select, EventKind.range],
    [NodeKind.dialog]: [EventKind.dismiss, EventKind.action],
    [NodeKind.sheet]: [EventKind.dismiss],
    [NodeKind.navigation]: [EventKind.back, EventKind.select],
});

function isToken(text, maxLen = 128) {
    const len = encoder.encode(text).length;
    if (len === 0 || len > maxLen) return false;
    return /^[A-Za-z0-9._-]+$/.test(text);
}

function requireStr(props, key, allowEmpty = true) {
    const value = propStr(props, key);
    if (value === undefined) throw new DecodeError(`property '${key}' must be a string`);
    if (!allowEmpty && value.length === 0) throw new DecodeError(`property '${key}' must not be empty`);
    return value;
}

function requireName(props, key) {
    const value = requireStr(props, key, false);
    if (value.trim().length === 0) throw new DecodeError(`accessible name '${key}' is blank`);
}

function requireU64(props, key) {
    const value = propU64(props, key);
    if (value === undefined) throw new DecodeError(`property '${key}' must be a u64`);
    return value;
}

function requireBool(props, key) {
    const value = propBool(props, key);
    if (value === undefined) throw new DecodeError(`property '${key}' must be a bool`);
    return value;
}

function requireChoice(props, key, choices) {
    if (!props.has(key)) return;
    const value = requireStr(props, key);
    if (!choices.includes(value)) throw new DecodeError(`property '${key}' has invalid value '${value}'`);
}

function checkKeyedRows(rows, label) {
    const keys = new Set();
    for (const row of rows) {
        const key = requireStr(row, "key", false);
        if (keys.has(key)) throw new DecodeError(`${label}: duplicate key '${key}'`);
        keys.add(key);
        requireName(row, "label");
    }
}

function validateNodeShape(node) {
    const p = node.props;
    if (node.kind === NodeKind.secureField && p.has("text")) {
        throw new DecodeError("secret value must not appear in a frame");
    }
    const allowed = ALLOWED_PROPS[node.kind];
    for (const key of p.keys()) {
        if (RAW_STYLE_KEYS.has(key)) throw new DecodeError(`raw style property '${key}' is not allowed`);
        if (allowed && !allowed.has(key)) {
            throw new DecodeError(`property '${key}' is not allowed on ${NODE_KIND_NAMES[node.kind]}`);
        }
    }
    const want = EXPECTED_EVENTS[node.kind] ?? [];
    const seen = new Set();
    for (const ev of node.events) {
        if (!want.includes(ev)) throw new DecodeError(`node '${node.id}' declares disallowed event ${ev}`);
        if (seen.has(ev)) throw new DecodeError(`node '${node.id}' declares duplicate event ${ev}`);
        seen.add(ev);
    }
    if (seen.size !== want.length) throw new DecodeError(`node '${node.id}' is missing declared events`);

    switch (node.kind) {
        case NodeKind.root:
            requireName(p, "title");
            requireChoice(p, "appearance", ["light", "dark"]);
            if (p.has("locale")) requireStr(p, "locale", false);
            break;
        case NodeKind.text:
            requireStr(p, "text");
            requireChoice(p, "style", ["title", "subtitle", "headline", "body", "caption", "mono"]);
            break;
        case NodeKind.button:
            requireName(p, "label");
            requireChoice(p, "role", ["normal", "primary", "destructive"]);
            requireChoice(p, "emphasis", ["normal", "quiet"]);
            if (p.has("enabled")) requireBool(p, "enabled");
            break;
        case NodeKind.textField:
            requireName(p, "label");
            requireStr(p, "text");
            requireU64(p, "revision");
            if (p.has("enabled")) requireBool(p, "enabled");
            break;
        case NodeKind.secureField:
            requireName(p, "label");
            requireU64(p, "revision");
            if (p.has("enabled")) requireBool(p, "enabled");
            break;
        case NodeKind.toggle:
            requireName(p, "label");
            requireBool(p, "checked");
            break;
        case NodeKind.picker: {
            requireName(p, "label");
            const options = propTable(p, "options");
            if (!options || options.length === 0) throw new DecodeError("picker options missing");
            checkKeyedRows(options, `picker '${node.id}' options`);
            const selected = requireStr(p, "selected");
            if (selected && !options.some((row) => propStr(row, "key") === selected)) {
                throw new DecodeError(`picker '${node.id}' selected key is not an option`);
            }
            break;
        }
        case NodeKind.list: {
            requireName(p, "label");
            const count = requireU64(p, "count");
            const first = requireU64(p, "first");
            const rows = propTable(p, "rows");
            if (!rows) throw new DecodeError("list rows must be a table");
            requireStr(p, "selected");
            if (first > count || BigInt(rows.length) > count - first) {
                throw new DecodeError("list window is outside the list");
            }
            if (count > BigInt(LIST_VIRTUALIZE_THRESHOLD)) {
                if (rows.length > LIST_VIRTUALIZE_THRESHOLD) throw new DecodeError("list window too large");
            } else if (first !== 0n || BigInt(rows.length) !== count) {
                throw new DecodeError("small list must carry every row from index 0");
            }
            checkKeyedRows(rows, `list '${node.id}' rows`);
            break;
        }
        case NodeKind.stack: {
            const dir = requireStr(p, "direction");
            if (dir !== "vertical" && dir !== "horizontal") throw new DecodeError("stack direction invalid");
            if (p.has("spacing") && requireU64(p, "spacing") > 6n) {
                throw new DecodeError("stack spacing step must be 0...6");
            }
            break;
        }
        case NodeKind.scroll:
            requireChoice(p, "axis", ["vertical", "horizontal", "both"]);
            break;
        case NodeKind.image:
            requireStr(p, "asset", false);
            requireName(p, "alt");
            requireChoice(p, "size", ["small", "medium", "large", "fill"]);
            break;
        case NodeKind.progress:
            requireName(p, "label");
            if (propBool(p, "indeterminate")) {
                if (p.has("value")) throw new DecodeError("indeterminate progress must not carry a value");
            } else if (requireU64(p, "value") > 100n) {
                throw new DecodeError("progress value must be 0...100");
            }
            break;
        case NodeKind.dialog: {
            requireName(p, "title");
            requireStr(p, "message");
            const actions = propTable(p, "actions");
            if (!actions || actions.length === 0) throw new DecodeError("dialog actions missing");
            checkKeyedRows(actions, "dialog actions");
            for (const act of actions) requireChoice(act, "role", ["normal", "primary", "destructive"]);
            requireChoice(p, "kind", ["alert", "confirm", "info"]);
            break;
        }
        case NodeKind.sheet:
            requireName(p, "title");
            break;
        case NodeKind.toolbar:
            if (node.children.some((c) => c.kind !== NodeKind.toolbarItem)) {
                throw new DecodeError("toolbar children must be toolbar items");
            }
            break;
        case NodeKind.toolbarItem:
        case NodeKind.menuItem:
            requireName(p, "label");
            requireChoice(p, "role", ["normal", "primary", "destructive"]);
            break;
        case NodeKind.menu:
            if (node.children.some((c) => c.kind !== NodeKind.menuItem)) {
                throw new DecodeError("menu children must be menu items");
            }
            break;
        case NodeKind.navigation: {
            const items = propTable(p, "items");
            if (!items || items.length === 0) throw new DecodeError("navigation items missing");
            checkKeyedRows(items, "navigation items");
            const path = p.get("path")?.type === "strList" ? p.get("path").value : undefined;
            if (!path || path.length === 0) throw new DecodeError("navigation path missing");
            if (!items.some((row) => propStr(row, "key") === path[0])) {
                throw new DecodeError("navigation path does not start at an item");
            }
            if (path.some((segment) => segment.length === 0)) {
                throw new DecodeError("navigation path contains an empty key");
            }
            break;
        }
        case NodeKind.custom: {
            const name = requireStr(p, "name", false);
            if (!isToken(name, 64)) throw new DecodeError(`custom view name '${name}' is invalid`);
            requireName(p, "label");
            break;
        }
        case NodeKind.spacer:
            break;
    }

    if (node.kind === NodeKind.scroll || node.kind === NodeKind.navigation) {
        if (node.children.length !== 1) throw new DecodeError(`${NODE_KIND_NAMES[node.kind]} must have one child`);
    } else if (![NodeKind.root, NodeKind.stack, NodeKind.sheet, NodeKind.toolbar, NodeKind.menu].includes(node.kind)) {
        if (node.children.length !== 0) throw new DecodeError(`${NODE_KIND_NAMES[node.kind]} '${node.id}' must not have children`);
    }
}

export function isSecretEffectKind(kind) {
    return kind === EFFECT_SECRET_GET || kind === EFFECT_SECRET_SET || kind === EFFECT_SECRET_DELETE;
}

function validateEffect(effect) {
    if (!isToken(effect.kind, 64)) throw new DecodeError(`invalid effect kind '${effect.kind}'`);
    if (effect.requestId === 0n) throw new DecodeError("effect request_id must not be 0");
    if (effect.timeoutMs < BigInt(MIN_EFFECT_TIMEOUT_MS) || effect.timeoutMs > BigInt(MAX_EFFECT_TIMEOUT_MS)) {
        throw new DecodeError("effect timeout out of range");
    }
    if (!effect.scope || encoder.encode(effect.scope).length > 128) throw new DecodeError("effect scope invalid");
    const p = effect.payload;
    if (effect.kind === EFFECT_HTTP_REQUEST) {
        const method = requireStr(p, "method");
        if (!["GET", "POST", "PUT", "PATCH", "DELETE"].includes(method)) throw new DecodeError("http method invalid");
        const url = requireStr(p, "url", false);
        if (!url.startsWith("https://") || encoder.encode(url).length > 2048) {
            throw new DecodeError("http url must be https");
        }
    } else if ([EFFECT_STORAGE_GET, EFFECT_STORAGE_REMOVE, EFFECT_SECRET_GET, EFFECT_SECRET_DELETE].includes(effect.kind)) {
        requireStr(p, "key", false);
    } else if (effect.kind === EFFECT_STORAGE_SET || effect.kind === EFFECT_SECRET_SET) {
        requireStr(p, "key", false);
        requireStr(p, "value");
    }
}

export function validateFrame(frame) {
    if (frame.version !== PROTOCOL_VERSION) throw new DecodeError("bad frame version");
    if (!frame.root || frame.root.kind !== NodeKind.root) throw new DecodeError("frame root is not a root node");
    if (frame.root.id !== "root") throw new DecodeError("frame root id must be 'root'");
    const seenIds = new Set();
    let nodes = 0;
    let modals = 0;
    const walk = (node, depth) => {
        if (depth > MAX_NODE_DEPTH) throw new DecodeError("node depth exceeded");
        if (!node.id) throw new DecodeError("node id is empty");
        if (seenIds.has(node.id)) throw new DecodeError(`duplicate node id '${node.id}'`);
        seenIds.add(node.id);
        nodes += 1;
        if (nodes > MAX_FRAME_NODES) throw new DecodeError("too many nodes");
        if (node.kind === NodeKind.dialog || node.kind === NodeKind.sheet) {
            modals += 1;
            if (modals > MODALS_ALLOWED) throw new DecodeError("only one modal is allowed at a time");
        }
        validateNodeShape(node);
        for (const child of node.children) walk(child, depth + 1);
    };
    walk(frame.root, 0);
    const reqIds = new Set();
    for (const effect of frame.effects) {
        validateEffect(effect);
        if (reqIds.has(effect.requestId)) throw new DecodeError(`duplicate effect request_id ${effect.requestId}`);
        reqIds.add(effect.requestId);
    }
}
