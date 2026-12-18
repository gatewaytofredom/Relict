/* Regression tests for 4 SpiderMonkey crashes found by the Win98 SE fleet:
 * 1. let-destructuring in heavyweight functions emitting JSOP_NOP + atomIndex
 * 2. AsyncStep / rz_AsyncRunner leaving box unrooted across GC
 * 3. Computed property keys in object destructuring ({[expr]: x, ...rest})
 * 4. Object.freeze / Object.seal / tagged templates mutating shared sprop->attrs
 */
(function () {
    var passed = 0;
    var failed = 0;
    function assert(id, cond, msg) {
        if (cond) {
            passed++;
            print("PASS [" + id + "]: " + msg);
        } else {
            failed++;
            print("FAIL [" + id + "]: " + msg);
        }
    }

    /* 1. let destructuring inside heavyweight / generator function with >= 25 atoms */
    (function () {
        function* genDestruct(obj) {
            var a0=0,a1=1,a2=2,a3=3,a4=4,a5=5,a6=6,a7=7,a8=8,a9=9;
            var b0=0,b1=1,b2=2,b3=3,b4=4,b5=5,b6=6,b7=7,b8=8,b9=9;
            var c0=0,c1=1,c2=2,c3=3,c4=4;
            let { alpha, beta, gamma, delta } = obj;
            eval(""); /* force heavyweight */
            yield alpha + beta + gamma + delta + a0 + b0 + c0;
        }
        var g = genDestruct({ alpha: 10, beta: 20, gamma: 30, delta: 40 });
        var r = g.next();
        assert("let-destruct-heavyweight", r.value === 100 && !r.done,
               "let destructuring in heavyweight generator yields 100 (got " + r.value + ")");
    })();

    /* 2. Computed property key in object destructuring + object rest + GC */
    (function () {
        var k1 = "foo" + "Bar";
        var k2 = "baz";
        var src = { fooBar: 42, baz: 99, keep: 7 };
        function runComputed() {
            var { [k1]: v1, [k2]: v2, ...rest } = src;
            return { v1: v1, v2: v2, rest: rest };
        }
        if (typeof gc === "function") {
            gc();
            gc();
        }
        var out = runComputed();
        assert("computed-destruct-val", out.v1 === 42 && out.v2 === 99,
               "computed destructuring extracted 42 and 99");
        assert("computed-destruct-rest",
               out.rest.keep === 7 && !("fooBar" in out.rest) && !("baz" in out.rest),
               "object rest excluded computed keys");
    })();

    /* 3. Object.freeze / Object.seal must not mutate shared JSScopeProperty in place */
    (function () {
        var i;
        for (i = 0; i < 64; i++) {
            var frozen = { x: 1, y: 2, z: 3 };
            Object.freeze(frozen);
            var mutable = { x: 10, y: 20, z: 30 };
            mutable.x = 99;
            if (mutable.x !== 99) {
                assert("freeze-no-shared-mutation", false,
                       "Object.freeze leaked READONLY to sibling object at iter " + i);
                return;
            }
            var sealed = { p: 1, q: 2 };
            Object.seal(sealed);
        }
        if (typeof gc === "function") {
            gc();
            gc();
        }
        /* Allocate fresh objects with same property names to probe propertyTreeHash */
        var fresh = { x: 1, y: 2, z: 3 };
        fresh.x = 123;
        assert("freeze-no-shared-mutation", fresh.x === 123,
               "Object.freeze/seal preserves propertyTreeHash across GC and leaves siblings writable");
    })();

    /* 4. Tagged template literal freeze must not corrupt propertyTreeHash across GC */
    (function () {
        function tag(strings) {
            return strings[0] + "|" + strings.raw[0];
        }
        var s = tag`hello\nworld`;
        if (typeof gc === "function") {
            gc();
            gc();
        }
        assert("tagged-template-freeze", s === "hello\nworld|hello\\nworld",
               "tagged template freeze survives GC cleanly");
    })();

    /* 5. Async function with GC pressure between steps */
    (function () {
        var ok = false;
        async function doAsync() {
            var a = await Promise.resolve(21);
            if (typeof gc === "function") gc();
            var b = await Promise.resolve(21);
            return a + b;
        }
        var p = doAsync();
        if (typeof gc === "function") gc();
        assert("async-rooting", p && typeof p.then === "function",
               "async function returned Promise cleanly under GC");
    })();

    print("SUMMARY: " + passed + " passed, " + failed + " failed");
})();
