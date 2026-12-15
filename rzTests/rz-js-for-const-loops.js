/* Regression test for for (const x of iter) and for (const k in obj).
 * Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

/* 1. for (const x of [10, 20, 30]) yields 10, 20, 30 */
(function () {
    var out = [];
    for (const x of [10, 20, 30]) {
        out.push(x);
    }
    check(out.length === 3 && out[0] === 10 && out[1] === 20 && out[2] === 30,
          "for-const-of",
          "for (const x of [10, 20, 30]) yields 10, 20, 30 (got " + out.join(",") + ")");
})();

/* 2. for (const x of infiniteIter) breaks cleanly */
(function () {
    var it = {};
    it[Symbol.iterator] = function () {
        var i = 0;
        return {
            next: function () {
                return { value: i++, done: false };
            }
        };
    };
    var seen = [];
    for (const x of it) {
        seen.push(x);
        if (x === 2) {
            break;
        }
        if (seen.length > 10) {
            break;
        }
    }
    check(seen.length === 3 && seen[0] === 0 && seen[1] === 1 && seen[2] === 2,
          "for-const-of",
          "for (const x of infiniteIter) breaks cleanly at x === 2");
})();

/* 3. for (const k in {a: 1, b: 2}) iterates keys without SyntaxError */
(function () {
    var keys = [];
    for (const k in { a: 1, b: 2 }) {
        keys.push(k);
    }
    keys.sort();
    check(keys.length === 2 && keys[0] === "a" && keys[1] === "b",
          "for-const-in",
          "for (const k in {a: 1, b: 2}) iterates keys (got " + keys.join(",") + ")");
})();

/* 4. for (const k in obj) inside top-level Function body */
(function () {
    var fn = new Function("var r = []; for (const k in {a: 1, b: 2}) { r.push(k); } return r.sort().join(',');");
    check(fn() === "a,b",
          "for-const-in",
          "for (const k in obj) works at top level of Function body");
})();

/* 5. for (const [x, y] of ...) array destructuring + defaults + rest */
(function () {
    var out = [];
    for (const [x, y] of [[1, 2], [3, 4]]) {
        out.push(x + ":" + y);
    }
    check(out.join(";") === "1:2;3:4",
          "for-const-of-arr-destruct",
          "for (const [x, y] of ...) destructures arrays");

    var out2 = [];
    for (const [a, b = 99, ...rest] of [[1], [2, 3, 4, 5]]) {
        out2.push(a + ":" + b + ":" + rest.join("|"));
    }
    check(out2.join(";") === "1:99:;2:3:4|5",
          "for-const-of-arr-destruct",
          "for (const [a, b = 99, ...rest] of ...) handles defaults and rest");
})();

/* 6. for (const { a, b } of ...) object destructuring + defaults + rest */
(function () {
    var out = [];
    for (const { a, b } of [{ a: 1, b: 2 }, { a: 3, b: 4 }]) {
        out.push(a + ":" + b);
    }
    check(out.join(";") === "1:2;3:4",
          "for-const-of-obj-destruct",
          "for (const { a, b } of ...) destructures objects");

    var out2 = [];
    for (const { a, b = 7, ...rest } of [{ a: 1, c: 3 }, { a: 2, b: 8, d: 4 }]) {
        out2.push(a + ":" + b + ":" + Object.keys(rest).join("|"));
    }
    check(out2.join(";") === "1:7:c;2:8:d",
          "for-const-of-obj-destruct",
          "for (const { a, b = 7, ...rest } of ...) handles defaults and rest");
})();

/* 7. for (const k in obj) with closures captures per-iteration key */
(function () {
    var fns = [];
    for (const k in { a: 1, b: 2 }) {
        fns.push(function () { return k; });
    }
    var res = fns.map(function (f) { return f(); }).sort().join(",");
    check(res === "a,b",
          "for-const-in-closure",
          "for (const k in obj) with closures captures per-iteration key (got " + res + ")");
})();

/* 8. for (const x of iter) with closures captures per-iteration value */
(function () {
    var fns = [];
    for (const x of [10, 20, 30]) {
        fns.push(function () { return x; });
    }
    var res = fns.map(function (f) { return f(); }).join(",");
    check(res === "10,20,30",
          "for-const-of-closure",
          "for (const x of [10, 20, 30]) with closures captures per-iteration value (got " + res + ")");
})();

/* 9. for (const [x, y] of ...) and for (const { a, b } of ...) with closures */
(function () {
    var fns1 = [];
    for (const [x, y] of [[1, 2], [3, 4]]) {
        fns1.push(function () { return x + ":" + y; });
    }
    var r1 = fns1.map(function (f) { return f(); }).join(";");
    check(r1 === "1:2;3:4",
          "for-const-of-destruct-closure",
          "for (const [x, y] of ...) with closures captures per-iteration bindings");

    var fns2 = [];
    for (const { a, b } of [{ a: 5, b: 6 }, { a: 7, b: 8 }]) {
        fns2.push(function () { return a + ":" + b; });
    }
    var r2 = fns2.map(function (f) { return f(); }).join(";");
    check(r2 === "5:6;7:8",
          "for-const-of-destruct-closure",
          "for (const { a, b } of ...) with closures captures per-iteration bindings");
})();

/* 10. Loop const binding does not leak outside the loop */
(function () {
    for (const leakedOf of [1]) {}
    for (const leakedIn in { p: 1 }) {}
    check(typeof leakedOf === "undefined" && typeof leakedIn === "undefined",
          "for-const-block-scope",
          "for (const ...) bindings do not leak outside the loop");
})();
