/* Regression test for for-let-of per-iteration closures and iterator.return()
 * on abrupt loop exit (break, throw, return, labeled break/continue).
 * Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

/* 1. for (let x of [10, 20, 30]) with arrow closure captures [10, 20, 30] */
(function () {
    var f = [];
    for (let x of [10, 20, 30]) f.push(() => x);
    var res = f.map(function (fn) { return fn(); }).join(",");
    check(res === "10,20,30",
          "for-let-of-closure",
          "for (let x of [10,20,30]) arrow closure captures 10,20,30 (got " + res + ")");
})();

/* 2. for (const x of [10, 20, 30]) with arrow closure captures [10, 20, 30] */
(function () {
    var f = [];
    for (const x of [10, 20, 30]) f.push(() => x);
    var res = f.map(function (fn) { return fn(); }).join(",");
    check(res === "10,20,30",
          "for-let-of-closure",
          "for (const x of [10,20,30]) arrow closure captures 10,20,30 (got " + res + ")");
})();

/* 3. for (let x of ...) with continue preserves per-iteration closures */
(function () {
    var f = [];
    for (let x of [1, 2, 3]) {
        if (x === 2) continue;
        f.push(() => x);
    }
    var res = f.map(function (fn) { return fn(); }).join(",");
    check(res === "1,3",
          "for-let-of-closure",
          "for (let x of [1,2,3]) with continue captures 1,3 (got " + res + ")");
})();

/* 4. for (let x of ...) with break preserves per-iteration closures */
(function () {
    var f = [];
    for (let x of [10, 20, 30]) {
        f.push(() => x);
        if (x === 20) break;
    }
    var res = f.map(function (fn) { return fn(); }).join(",");
    check(res === "10,20",
          "for-let-of-closure",
          "for (let x of [10,20,30]) with break captures 10,20 (got " + res + ")");
})();

/* 5. for (let [a, b] of ...) destructuring with arrow closure */
(function () {
    var f = [];
    for (let [a, b] of [[1, 2], [3, 4]]) f.push(() => a + ":" + b);
    var res = f.map(function (fn) { return fn(); }).join(";");
    check(res === "1:2;3:4",
          "for-let-of-closure",
          "for (let [a,b] of ...) destructuring closure captures 1:2;3:4 (got " + res + ")");
})();

/* 6. for (let x of ...) mutating captured binding per iteration */
(function () {
    var f = [];
    for (let x of [10, 20]) f.push(() => ++x);
    var res = f[0]() + "," + f[0]() + "," + f[1]();
    check(res === "11,12,21",
          "for-let-of-closure",
          "for (let x of [10,20]) mutation is isolated per iteration (got " + res + ")");
})();

/* Helper to build a tracked iterable */
function makeTrackedIterable(limit, throwAt) {
    var state = { calls: 0, thisOk: false };
    var iterObj = {};
    var it = {};
    iterObj.next = function () {
        if (throwAt !== undefined && state.calls === -1) {
            throw new Error("next-err");
        }
        if (limit !== undefined && state.i >= limit) {
            return { value: undefined, done: true };
        }
        return { value: state.i++, done: false };
    };
    iterObj.return = function () {
        state.calls++;
        state.thisOk = (this === iterObj);
        return { value: undefined, done: true };
    };
    state.i = 0;
    it[Symbol.iterator] = function () {
        state.i = 0;
        return iterObj;
    };
    return { it: it, state: state, iterObj: iterObj };
}

/* 7. break invokes iterator.return() once with this === iterator */
(function () {
    var t = makeTrackedIterable();
    for (const x of t.it) {
        if (x === 2) break;
    }
    check(t.state.calls === 1 && t.state.thisOk,
          "for-of-iterator-return",
          "break invokes iterator.return() once with receiver === iterator");
})();

/* 8. throw inside loop body invokes iterator.return() and rethrows */
(function () {
    var t = makeTrackedIterable();
    var caught = null;
    try {
        for (const x of t.it) {
            if (x === 1) throw new Error("body-boom");
        }
    } catch (e) {
        caught = e.message;
    }
    check(caught === "body-boom" && t.state.calls === 1 && t.state.thisOk,
          "for-of-iterator-return",
          "throw inside loop invokes iterator.return() and rethrows original error");
})();

/* 9. return from function inside for..of invokes iterator.return() */
(function () {
    var t = makeTrackedIterable();
    function run() {
        for (const x of t.it) {
            if (x === 2) return x * 10;
        }
        return -1;
    }
    var retVal = run();
    check(retVal === 20 && t.state.calls === 1 && t.state.thisOk,
          "for-of-iterator-return",
          "return inside for..of invokes iterator.return() and returns 20");
})();

/* 10. labeled break out of for..of invokes iterator.return() */
(function () {
    var t = makeTrackedIterable();
    outer: for (let k = 0; k < 2; k++) {
        for (const x of t.it) {
            if (x === 1) break outer;
        }
    }
    check(t.state.calls === 1 && t.state.thisOk,
          "for-of-iterator-return",
          "labeled break out of for..of invokes iterator.return()");
})();

/* 11. labeled continue out of for..of invokes iterator.return() */
(function () {
    var t = makeTrackedIterable();
    var outerRuns = 0;
    outer: for (var k = 0; k < 2; k++) {
        outerRuns++;
        for (const x of t.it) {
            if (x === 1) continue outer;
        }
    }
    check(outerRuns === 2 && t.state.calls === 2,
          "for-of-iterator-return",
          "labeled continue out of for..of invokes iterator.return() on each exit");
})();

/* 12. normal exhaustion (done: true) does NOT invoke iterator.return() */
(function () {
    var t = makeTrackedIterable(3);
    var sum = 0;
    for (const x of t.it) {
        sum += x;
    }
    check(sum === 3 && t.state.calls === 0,
          "for-of-iterator-return",
          "normal completion does not invoke iterator.return()");
})();

/* 13. exception thrown by iterator.next() does NOT invoke iterator.return() */
(function () {
    var returnCalls = 0;
    var it = {};
    it[Symbol.iterator] = function () {
        return {
            next: function () { throw new Error("next-failed"); },
            return: function () { returnCalls++; return { done: true }; }
        };
    };
    var caught = null;
    try {
        for (const x of it) {}
    } catch (e) {
        caught = e.message;
    }
    check(caught === "next-failed" && returnCalls === 0,
          "for-of-iterator-return",
          "exception in iterator.next() does not invoke iterator.return()");
})();

/* 14. for (let x of it) combining per-iteration closures and break -> return() */
(function () {
    var t = makeTrackedIterable();
    var f = [];
    for (let x of t.it) {
        f.push(() => x);
        if (x === 2) break;
    }
    var res = f.map(function (fn) { return fn(); }).join(",");
    check(res === "0,1,2" && t.state.calls === 1,
          "for-of-iterator-return",
          "for (let x of it) captures 0,1,2 and calls return() on break (got " + res + ")");
})();

/* 15. iterator without .return method breaks cleanly */
(function () {
    var it = {};
    it[Symbol.iterator] = function () {
        var i = 0;
        return { next: function () { return { value: i++, done: false }; } };
    };
    var last = -1;
    for (const x of it) {
        last = x;
        if (x === 2) break;
    }
    check(last === 2,
          "for-of-iterator-return",
          "iterator without .return method breaks cleanly");
})();
