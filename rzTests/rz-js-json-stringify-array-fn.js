/* RetroZilla: JSON.stringify handling of functions, Symbols, and undefined
 * in arrays, objects, and at root.
 * Runs under xpcshell and in the browser (print shim). */

var failures = 0;

function check(id, desc, got, want) {
    if (got === want) {
        print("PASS [" + id + "]: " + desc);
    } else {
        print("FAIL [" + id + "]: " + desc + " (got " + got + ", want " + want + ")");
        failures++;
    }
}

check("array-fn-null",
      "array function element serializes as null",
      JSON.stringify([1, function() {}, 2]),
      "[1,null,2]");

check("array-named-fn-null",
      "array named function and undefined serialize as null",
      JSON.stringify([function f() { return 1; }, "ok", undefined]),
      '[null,"ok",null]');

check("array-nested-fn-null",
      "nested array function serializes as null and object function is omitted",
      JSON.stringify([[function() {}], {a: function() {}, b: 3}]),
      '[[null],{"b":3}]');

check("array-symbol-null",
      "array Symbol element serializes as null",
      JSON.stringify([1, Symbol("k"), 2]),
      "[1,null,2]");

check("root-fn-undefined",
      "top-level function serializes to undefined",
      JSON.stringify(function() {}),
      undefined);

check("root-symbol-undefined",
      "top-level Symbol serializes to undefined",
      JSON.stringify(Symbol("root")),
      undefined);

check("root-undefined",
      "top-level undefined serializes to undefined",
      JSON.stringify(undefined),
      undefined);

check("object-fn-symbol-omitted",
      "object omits function, Symbol, and undefined members while keeping null",
      JSON.stringify({a: 1, f: function() {}, s: Symbol("v"), u: undefined, n: null}),
      '{"a":1,"n":null}');

check("array-tojson-undefined-null",
      "array element whose toJSON returns undefined serializes as null",
      JSON.stringify([1, {toJSON: function() { return undefined; }}, 2]),
      "[1,null,2]");

if (failures > 0)
    throw new Error(failures + " checks failed");
print("All JSON.stringify array/function tests passed!");
