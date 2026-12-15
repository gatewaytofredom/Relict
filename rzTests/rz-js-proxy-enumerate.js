/* RetroZilla: Proxy enumeration tests (Object.keys/values/entries and for..in).
 * Runs under xpcshell and in the browser (print shim).  Tagged assertion IDs
 * are parsed by scripts/run_modern_tests.py (PASS/FAIL [id]: ...). */

var failures = 0;

function check(id, desc, cond) {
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

/* 1. Proxy without ownKeys trap: Object.keys/values/entries and for..in */
(function () {
    var p = new Proxy({ a: 1, b: 2 }, {});
    var ks = Object.keys(p);
    var vs = Object.values(p);
    var es = Object.entries(p);
    var fk = [];
    for (var k in p)
        fk.push(k);

    check("proxy-enumerate-no-crash",
          "Object.keys/values/entries and for..in on Proxy without ownKeys trap do not crash",
          ks.join(",") === "a,b" &&
          vs.join(",") === "1,2" &&
          es.length === 2 && es[0][0] === "a" && es[0][1] === 1 &&
          es[1][0] === "b" && es[1][1] === 2 &&
          fk.join(",") === "a,b");
})();

/* 2. Empty Proxy without ownKeys trap */
(function () {
    var p = new Proxy({}, {});
    var fk = [];
    for (var k in p)
        fk.push(k);
    check("proxy-enumerate-empty",
          "Empty Proxy enumeration returns empty results",
          Object.keys(p).length === 0 &&
          Object.values(p).length === 0 &&
          Object.entries(p).length === 0 &&
          fk.length === 0);
})();

/* 3. Early break in for..in (exercises JSENUMERATE_DESTROY) */
(function () {
    var p = new Proxy({ a: 1, b: 2, c: 3 }, {});
    var fk = [];
    for (var k in p) {
        fk.push(k);
        if (fk.length === 1)
            break;
    }
    check("proxy-enumerate-early-break",
          "Early break in for..in on Proxy cleans up iterator state",
          fk.length === 1 && fk[0] === "a");
})();

/* 4. Nested Proxy without ownKeys trap */
(function () {
    var p = new Proxy(new Proxy({ x: 10, y: 20 }, {}), {});
    var fk = [];
    for (var k in p)
        fk.push(k);
    check("proxy-enumerate-nested",
          "Nested Proxy enumeration forwards cleanly",
          Object.keys(p).join(",") === "x,y" &&
          Object.values(p).join(",") === "10,20" &&
          fk.join(",") === "x,y");
})();

/* 5. Proxy with ownKeys trap returning empty or custom keys */
(function () {
    var pEmpty = new Proxy({ a: 1 }, { ownKeys: function () { return []; } });
    var fkEmpty = [];
    for (var k in pEmpty)
        fkEmpty.push(k);

    var pCustom = new Proxy({ m: 1, extra: 2 }, {
        ownKeys: function () { return ["m", "extra"]; }
    });
    var fkCustom = [];
    for (var k2 in pCustom)
        fkCustom.push(k2);

    check("proxy-enumerate-ownkeys-trap",
          "Proxy with ownKeys trap handles empty and custom key lists",
          Object.keys(pEmpty).length === 0 &&
          fkEmpty.length === 0 &&
          Object.keys(pCustom).join(",") === "m,extra" &&
          Object.values(pCustom).join(",") === "1,2" &&
          fkCustom.join(",") === "m,extra");
})();

/* 6. Proxy with ownKeys trap returning null throws instead of crashing */
(function () {
    var pNull = new Proxy({}, { ownKeys: function () { return null; } });
    check("proxy-enumerate-null-ownkeys",
          "Proxy ownKeys trap returning null throws cleanly",
          throws(function () { Object.keys(pNull); }) &&
          throws(function () { for (var k in pNull) {} }));
})();

/* 7. Object.values with defineProperty during getter */
(function () {
    var obj = {};
    Object.defineProperty(obj, "a", {
        enumerable: true,
        configurable: true,
        get: function () {
            Object.defineProperty(obj, "b", { value: 2, enumerable: true });
            return 1;
        }
    });
    var vals = Object.values(obj);
    check("object-values-define-property",
          "Object.values handles Object.defineProperty inside getter without crashing",
          vals.length === 1 && vals[0] === 1 && obj.b === 2);
})();

if (failures > 0)
    throw new Error("rz-js-proxy-enumerate failed: " + failures + " assertion(s)");
