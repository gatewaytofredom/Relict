function check(id, cond, msg) {
    print((cond ? "PASS" : "FAIL") + " [" + id + "]: " + msg);
}

function allocPressure() {
    var i, a = [];
    for (i = 0; i < 2000; i++) {
        a.push({ x: i, s: "s-" + i });
    }
    return a.length;
}

// 1. Throwing element getter on source pops temp root
(function() {
    var threw = false;
    try {
        Object.fromEntries({ length: 1, get 0() { throw new Error("boom-item"); } });
    } catch (e) {
        threw = (e.message === "boom-item");
    }
    allocPressure();
    check("fromentries-throw-item", threw, "fromEntries popped root on item getter throw");
})();

// 2. Throwing key/val getters on entry pair pop temp root
(function() {
    var threw = false;
    try {
        Object.fromEntries([{
            get 0() { return "k"; },
            get 1() { throw new Error("boom-val"); }
        }]);
    } catch (e) {
        threw = (e.message === "boom-val");
    }
    allocPressure();
    check("fromentries-throw-val", threw, "fromEntries popped root on value getter throw");
})();

// 3. Throwing toString on key pops temp root
(function() {
    var threw = false;
    try {
        Object.fromEntries([[{ toString: function() { throw new Error("boom-key"); } }, 1]]);
    } catch (e) {
        threw = (e.message === "boom-key");
    }
    allocPressure();
    check("fromentries-throw-key", threw, "fromEntries popped root on key toString throw");
})();

// 4. Normal operation under allocation pressure keeps result, key, val rooted
(function() {
    var entries = [
        [{ toString: function() { allocPressure(); return "a"; } }, { v: 1 }],
        [{ toString: function() { allocPressure(); return "b"; } }, { v: 2 }]
    ];
    var obj = Object.fromEntries(entries);
    check("fromentries-rooted-ok", obj.a && obj.a.v === 1 && obj.b && obj.b.v === 2,
          "fromEntries preserved rooted result and values under GC pressure");
})();
