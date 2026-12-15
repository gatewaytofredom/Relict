/* ES6 stdlib builtins test for RetroZilla SpiderMonkey (kanban card 164).
   Runs in xpcshell AND the browser: standard JS + print() only. */

function assert(cond, msg) {
    if (!cond) {
        print("FAIL: " + msg);
        throw new Error("Assertion failed: " + msg);
    }
    print("PASS: " + msg);
}

function eq(a, b, msg) {
    assert(a === b, msg + " (got " + a + ", want " + b + ")");
}

/* --- Array.isArray --- */
eq(Array.isArray([]), true, "Array.isArray([])");
eq(Array.isArray(new Array(3)), true, "Array.isArray(new Array(3))");
eq(Array.isArray([1, 2]), true, "Array.isArray([1,2])");
eq(Array.isArray({}), false, "Array.isArray({})");
eq(Array.isArray("x"), false, "Array.isArray(string)");
eq(Array.isArray(null), false, "Array.isArray(null)");
eq(Array.isArray(undefined), false, "Array.isArray(undefined)");
eq(Array.isArray(42), false, "Array.isArray(number)");

/* --- Array.from / Array.of --- */
eq(Array.from("ab").join(","), "a,b", "Array.from string");
eq(Array.of(1, 2, 3).length, 3, "Array.of length");
eq(Array.of(7)[0], 7, "Array.of element");

/* --- Array.prototype.includes / find / findIndex --- */
eq([1, 2, 3].includes(2), true, "includes hit");
eq([1, 2, 3].includes(9), false, "includes miss");
eq([NaN].includes(NaN), true, "includes NaN");
eq([1, 2, 3].find(function (x) { return x > 1; }), 2, "find");
eq([1, 2, 3].findIndex(function (x) { return x > 1; }), 1, "findIndex");

/* --- Array.prototype.flat / flatMap --- */
eq([1, [2, [3, [4]]]].flat().join(","), "1,2,3,4", "flat default depth 1");
eq([1, [2, [3, [4]]]].flat(2).join(","), "1,2,3,4", "flat depth 2");
eq([1, [2, [3]]].flat(99).join(","), "1,2,3", "flat deep");
eq([1, 2, 3].flatMap(function (x) { return [x, x * 10]; }).join(","),
   "1,10,2,20,3,30", "flatMap expand");
eq([1, [2, [3]]].flatMap(function (x) { return [x]; }).join(","),
   "1,2,3", "flatMap one level");

/* --- Array.prototype.at --- */
var aa = [10, 20, 30];
eq(aa.at(0), 10, "at(0)");
eq(aa.at(-1), 30, "at(-1)");
eq(aa.at(5), undefined, "at out of bounds");
eq(aa.at(-5), undefined, "at negative out of bounds");

/* --- Array.prototype.fill --- */
eq([1, 2, 3, 4, 5].fill(0).join(","), "0,0,0,0,0", "fill all");
eq([1, 2, 3, 4, 5].fill(9, 1, 3).join(","), "1,9,9,4,5", "fill range");
eq([1, 2, 3].fill(7, -2).join(","), "1,7,7", "fill negative start");
eq([1, 2, 3].fill(7, 0, -1).join(","), "7,7,3", "fill negative end");

/* --- Array.prototype.copyWithin --- */
eq([1, 2, 3, 4, 5].copyWithin(0, 3).join(","), "4,5,3,4,5", "copyWithin basic");
eq([1, 2, 3, 4, 5].copyWithin(1, 0, 2).join(","), "1,1,2,4,5", "copyWithin range");
eq([1, 2, 3].copyWithin(0, 5).join(","), "1,2,3", "copyWithin oob start");

/* --- String.prototype.trim / trimStart / trimEnd --- */
eq("  hi \t\n".trim(), "hi", "trim both ends");
eq("  hi ".trimStart(), "hi ", "trimStart");
eq("  hi ".trimEnd(), "  hi", "trimEnd");
eq("\u00a0\u2003x\u3000\u2028\ufeff".trim(), "x", "trim unicode whitespace");
eq("".trim(), "", "trim empty");
eq("abc".trim(), "abc", "trim no-op");

/* --- String.prototype.startsWith / endsWith / includes --- */
eq("hello".startsWith("he"), true, "startsWith hit");
eq("hello".startsWith("lo"), false, "startsWith miss");
eq("hello".endsWith("lo"), true, "endsWith hit");
eq("hello".includes("ell"), true, "includes hit");
eq("hello".includes("z"), false, "includes miss");

/* --- String.prototype.repeat / padStart / padEnd --- */
eq("ab".repeat(3), "ababab", "repeat");
eq("5".padStart(3, "0"), "005", "padStart");
eq("5".padEnd(3, "0"), "500", "padEnd");
eq("ab".padStart(1), "ab", "padStart no-op");

/* --- String.prototype.at --- */
eq("hello".at(1), "e", "string at(1)");
eq("hello".at(-2), "l", "string at(-2)");
eq("hello".at(99), undefined, "string at out of bounds");

/* --- String.prototype.replaceAll --- */
eq("a-b-c".replaceAll("-", "+"), "a+b+c", "replaceAll basic");
eq("aaa".replaceAll("aa", "b"), "ba", "replaceAll non-overlapping");
eq("abc".replaceAll("x", "y"), "abc", "replaceAll no match");
eq("abc".replaceAll("", "-"), "-a-b-c-", "replaceAll empty search");
eq("aaa".replaceAll("a", ""), "", "replaceAll empty replacement");

/* --- Object.fromEntries / hasOwn / is --- */
var fe = Object.fromEntries([["a", 1], ["b", 2]]);
eq(fe.a, 1, "fromEntries a");
eq(fe.b, 2, "fromEntries b");
var oo = { x: 1 };
eq(Object.hasOwn(oo, "x"), true, "hasOwn own property");
eq(Object.hasOwn(oo, "toString"), false, "hasOwn inherited is false");
eq(Object.hasOwn(oo, "y"), false, "hasOwn missing");
eq(Object.hasOwn([1, 2], "length"), true, "hasOwn array length");
eq(Object.hasOwn([1, 2], "0"), true, "hasOwn array index");
eq(Object.is(NaN, NaN), true, "Object.is NaN NaN");
eq(Object.is(0, -0), false, "Object.is +0 -0");
eq(Object.is(-0, -0), true, "Object.is -0 -0");
eq(Object.is(5, 5), true, "Object.is 5 5");
eq(Object.is("a", "a"), true, "Object.is equal strings");
eq(Object.is({}, {}), false, "Object.is distinct objects");
eq(Object.is(null, null), true, "Object.is null null");

print("PASS: rz-js-core-stdlib-es6 complete");
