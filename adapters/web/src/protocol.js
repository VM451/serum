export const PROTOCOL_VERSION = 1;
export const SNAPSHOT_SCHEMA_VERSION = 2;
export const LIST_VIRTUALIZE_THRESHOLD = 200;
export const LIST_DEFAULT_VISIBLE = 20;
export const LIST_OVERSCAN = 10;
export const LIST_MAX_VISIBLE = 1000;
export const MAX_FRAME_NODES = 10_000;
export const MAX_NODE_DEPTH = 64;
export const MAX_PROPS_DEPTH = 16;
export const WATCHDOG_MS = 2000;
export const MIN_EFFECT_TIMEOUT_MS = 1;
export const MAX_EFFECT_TIMEOUT_MS = 600_000;
export const MODALS_ALLOWED = 1;
export const MAX_RECOVERY_ATTEMPTS = 4;
export const PLATFORM_WEB = "web";

export const EFFECT_HTTP_REQUEST = "http.request";
export const EFFECT_STORAGE_GET = "storage.get";
export const EFFECT_STORAGE_SET = "storage.set";
export const EFFECT_STORAGE_REMOVE = "storage.remove";
export const EFFECT_SECRET_GET = "secret.get";
export const EFFECT_SECRET_SET = "secret.set";
export const EFFECT_SECRET_DELETE = "secret.delete";

export const BUILTIN_EFFECTS = Object.freeze([
    EFFECT_HTTP_REQUEST,
    EFFECT_STORAGE_GET,
    EFFECT_STORAGE_SET,
    EFFECT_STORAGE_REMOVE,
    EFFECT_SECRET_GET,
    EFFECT_SECRET_SET,
    EFFECT_SECRET_DELETE,
]);

export const SPACING_PX = Object.freeze([0, 4, 8, 12, 16, 24, 32]);

export const NodeKind = Object.freeze({
    root: 1,
    text: 2,
    button: 3,
    textField: 4,
    secureField: 5,
    toggle: 6,
    picker: 7,
    list: 8,
    stack: 9,
    spacer: 10,
    scroll: 11,
    image: 12,
    progress: 13,
    dialog: 14,
    sheet: 15,
    toolbar: 16,
    toolbarItem: 17,
    menu: 18,
    menuItem: 19,
    navigation: 20,
    custom: 21,
});

export const NODE_KIND_NAMES = Object.freeze({
    [NodeKind.root]: "root",
    [NodeKind.text]: "text",
    [NodeKind.button]: "button",
    [NodeKind.textField]: "textField",
    [NodeKind.secureField]: "secureField",
    [NodeKind.toggle]: "toggle",
    [NodeKind.picker]: "picker",
    [NodeKind.list]: "list",
    [NodeKind.stack]: "stack",
    [NodeKind.spacer]: "spacer",
    [NodeKind.scroll]: "scroll",
    [NodeKind.image]: "image",
    [NodeKind.progress]: "progress",
    [NodeKind.dialog]: "dialog",
    [NodeKind.sheet]: "sheet",
    [NodeKind.toolbar]: "toolbar",
    [NodeKind.toolbarItem]: "toolbarItem",
    [NodeKind.menu]: "menu",
    [NodeKind.menuItem]: "menuItem",
    [NodeKind.navigation]: "navigation",
    [NodeKind.custom]: "custom",
});

export const EventKind = Object.freeze({
    press: 1,
    change: 2,
    submit: 3,
    focus: 4,
    select: 5,
    range: 6,
    dismiss: 7,
    action: 8,
    back: 9,
    lifecycle: 10,
    effectResult: 11,
    debugTrap: 12,
});

export const EVENT_KIND_NAMES = Object.freeze({
    [EventKind.press]: "press",
    [EventKind.change]: "change",
    [EventKind.submit]: "submit",
    [EventKind.focus]: "focus",
    [EventKind.select]: "select",
    [EventKind.range]: "range",
    [EventKind.dismiss]: "dismiss",
    [EventKind.action]: "action",
    [EventKind.back]: "back",
    [EventKind.lifecycle]: "lifecycle",
    [EventKind.effectResult]: "effect_result",
    [EventKind.debugTrap]: "debug_trap",
});

export function toU64(value) {
    const big = typeof value === "bigint" ? value : BigInt(value);
    if (big < 0n || big > 0xffffffffffffffffn) {
        throw new RangeError(`u64 out of range: ${value}`);
    }
    return big;
}

export function toI64(value) {
    const big = typeof value === "bigint" ? value : BigInt(value);
    if (big < -0x8000000000000000n || big > 0x7fffffffffffffffn) {
        throw new RangeError(`i64 out of range: ${value}`);
    }
    return big;
}

export const V = Object.freeze({
    bool: (value) => ({ type: "bool", value: Boolean(value) }),
    u64: (value) => ({ type: "u64", value: toU64(value) }),
    i64: (value) => ({ type: "i64", value: toI64(value) }),
    str: (value) => ({ type: "str", value: String(value) }),
    bytes: (value) => ({ type: "bytes", value: value instanceof Uint8Array ? value : new Uint8Array(value) }),
    strList: (value) => ({ type: "strList", value: Array.from(value, String) }),
    u64List: (value) => ({ type: "u64List", value: Array.from(value, toU64) }),
    table: (rows) => ({ type: "table", value: Array.from(rows, makeProps) }),
    nested: (props) => ({ type: "nested", value: makeProps(props) }),
});

export function makeProps(input = new Map()) {
    if (input instanceof Map) return input;
    const map = new Map();
    if (Array.isArray(input)) {
        for (const [key, value] of input) {
            if (!map.has(key)) map.set(key, value);
        }
        return map;
    }
    for (const [key, value] of Object.entries(input)) {
        map.set(key, value);
    }
    return map;
}

export function propStr(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "str" ? entry.value : undefined;
}

export function propU64(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "u64" ? entry.value : undefined;
}

export function propNum(props, key) {
    const big = propU64(props, key);
    if (big === undefined || big > BigInt(Number.MAX_SAFE_INTEGER)) return undefined;
    return Number(big);
}

export function propI64(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "i64" ? entry.value : undefined;
}

export function propBool(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "bool" ? entry.value : undefined;
}

export function propBytes(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "bytes" ? entry.value : undefined;
}

export function propStrs(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "strList" ? entry.value : undefined;
}

export function propU64s(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "u64List" ? entry.value : undefined;
}

export function propTable(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "table" ? entry.value : undefined;
}

export function propNested(props, key) {
    const entry = props.get(key);
    return entry && entry.type === "nested" ? entry.value : undefined;
}

export function makeHostInfo({
    platform = PLATFORM_WEB,
    locale = "en-US",
    appearance = "light",
    textScale = 100,
    reduceMotion = false,
    highContrast = false,
} = {}) {
    return {
        platform,
        locale,
        appearance,
        textScale: toU64(textScale),
        reduceMotion: Boolean(reduceMotion),
        highContrast: Boolean(highContrast),
    };
}

export const makeEvent = Object.freeze({
    press: (node, payload = {}) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.press,
        payload: makeProps(payload),
    }),
    change: (node, payload) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.change,
        payload: makeProps(payload),
    }),
    changeText: (node, revision, text) =>
        makeEvent.change(node, { revision: V.u64(revision), text: V.str(text) }),
    changeToggle: (node, checked) =>
        makeEvent.change(node, { checked: V.bool(checked) }),
    select: (node, key) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.select,
        payload: makeProps({ key: V.str(key) }),
    }),
    submit: (node) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.submit,
        payload: new Map(),
    }),
    focus: (node) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.focus,
        payload: new Map(),
    }),
    action: (node, key) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.action,
        payload: makeProps({ key: V.str(key) }),
    }),
    dismiss: (node) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.dismiss,
        payload: new Map(),
    }),
    back: (node) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.back,
        payload: new Map(),
    }),
    range: (node, first, visible) => ({
        version: PROTOCOL_VERSION,
        node,
        kind: EventKind.range,
        payload: makeProps({ first: V.u64(first), visible: V.u64(visible) }),
    }),
    lifecycle: (name, extra = {}) => {
        const payload = new Map(makeProps(extra));
        payload.set("name", V.str(name));
        return { version: PROTOCOL_VERSION, node: "app", kind: EventKind.lifecycle, payload };
    },
    effectResult: (requestId, status, result = new Map()) => ({
        version: PROTOCOL_VERSION,
        node: "app",
        kind: EventKind.effectResult,
        payload: makeProps({
            request_id: V.u64(requestId),
            status: V.str(status),
            result: V.nested(result),
        }),
    }),
    debugTrap: (trigger = "host") => ({
        version: PROTOCOL_VERSION,
        node: "app",
        kind: EventKind.debugTrap,
        payload: makeProps({ trigger: V.str(trigger) }),
    }),
});

export function findNode(root, targetId) {
    if (!root) return undefined;
    if (root.id === targetId) return root;
    for (const child of root.children) {
        const hit = findNode(child, targetId);
        if (hit) return hit;
    }
    return undefined;
}

export function allNodeIds(root) {
    const ids = [];
    const walk = (node) => {
        ids.push(node.id);
        for (const child of node.children) walk(child);
    };
    if (root) walk(root);
    return ids;
}

export function countNodes(root) {
    if (!root) return 0;
    let total = 1;
    for (const child of root.children) total += countNodes(child);
    return total;
}

export function aliveScopes(frame) {
    const alive = new Set(["app"]);
    const walk = (node) => {
        if (node.id.startsWith("screen.")) alive.add(node.id);
        for (const child of node.children) walk(child);
    };
    if (frame?.root) walk(frame.root);
    return alive;
}

export class DecodeError extends Error {
    constructor(message, offset = 0) {
        super(`decode error at byte ${offset}: ${message}`);
        this.name = "DecodeError";
        this.reason = message;
        this.offset = offset;
    }
}

export class CoreError extends Error {
    constructor(code, message, details = {}) {
        super(message);
        this.name = "CoreError";
        this.code = code;
        this.details = details;
    }
}
