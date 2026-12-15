/* RetroZilla: ES2023 Array/Object/Promise stdlib and WeakMap/WeakSet object-key
 * TypeError enforcement.
 * Runs under xpcshell and in the browser (print shim). */

var failures = 0;

function check(id, cond, desc) {
    if (cond) {
        print("PASS [" + id + "]: " + desc);
    } else {
        print("FAIL [" + id + "]: " + desc);
        failures++;
    }
}

function throwsType(fn, expectedName) {
    try {
        fn();
        return false;
    } catch (e) {
        return e && e.name === expectedName;
    }
}

/* 1. Array.prototype.{findLast, findLastIndex, toSorted, toReversed, with} */
(function() {
    var src = [3, 1, 4, 1, 5, 9, 2];
    var fl = src.findLast(function(x) { return x % 2 === 1; });
    var fli = src.findLastIndex(function(x) { return x % 2 === 1; });
    var flNone = src.findLast(function(x) { return x > 100; });
    var fliNone = src.findLastIndex(function(x) { return x > 100; });

    var ctx = { target: 4 };
    var flThis = src.findLast(function(x) { return x === this.target; }, ctx);

    var sortedDefault = src.toSorted();
    var sortedUndef = src.toSorted(undefined);
    var sortedDesc = src.toSorted(function(a, b) { return b - a; });
    var reversed = src.toReversed();
    var withPos = src.with(2, 99);
    var withNeg = src.with(-1, 77);

    var sparse = new Array(3);
    sparse[0] = 1;
    sparse[2] = 3;
    var sparseRev = sparse.toReversed();
    var sparseWith = sparse.with(0, 10);

    var ok = (
        src.join(",") === "3,1,4,1,5,9,2" &&
        fl === 9 &&
        fli === 5 &&
        flNone === undefined &&
        fliNone === -1 &&
        flThis === 4 &&
        sortedDefault.join(",") === "1,1,2,3,4,5,9" &&
        sortedUndef.join(",") === "1,1,2,3,4,5,9" &&
        sortedDesc.join(",") === "9,5,4,3,2,1,1" &&
        reversed.join(",") === "2,9,5,1,4,1,3" &&
        withPos.join(",") === "3,1,99,1,5,9,2" &&
        withNeg.join(",") === "3,1,4,1,5,9,77" &&
        sparseRev.length === 3 && sparseRev[1] === undefined && (1 in sparseRev) &&
        sparseWith[0] === 10 && sparseWith[1] === undefined && (1 in sparseWith) &&
        !(1 in sparse)
    );
    check("array-es2023", ok,
          "findLast/findLastIndex/toSorted/toReversed/with do not mutate source array");

    check("array-es2023-errors",
          throwsType(function() { [1, 2].with(2, 0); }, "RangeError") &&
          throwsType(function() { [1, 2].with(-3, 0); }, "RangeError") &&
          throwsType(function() { [].with(0, 1); }, "RangeError") &&
          throwsType(function() { [1, 2].toSorted(123); }, "TypeError") &&
          throwsType(function() { [1, 2].findLast(null); }, "TypeError") &&
          throwsType(function() { [1, 2].findLastIndex(42); }, "TypeError"),
          "out-of-bounds with() throws RangeError and non-callable callbacks throw TypeError");
})();

/* 2. Object.groupBy and Promise.withResolvers */
(function() {
    var items = [1, 2, 3, 4, 5, 6];
    var grouped = Object.groupBy(items, function(x) {
        return x % 2 === 0 ? "even" : "odd";
    });
    var nullProto = Object.getPrototypeOf(grouped) === null;

    var setItems = new Set(["a", "bb", "c"]);
    var groupedSet = Object.groupBy(setItems, function(s) {
        return s.length;
    });

    var keyCollision = Object.groupBy(["x"], function() { return "toString"; });

    var wr = Promise.withResolvers();
    var wrRej = Promise.withResolvers();
    var wrShapeOk = (
        wr &&
        wr.promise instanceof Promise &&
        typeof wr.resolve === "function" &&
        typeof wr.reject === "function" &&
        wrRej &&
        wrRej.promise instanceof Promise &&
        typeof wrRej.resolve === "function" &&
        typeof wrRej.reject === "function"
    );

    wr.resolve("ok-value");
    wrRej.reject(new Error("rejected-reason"));

    var ok = (
        nullProto &&
        grouped.even.join(",") === "2,4,6" &&
        grouped.odd.join(",") === "1,3,5" &&
        groupedSet[1].join(",") === "a,c" &&
        groupedSet[2].join(",") === "bb" &&
        keyCollision.toString.join(",") === "x" &&
        wrShapeOk &&
        throwsType(function() { Object.groupBy(null, function() {}); }, "TypeError") &&
        throwsType(function() { Object.groupBy([1], "not-fn"); }, "TypeError")
    );
    check("object-groupby-promise-withresolvers", ok,
          "Object.groupBy and Promise.withResolvers work per spec");
})();

/* 3. WeakMap.prototype.set and WeakSet.prototype.add TypeError on primitives */
(function() {
    var wm = new WeakMap();
    var ws = new WeakSet();
    var k = {};
    wm.set(k, 123);
    ws.add(k);

    var prims = [1, "str", true, false, undefined, null, NaN];
    var allThrew = true;
    var i;
    for (i = 0; i < prims.length; i++) {
        if (!throwsType(function() { wm.set(prims[i], "val"); }, "TypeError")) {
            allThrew = false;
        }
        if (!throwsType(function() { ws.add(prims[i]); }, "TypeError")) {
            allThrew = false;
        }
    }

    check("weakmap-primitive-throws",
          allThrew && wm.get(k) === 123 && ws.has(k) === true,
          "WeakMap.prototype.set and WeakSet.prototype.add throw TypeError on primitive keys");
})();

if (failures > 0) {
    throw new Error("rz-js-es2023-stdlib.js had " + failures + " failure(s)");
}
