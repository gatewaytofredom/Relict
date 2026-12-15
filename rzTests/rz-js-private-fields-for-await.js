/* Regression test for ES2022 private class fields/methods (#x, #m),
 * class static {} initialization blocks, and async function* / for await...of.
 * Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

/* 1. Private class fields, methods, accessors, static private, brand checks */
(function () {
    class Counter {
        getX() { return this.#x; }
        #x = 7;
        #y;
        #double(n) { return n * 2; }
        get #val() { return this.#x + 1; }
        set #val(v) { this.#x = v; }
        static #count = 100;
        static #incCount() { return ++Counter.#count; }

        constructor(v) {
            if (v !== undefined) this.#x = v;
        }
        inc() {
            this.#x += 3;
            return this.#x++;
        }
        callPrivateMethod() {
            return this.#double(this.#x);
        }
        useAccessor(v) {
            var before = this.#val;
            this.#val = v;
            return before + ":" + this.#val;
        }
        hasX(obj) {
            return #x in obj;
        }
        getY() {
            return this.#y;
        }
        static nextStatic() {
            return this.#incCount();
        }
    }

    var a = new Counter();
    var b = new Counter(20);
    check(a.getX() === 7 && b.getX() === 20, "private-fields",
          "per-instance private fields are independent");
    check(a.getY() === undefined, "private-fields",
          "uninitialized private field defaults to undefined");
    check(a.inc() === 10 && a.getX() === 11, "private-fields",
          "compound assignment and post-increment on private field");
    check(b.callPrivateMethod() === 40, "private-fields",
          "private method executes with instance this");
    check(a.useAccessor(50) === "12:51", "private-fields",
          "private getter and setter work");
    check(Counter.nextStatic() === 101 && Counter.nextStatic() === 102,
          "private-fields", "static private field and method work");
    check(Object.keys(a).length === 0 && !("#x" in a), "private-fields",
          "private fields are not enumerable own properties");
    check(a.hasX(a) === true && a.hasX({}) === false, "private-fields",
          "#x in obj brand check works");

    var threwSyntax = false;
    try {
        new Function("class C { #x = 1; } return new C().#x;");
    } catch (e) {
        threwSyntax = (e instanceof SyntaxError);
    }
    check(threwSyntax, "private-fields",
          "external access to #x throws SyntaxError");

    var threwType = false;
    try {
        a.getX.call({});
    } catch (e) {
        threwType = (e instanceof TypeError);
    }
    check(threwType, "private-fields",
          "accessing #x on non-instance throws TypeError");

    class Base {
        constructor(v) { this.base = v; }
    }
    class Sub extends Base {
        #sub = 9;
        constructor(v) { super(v); }
        getBoth() { return this.base + this.#sub; }
    }
    check(new Sub(5).getBoth() === 14, "private-fields",
          "private fields work in derived class after super()");
})();

/* 2. Class static {} initialization blocks */
(function () {
    var order = [];
    class Config {
        static a = (order.push("a"), 1);
        static #secret = 40;
        static {
            var local = 2;
            order.push("block1");
            this.b = this.a + local;
            this.fromSecret = this.#secret + 2;
        }
        static c = (order.push("c"), 3);
        static {
            order.push("block2");
            this.sum = this.a + this.b + this.c;
        }
        static getSecret() { return this.#secret; }
    }

    check(Config.b === 3 && Config.sum === 7, "static-blocks",
          "static {} blocks initialize class properties with this === class");
    check(Config.fromSecret === 42 && Config.getSecret() === 42, "static-blocks",
          "static {} block can access static private fields");
    check(order.join(",") === "a,block1,c,block2", "static-blocks",
          "static fields and static {} blocks execute in declaration order");
})();

/* 3. async function* and for await...of */
async function* genAsync(n) {
    var i;
    for (i = 1; i <= n; i++) {
        var v = await Promise.resolve(i * 10);
        yield v;
    }
}

async function runForAwaitTests() {
    var out1 = [];
    for await (const x of genAsync(3)) {
        out1.push(x);
    }
    check(out1.join(",") === "10,20,30", "for-await-of",
          "for await...of iterates async function*");

    var closed = false;
    var customAsync = {};
    customAsync[Symbol.asyncIterator] = function () {
        var i = 0;
        return {
            next: function () {
                i++;
                if (i <= 4) {
                    return Promise.resolve({ value: i, done: false });
                }
                return Promise.resolve({ value: undefined, done: true });
            },
            return: function () {
                closed = true;
                return Promise.resolve({ done: true });
            }
        };
    };

    var out2 = [];
    for await (const v of customAsync) {
        out2.push(v);
        if (v === 2) break;
    }
    check(out2.join(",") === "1,2" && closed === true, "for-await-of",
          "for await...of iterates Symbol.asyncIterator and closes on break");

    var out3 = [];
    for await (const p of [Promise.resolve("a"), Promise.resolve("b")]) {
        out3.push(p);
    }
    check(out3.join(",") === "a,b", "for-await-of",
          "for await...of awaits sync iterable of promises");
}

runForAwaitTests().catch(function (e) {
    print("FAIL [for-await-of]: unexpected rejection: " + e);
});
