/* Regression test for ES6 class async methods and static async methods.
 * Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

/* 1. Plain members named "async" remain non-async methods, fields, getters. */
class PlainAsyncMethod {
    async() {
        return 7;
    }
}
check(new PlainAsyncMethod().async() === 7,
      "class-async-plain-name",
      "plain method named async() returns 7 synchronously");

class PlainAsyncField {
    async = 42;
}
check(new PlainAsyncField().async === 42,
      "class-async-plain-name",
      "plain field named async has value 42");

class PlainAsyncGetter {
    get async() {
        return "getter-ok";
    }
}
check(new PlainAsyncGetter().async === "getter-ok",
      "class-async-plain-name",
      "getter named async returns getter-ok");

/* 2. Invalid async class syntax throws SyntaxError. */
(function () {
    var cases = [
        ["async constructor()", "class Bad1 { async constructor() {} }"],
        ["async field", "class Bad2 { async x = 1; }"],
        ["async getter", "class Bad3 { async get x() { return 1; } }"]
    ];
    var i;
    for (i = 0; i < cases.length; i++) {
        var threw = false;
        try {
            new Function(cases[i][1]);
        } catch (e) {
            threw = (e instanceof SyntaxError);
        }
        check(threw, "class-async-invalid", cases[i][0] + " throws SyntaxError");
    }
})();

/* 3. Instance and static async methods, computed keys, super, params, catch. */
var instKey = "compAsync";
var staticKey = "compStaticAsync";

class Base {
    constructor(base) {
        this.base = base;
    }
    greet() {
        return "hello";
    }
}

class Derived extends Base {
    constructor(base) {
        super(base);
    }
    async m(x) {
        var a = await Promise.resolve(x);
        var b = await (a + this.base);
        return b;
    }
    static async sm(x) {
        var v = await Promise.resolve(x * 3);
        return v + 1;
    }
    static async constructor() {
        return await Promise.resolve("static-ctor-ok");
    }
    async [instKey](v) {
        return (await Promise.resolve(v)) + ":" + this.base;
    }
    static async [staticKey](v) {
        return "s:" + (await Promise.resolve(v));
    }
    async greet() {
        var sp = await Promise.resolve(" ");
        return super.greet() + sp + "world";
    }
    async fail() {
        try {
            await Promise.reject(new Error("boom"));
            return "unreachable";
        } catch (e) {
            return "caught:" + e.message;
        }
    }
    async add(a, b = 10) {
        return (await Promise.resolve(a)) + b;
    }
}

var d = new Derived(5);

Promise.all([
    d.m(4),
    Derived.sm(6),
    Derived.constructor(),
    d[instKey]("k"),
    Derived[staticKey]("ok"),
    d.greet(),
    d.fail(),
    d.add(3)
]).then(function (vals) {
    check(vals[0] === 9,
          "class-async-method",
          "instance async m(4) with this.base==5 resolves to 9 (got " + vals[0] + ")");
    check(vals[1] === 19,
          "class-async-method",
          "static async sm(6) resolves to 19 (got " + vals[1] + ")");
    check(vals[2] === "static-ctor-ok",
          "class-async-method",
          "static async constructor() resolves to static-ctor-ok (got " + vals[2] + ")");
    check(vals[3] === "k:5",
          "class-async-computed",
          "computed async [instKey]('k') resolves to k:5 (got " + vals[3] + ")");
    check(vals[4] === "s:ok",
          "class-async-computed",
          "static computed async [staticKey]('ok') resolves to s:ok (got " + vals[4] + ")");
    check(vals[5] === "hello world",
          "class-async-super",
          "derived async greet() with super.greet() resolves to 'hello world' (got " + vals[5] + ")");
    check(vals[6] === "caught:boom",
          "class-async-reject",
          "async method catches rejected await (got " + vals[6] + ")");
    check(vals[7] === 13,
          "class-async-params",
          "async add(3) with default param resolves to 13 (got " + vals[7] + ")");
}).catch(function (e) {
    print("FAIL [class-async-method]: unexpected rejection: " + e);
});
