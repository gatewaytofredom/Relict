/* RetroZilla: native ES6 Proxy and Reflect tests.
 * Runs under xpcshell and in the browser (print shim).  Tagged assertion IDs
 * are parsed by scripts/run_modern_tests.py (PASS/FAIL [id]: ...).
 * Assertion groups: proxy-traps, reflect-api. */

var failures = 0;

function check(group, id, desc, cond) {
    if (cond) {
        print("PASS [" + id + "]: " + desc);
    } else {
        print("FAIL [" + id + "]: " + desc);
        failures++;
    }
}

function throws(fn) {
    try { fn(); } catch (e) { return true; }
    return false;
}

function sorted(arr) { return arr.slice().sort().join(","); }

/* ---------------- proxy-traps: construction ---------------- */

check("proxy-traps", "proxy-traps-ctor",
      "Proxy is a function and new Proxy(target, handler) returns an object",
      typeof Proxy === "function" &&
      typeof new Proxy({}, {}) === "object" &&
      typeof new Proxy(function () {}, {}) === "function");
check("proxy-traps", "proxy-traps-ctor-call",
      "Proxy(target, handler) works without new",
      (function () { var p = Proxy({z: 3}, {}); return p.z === 3; })());
check("proxy-traps", "proxy-traps-ctor-args",
      "Proxy throws when target/handler are not objects",
      throws(function () { new Proxy({}, null); }) &&
      throws(function () { new Proxy(1, {}); }));

/* ---------------- proxy-traps: get/set/has/delete ---------------- */

var target = {a: 1, b: 2};
var log = [];
var p = new Proxy(target, {
    get: function (t, k, r) { log.push("get:" + k); return t[k] * 10; },
    set: function (t, k, v, r) { log.push("set:" + k); t[k] = v + 1; return true; },
    has: function (t, k) { log.push("has:" + k); return k in t; },
    deleteProperty: function (t, k) { log.push("del:" + k); delete t[k]; return true; }
});
check("proxy-traps", "proxy-traps-get",
      "get trap intercepts property reads", p.a === 10);
check("proxy-traps", "proxy-traps-set",
      "set trap intercepts writes and forwards to target", (p.c = 5, target.c === 6));
check("proxy-traps", "proxy-traps-has",
      "has trap drives the in operator", ("a" in p) && !("zz" in p));
check("proxy-traps", "proxy-traps-delete",
      "deleteProperty trap removes from target", (delete p.b, !("b" in target)));
check("proxy-traps", "proxy-traps-order",
      "traps fire in operation order",
      log.join(",") === "get:a,set:c,has:a,has:zz,del:b");

var target2 = {v: 1};
var prec = new Proxy(target2, {
    get: function (t, k, r) { return (t === target2 && k === "v" && r === prec) ? "ok" : "bad"; }
});
check("proxy-traps", "proxy-traps-get-args",
      "get trap receives (target, key, receiver)", prec.v === "ok");

var arr = [10, 20, 30];
var pa = new Proxy(arr, { get: function (t, k) { return t[k] + 1; } });
check("proxy-traps", "proxy-traps-element",
      "element access goes through the get trap", pa[1] === 21 && pa[0] === 11);

/* ---------------- proxy-traps: apply/construct ---------------- */

function add(x, y) { return x + y; }
var pf = new Proxy(add, {
    apply: function (t, thisArg, args) {
        return (args.length === 2 && args[0] === 3 && args[1] === 4)
               ? t.apply(thisArg, args) * 2 : -1;
    }
});
check("proxy-traps", "proxy-traps-apply",
      "apply trap receives (target, thisArg, argsArray)", pf(3, 4) === 14);
var thisObj = {tag: 1};
var pf2 = new Proxy(add, {
    apply: function (t, thisArg, args) {
        return thisArg === thisObj ? 100 + args[0] + args[1] : -1;
    }
});
check("proxy-traps", "proxy-traps-apply-this",
      "apply trap receives the receiver as thisArg",
      Reflect.apply(pf2, thisObj, [3, 4]) === 107);

function Ctor(x) { this.x = x; }
var pc = new Proxy(Ctor, {
    construct: function (t, args, newTarget) {
        return (newTarget === pc && args.length === 1 && args[0] === 42)
               ? {wrapped: args[0]} : null;
    }
});
var inst = new pc(42);
check("proxy-traps", "proxy-traps-construct",
      "construct trap receives (target, argsArray, newTarget)",
      inst && inst.wrapped === 42);

/* ---------------- proxy-traps: ownKeys/gOPD/defineProperty ---------------- */

var pd = new Proxy({m: 1}, {
    ownKeys: function (t) { return ["m", "extra"]; },
    getOwnPropertyDescriptor: function (t, k) {
        if (k === "m" || k === "extra")
            return {value: t[k], writable: true, enumerable: true, configurable: true};
        return undefined;
    }
});
check("proxy-traps", "proxy-traps-ownkeys",
      "ownKeys trap drives Reflect.ownKeys and Object.keys",
      Reflect.ownKeys(pd).sort().join(",") === "extra,m" &&
      sorted(Object.keys(pd)) === "extra,m");
check("proxy-traps", "proxy-traps-gopd",
      "getOwnPropertyDescriptor trap drives Reflect/Object queries",
      Reflect.getOwnPropertyDescriptor(pd, "m").value === 1 &&
      Object.getOwnPropertyDescriptor(pd, "m").enumerable === true &&
      Reflect.getOwnPropertyDescriptor(pd, "nope") === undefined);

var dlog = [];
var pdef = new Proxy({}, {
    defineProperty: function (t, k, d) { dlog.push(k + ":" + d.value); return true; }
});
Object.defineProperty(pdef, "a", {value: 42, writable: true, enumerable: true,
                                  configurable: true});
check("proxy-traps", "proxy-traps-defineproperty",
      "defineProperty trap receives (target, key, descriptor)",
      dlog.join(",") === "a:42");
check("proxy-traps", "proxy-traps-defineproperty-reflect",
      "Reflect.defineProperty on a proxy returns the trap result",
      Reflect.defineProperty(pdef, "b", {value: 7}) === true && dlog[1] === "b:7");

/* ---------------- proxy-traps: prototype traps ---------------- */

var newProto = {tag: "np"};
var splog = [];
var pproto = new Proxy({}, {
    getPrototypeOf: function (t) { return newProto; },
    setPrototypeOf: function (t, proto) { splog.push(proto); return true; }
});
check("proxy-traps", "proxy-traps-getproto",
      "getPrototypeOf trap drives Object/Reflect.getPrototypeOf",
      Object.getPrototypeOf(pproto) === newProto &&
      Reflect.getPrototypeOf(pproto) === newProto);
check("proxy-traps", "proxy-traps-setproto",
      "setPrototypeOf trap drives Object/Reflect.setPrototypeOf",
      Object.setPrototypeOf(pproto, newProto) === pproto &&
      splog.length === 1 && splog[0] === newProto &&
      Reflect.setPrototypeOf(pproto, null) === true);

/* ---------------- proxy-traps: default forwarding ---------------- */

var ft = {x: 5};
var fp = new Proxy(ft, {});
check("proxy-traps", "proxy-traps-default-forward",
      "with no traps, get/set/has/delete forward to the target",
      fp.x === 5 && (fp.y = 9, ft.y === 9) && ("x" in fp) &&
      !("zz" in fp) && (delete fp.x, !("x" in ft)));

/* ---------------- proxy-traps: revocable ---------------- */

var rv = Proxy.revocable({z: 1}, {});
check("proxy-traps", "proxy-traps-revocable-live",
      "revocable proxy works before revoke", rv.proxy.z === 1);
rv.revoke();
check("proxy-traps", "proxy-traps-revocable-dead",
      "revoked proxy throws on get/has/delete/ownKeys/apply/construct",
      throws(function () { rv.proxy.z; }) &&
      throws(function () { "z" in rv.proxy; }) &&
      throws(function () { delete rv.proxy.z; }) &&
      throws(function () { Reflect.ownKeys(rv.proxy); }) &&
      throws(function () { rv.proxy(); }) &&
      throws(function () { new rv.proxy(); }));

/* ---------------- proxy-traps: gc ---------------- */

var keep = [];
var i;
for (i = 0; i < 100; i++)
    keep.push(new Proxy({v: i}, { get: function (t, k) { return t[k]; } }));
if (typeof gc === "function") gc();
var sum = 0;
for (i = 0; i < 100; i++) sum += keep[i].v;
check("proxy-traps", "proxy-traps-gc",
      "proxies survive GC with target/handler rooted", sum === 4950);

/* ---------------- reflect-api ---------------- */

check("reflect-api", "reflect-api-get",
      "Reflect.get reads a property", Reflect.get({q: 7}, "q") === 7);
var ro = {};
check("reflect-api", "reflect-api-set",
      "Reflect.set writes a property and returns true",
      Reflect.set(ro, "k", 9) === true && ro.k === 9);
check("reflect-api", "reflect-api-has",
      "Reflect.has matches the in operator",
      Reflect.has({q: 7}, "q") === true && Reflect.has({q: 7}, "w") === false);
check("reflect-api", "reflect-api-apply",
      "Reflect.apply calls with thisArg and an args array",
      Reflect.apply(add, null, [2, 3]) === 5);
function C2(a) { this.a = a; }
var ci = Reflect.construct(C2, [11]);
check("reflect-api", "reflect-api-construct",
      "Reflect.construct builds an instance with args",
      ci instanceof C2 && ci.a === 11);
check("reflect-api", "reflect-api-ownkeys",
      "Reflect.ownKeys lists own keys", sorted(Reflect.ownKeys({x: 1, y: 2})) === "x,y");
var rdef = {};
check("reflect-api", "reflect-api-defineproperty",
      "Reflect.defineProperty defines a property and returns true",
      Reflect.defineProperty(rdef, "d", {value: 3, writable: true,
                                         enumerable: true, configurable: true}) === true &&
      rdef.d === 3);
check("reflect-api", "reflect-api-deleteproperty",
      "Reflect.deleteProperty deletes and returns true",
      Reflect.deleteProperty(rdef, "d") === true && !("d" in rdef));
var rg = Object.getOwnPropertyDescriptor({g: 5}, "g");
var rdesc = Reflect.getOwnPropertyDescriptor({g: 5}, "g");
check("reflect-api", "reflect-api-gopd",
      "Reflect.getOwnPropertyDescriptor returns a descriptor",
      rdesc && rdesc.value === 5 && rdesc.writable === true &&
      rdesc.enumerable === true && rdesc.configurable === true);
var rproto = {rp: 1};
var rtarget = Object.create(rproto);
check("reflect-api", "reflect-api-proto",
      "Reflect.getPrototypeOf/setPrototypeOf read and set the prototype",
      Reflect.getPrototypeOf(rtarget) === rproto &&
      Reflect.setPrototypeOf(rtarget, null) === true &&
      Reflect.getPrototypeOf(rtarget) === null);

var rproxy = new Proxy({rp: 2}, { get: function (t, k, r) { return t[k]; } });
check("reflect-api", "reflect-api-proxy-receiver",
      "Reflect.get on a proxy passes the receiver to the get trap",
      Reflect.get(rproxy, "rp", rproxy) === 2);

/* ---------------- negative control for the proof run ----------------
 * The sidecar proof block serves this file over https; in that run the
 * page protocol is not plain http, so this assertion must FAIL there.
 * Under xpcshell there is no location object and the check is skipped. */
if (typeof location !== "undefined") {
    check("proof", "proof-control", "page served over plain http (proof negative control)",
          location.protocol === "http:");
}

if (failures > 0)
    throw new Error(failures + " checks failed");
print("All proxy/reflect tests passed!");
