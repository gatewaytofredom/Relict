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
        var srcObj = { length: 1 };
        Object.defineProperty(srcObj, 0, { get: function() { throw new Error("boom-item"); } });
        Object.fromEntries(srcObj);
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
        var entryObj = {};
        Object.defineProperty(entryObj, 0, { get: function() { return "k"; } });
        Object.defineProperty(entryObj, 1, { get: function() { throw new Error("boom-val"); } });
        Object.fromEntries([entryObj]);
    } catch (e) {
        threw = (e.message === "boom-val");
    }
    allocPressure();
    check("fromentries-throw-val", threw, "fromEntries popped root on value getter throw");
})();

// 3. Throwing key getter pops temp root
(function() {
    var threw = false;
    try {
        var badKeyEntry = {};
        Object.defineProperty(badKeyEntry, 0, { get: function() { throw new Error("boom-key"); } });
        Object.defineProperty(badKeyEntry, 1, { value: 1 });
        Object.fromEntries([badKeyEntry]);
    } catch (e) {
        threw = (e.message === "boom-key");
    }
    allocPressure();
    check("fromentries-throw-key", threw, "fromEntries popped root on key getter throw");
})();

// 4. Normal operation under allocation pressure keeps result, key, val rooted
(function() {
    var e1 = {}, e2 = {};
    Object.defineProperty(e1, 0, { get: function() { allocPressure(); return "a"; } });
    Object.defineProperty(e1, 1, { get: function() { allocPressure(); return { v: 1 }; } });
    Object.defineProperty(e2, 0, { get: function() { allocPressure(); return "b"; } });
    Object.defineProperty(e2, 1, { get: function() { allocPressure(); return { v: 2 }; } });
    var obj = Object.fromEntries([e1, e2]);
    check("fromentries-rooted-ok", obj.a && obj.a.v === 1 && obj.b && obj.b.v === 2,
          "fromEntries preserved rooted result and values under GC pressure");
})();
