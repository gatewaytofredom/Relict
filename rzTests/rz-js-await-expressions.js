/* Regression test for unparenthesized await in call arguments and expressions.
 * Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

function pair(a, b) {
    return a + ":" + b;
}

function Pair(a, b) {
    this.a = a;
    this.b = b;
}

async function testPushAwait() {
    var arr = [];
    arr.push(await Promise.resolve(1));
    arr.push(await Promise.resolve(2));
    return arr.join(",");
}

async function testMultiCallArgs() {
    var a = Promise.resolve("x");
    var b = Promise.resolve("y");
    return pair(await a, await b);
}

async function testNewCallArgs() {
    var p = new Pair(await Promise.resolve(10), await Promise.resolve(20));
    return p.a + p.b;
}

async function testCommaExpr() {
    var a = Promise.resolve(1);
    var b = Promise.resolve(2);
    return (await a, await b);
}

async function testMixedExprs() {
    var sum = await Promise.resolve(3) + await Promise.resolve(4);
    var neg = !await Promise.resolve(false);
    var dbl = await await Promise.resolve(Promise.resolve(5));
    var tpl = `${await Promise.resolve("hi")}-${await Promise.resolve("there")}`;
    return sum + "|" + neg + "|" + dbl + "|" + tpl;
}

const testAsyncArrowArgs = async (x, y) => pair(await x, await y);

async function* testAsyncGenArgs() {
    var arr = [];
    arr.push(await Promise.resolve(42));
    yield arr[0];
    yield await Promise.resolve(99);
}

/* Sync generator unparenthesized yield in call args still throws SyntaxError. */
(function () {
    var threw = false;
    try {
        new Function("function* g() { pair(yield 1); }");
    } catch (e) {
        threw = (e instanceof SyntaxError);
    }
    check(threw, "await-call-args", "unparenthesized yield in call args still throws SyntaxError");
})();

Promise.all([
    testPushAwait(),
    testMultiCallArgs(),
    testNewCallArgs(),
    testCommaExpr(),
    testMixedExprs(),
    testAsyncArrowArgs(Promise.resolve(7), Promise.resolve(8)),
    (async function () {
        var out = [];
        for await (const v of testAsyncGenArgs()) {
            out.push(v);
        }
        return out.join(",");
    })()
]).then(function (vals) {
    check(vals[0] === "1,2", "await-call-args", "arr.push(await Promise.resolve(...)) == 1,2 (got " + vals[0] + ")");
    check(vals[1] === "x:y", "await-call-args", "pair(await a, await b) == x:y (got " + vals[1] + ")");
    check(vals[2] === 30, "await-call-args", "new Pair(await a, await b) == 30 (got " + vals[2] + ")");
    check(vals[3] === 2, "await-call-args", "(await a, await b) == 2 (got " + vals[3] + ")");
    check(vals[4] === "7|true|5|hi-there", "await-call-args", "mixed await expressions (got " + vals[4] + ")");
    check(vals[5] === "7:8", "await-call-args", "async arrow pair(await x, await y) == 7:8 (got " + vals[5] + ")");
    check(vals[6] === "42,99", "await-call-args", "async generator push(await ...) + yield await ... == 42,99 (got " + vals[6] + ")");
}).catch(function (e) {
    print("FAIL [await-call-args]: unexpected rejection: " + e);
});
