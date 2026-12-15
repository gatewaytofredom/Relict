function check(id, cond, msg) {
    print((cond ? "PASS" : "FAIL") + " [" + id + "]: " + msg);
}

function allocPressure() {
    var i, a = [];
    for (i = 0; i < 2000; i++) {
        a.push({ x: i, s: "str-" + i });
    }
    return a.length;
}

// 1. Array.prototype.includes throwing getter must pop temp root
(function() {
    var threw = false;
    try {
        Array.prototype.includes.call({ length: 1, get 0() { throw new Error("boom-inc"); } }, 0);
    } catch (e) {
        threw = (e.message === "boom-inc");
    }
    allocPressure();
    check("includes-throw-root", threw, "includes popped temp root on getter throw");
})();

// 2. Array.from throwing getter + throwing mapfn + GC pressure
(function() {
    var threw1 = false, threw2 = false;
    try {
        Array.from({ length: 1, get 0() { throw new Error("boom-from-get"); } });
    } catch (e) {
        threw1 = (e.message === "boom-from-get");
    }
    allocPressure();
    try {
        Array.from([1, 2, 3], function(v) {
            allocPressure();
            if (v === 2) throw new Error("boom-from-map");
            return v * 10;
        });
    } catch (e) {
        threw2 = (e.message === "boom-from-map");
    }
    allocPressure();
    var res = Array.from([1, 2, 3], function(v) {
        allocPressure();
        return v + 100;
    });
    check("from-throw-get", threw1, "Array.from popped temp root on getter throw");
    check("from-throw-map", threw2, "Array.from popped temp root on mapfn throw");
    check("from-gc-root", res.length === 3 && res[0] === 101 && res[2] === 103,
          "Array.from kept result array rooted across mapfn allocations");
})();

// 3. Array.prototype.flat throwing getter at top level and nested level
(function() {
    var threw1 = false, threw2 = false;
    try {
        Array.prototype.flat.call({ length: 1, get 0() { throw new Error("boom-flat-0"); } });
    } catch (e) {
        threw1 = (e.message === "boom-flat-0");
    }
    allocPressure();
    try {
        var inner = [];
        Object.defineProperty(inner, 0, { get: function() { throw new Error("boom-flat-1"); } });
        inner.length = 1;
        [inner].flat(2);
    } catch (e) {
        threw2 = (e.message === "boom-flat-1");
    }
    allocPressure();
    check("flat-throw-top", threw1, "flat popped temp root on top-level getter throw");
    check("flat-throw-nested", threw2, "flat popped temp root on nested getter throw");
})();
