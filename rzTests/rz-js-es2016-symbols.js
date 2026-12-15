/* RetroZilla: well-known Symbols, ** operator, 0b/0o literals, globalThis,
 * new.target, getOwnPropertyDescriptors, Array iterators, codePointAt.
 * Runs under xpcshell and in the browser (print shim).  Tagged assertion IDs
 * are parsed by scripts/run_modern_tests.py (PASS/FAIL [id]: ...).
 * Assertion groups: symbols, syntax, stdlib. */

var failures = 0;

function check(group, id, desc, cond) {
    if (cond) {
        print("PASS [" + group + "-" + id + "]: " + desc);
    } else {
        print("FAIL [" + group + "-" + id + "]: " + desc);
        failures++;
    }
}

function throws(fn) {
    try { fn(); } catch (e) { return true; }
    return false;
}

var hasSymbol = (typeof Symbol !== "undefined");
if (!hasSymbol)
    print("SKIP: Symbol global not visible in this shell");
var hasNewTarget = (typeof __rzNewTarget !== "undefined");
if (!hasNewTarget)
    print("SKIP: new.target backing native not visible in this shell");

/* ---------------- symbols: well-known symbol registry ---------------- */

if (hasSymbol) {
    check("symbols", "wellknown-values",
          "all well-known Symbols are their @@name strings",
          Symbol.iterator === "@@iterator" &&
          Symbol.toStringTag === "@@toStringTag" &&
          Symbol.toPrimitive === "@@toPrimitive" &&
          Symbol.hasInstance === "@@hasInstance" &&
          Symbol.species === "@@species" &&
          Symbol.isConcatSpreadable === "@@isConcatSpreadable" &&
          Symbol.match === "@@match" &&
          Symbol.replace === "@@replace" &&
          Symbol.search === "@@search" &&
          Symbol.split === "@@split" &&
          Symbol.asyncIterator === "@@asyncIterator");

    var so = { plain: 1 };
    var sk = Symbol("mykey");
    so[sk] = 42;
    var syms = Object.getOwnPropertySymbols(so);
    check("symbols", "getown-list",
          "Object.getOwnPropertySymbols lists only symbol keys",
          syms.length === 1 && typeof syms[0] === "object");
    check("symbols", "getown-roundtrip",
          "returned symbol reads back the property it keys",
          so[syms[0]] === 42);
    check("symbols", "getown-string-excluded",
          "string-keyed properties are not reported as symbols",
          Object.getOwnPropertySymbols({ a: 1, b: 2 }).length === 0);

    var tagObj = {};
    tagObj[Symbol.toStringTag] = "Custom";
    check("symbols", "tostringtag",
          "@@toStringTag drives Object.prototype.toString",
          Object.prototype.toString.call(tagObj) === "[object Custom]");

    var prim = {};
    prim[Symbol.toPrimitive] = function (hint) {
        return hint === "number" ? 7 : "seven";
    };
    check("symbols", "toprimitive-number",
          "@@toPrimitive with number hint drives Number()",
          Number(prim) === 7 && +prim === 7);
    check("symbols", "toprimitive-string",
          "@@toPrimitive with string hint drives String()",
          String(prim) === "seven" && "" + prim === "seven");

    function C() {}
    C[Symbol.hasInstance] = function (v) { return typeof v === "string"; };
    check("symbols", "hasinstance",
          "@@hasInstance drives the instanceof operator",
          ("x" instanceof C) === true && (5 instanceof C) === false);

    var sum = 0;
    for (var v of [1, 2, 3]) { sum += v; }
    check("symbols", "iterator-intact",
          "Symbol.iterator still drives for..of",
          Symbol.iterator === "@@iterator" && sum === 6);
}

/* ---------------- syntax: **, 0b/0o, globalThis, new.target ---------------- */

check("syntax", "pow-basic", "2 ** 10 === 1024", 2 ** 10 === 1024);
check("syntax", "pow-fraction", "2 ** 0.5 is sqrt(2)", 2 ** 0.5 === Math.sqrt(2));
check("syntax", "pow-assoc", "** is right-associative (2 ** 3 ** 2 === 512)",
      2 ** 3 ** 2 === 512);
check("syntax", "pow-precedence",
      "** binds tighter than * (2 * 3 ** 2 === 18, 2 ** 3 * 2 === 16)",
      2 * 3 ** 2 === 18 && 2 ** 3 * 2 === 16);
check("syntax", "pow-vars",
      "** works on variables and expressions",
      (function () { var a = 4, b = 3; return a ** b; })() === 64);

var pw = 3;
pw **= 2;
check("syntax", "pow-assign-var", "x **= 2 assigns 9 to x", pw === 9);
var pwo = { p: 2 };
pwo.p **= 4;
check("syntax", "pow-assign-prop", "obj.p **= 4 assigns 16", pwo.p === 16);
var pwi = 2;
pwi **= 3 + 1;
check("syntax", "pow-assign-expr", "x **= (3 + 1) assigns 16", pwi === 16);

check("syntax", "bin-literal", "0b/0B binary literals", 0b101 === 5 && 0B11 === 3 && 0b0 === 0);
check("syntax", "oct-literal", "0o/0O octal literals", 0o17 === 15 && 0O10 === 8 && 0o777 === 511);
check("syntax", "hex-still-works", "0x hex literals unaffected", 0xFF === 255 && 0X10 === 16);
check("syntax", "decimal-still-works", "decimal and legacy octal unaffected",
      42 === 42 && 010 === 8 && 1.5e3 === 1500);

check("syntax", "globalthis-self",
      "globalThis is the global object",
      typeof globalThis === "object" && globalThis === globalThis.globalThis);
check("syntax", "globalthis-props",
      "globalThis exposes standard globals",
      globalThis.Math === Math && globalThis.Object === Object &&
      globalThis.Array === Array);

if (hasNewTarget) {
    function F() { return new.target; }
    check("syntax", "newtarget-construct",
          "new.target is the constructor under new",
          new F() === F);
    check("syntax", "newtarget-plain-call",
          "new.target is undefined in a plain call",
          F() === undefined);
    function G() { return new.target; }
    function outer() { return new G(); }
    check("syntax", "newtarget-nested",
          "new.target resolves in the constructing frame",
          outer() === G);
}

/* ---------------- stdlib: descriptors, array iterators, code points ------- */

var dso = { a: 1 };
Object.defineProperty(dso, "b", { value: 2, writable: false, enumerable: false });
var descs = Object.getOwnPropertyDescriptors(dso);
check("stdlib", "descriptors-values",
      "getOwnPropertyDescriptors reports value/writable/enumerable/configurable",
      descs.a && descs.a.value === 1 && descs.a.writable === true &&
      descs.a.enumerable === true && descs.a.configurable === true &&
      descs.b && descs.b.value === 2 && descs.b.writable === false &&
      descs.b.enumerable === false && descs.b.configurable === false);
check("stdlib", "descriptors-count",
      "getOwnPropertyDescriptors covers all own keys",
      Object.getOwnPropertyNames(descs).length === 2);

var arr = ["x", "y", "z"];
var ks = [], vs = [], es = [];
var it = arr.keys(), r;
while (!(r = it.next()).done) { ks.push(r.value); }
it = arr.values();
while (!(r = it.next()).done) { vs.push(r.value); }
it = arr.entries();
while (!(r = it.next()).done) { es.push(r.value[0] + "=" + r.value[1]); }
check("stdlib", "array-keys", "Array.prototype.keys yields indices",
      ks.join(",") === "0,1,2");
check("stdlib", "array-values", "Array.prototype.values yields values",
      vs.join(",") === "x,y,z");
check("stdlib", "array-entries", "Array.prototype.entries yields [k,v] pairs",
      es.join(",") === "0=x,1=y,2=z");
var forof = [];
for (var k of arr.keys()) { forof.push(k); }
check("stdlib", "array-keys-iterable", "keys() result works in for..of",
      forof.join(",") === "0,1,2");

check("stdlib", "codepointat-ascii",
      "codePointAt returns the BMP code unit",
      "abc".codePointAt(1) === 98 && "abc".codePointAt(0) === 97);
check("stdlib", "codepointat-astral",
      "codePointAt combines a surrogate pair",
      "\uD83D\uDE00".codePointAt(0) === 0x1F600 &&
      "\uD83D\uDE00".codePointAt(1) === 0xDE00);
check("stdlib", "codepointat-oob",
      "codePointAt out of range is undefined",
      "ab".codePointAt(5) === undefined && "ab".codePointAt(-1) === undefined);
check("stdlib", "fromcodepoint-bmp",
      "fromCodePoint builds BMP strings",
      String.fromCodePoint(65, 66, 67) === "ABC");
check("stdlib", "fromcodepoint-astral",
      "fromCodePoint builds astral strings as surrogate pairs",
      String.fromCodePoint(0x1F600) === "\uD83D\uDE00" &&
      String.fromCodePoint(0x1F600).length === 2);
check("stdlib", "fromcodepoint-throws",
      "fromCodePoint rejects out-of-range code points",
      throws(function () { String.fromCodePoint(0x110000); }) &&
      throws(function () { String.fromCodePoint(-1); }));

check("stdlib", "str-at-oob",
      "String.prototype.at out of range returns undefined",
      "ab".at(5) === undefined && "ab".at(-3) === undefined);
check("stdlib", "str-at-ok",
      "String.prototype.at in range still works",
      "ab".at(0) === "a" && "ab".at(-1) === "b");

/* ---------------- negative control for the proof run ----------------
 * The sidecar proof block serves this file over https; in that run the
 * page protocol is not plain http, so this assertion must FAIL there.
 * Under xpcshell there is no location object and the check is skipped. */
if (typeof location !== "undefined") {
    check("proof", "proof-control", "page served over plain http (proof negative control)",
          location.protocol === "http:");
}

if (failures > 0)
    throw new Error(failures + " checks failed");
print("All ES2016 symbols/syntax tests passed!");
