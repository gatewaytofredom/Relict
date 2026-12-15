/* RetroZilla: JSON.stringify edge cases for non-finite numbers and circular
 * references. Runs under xpcshell and in the browser (print shim).
 * Tagged assertion IDs are parsed by scripts/run_modern_tests.py. */

var failures = 0;

function check(id, desc, cond) {
    if (cond) {
        print("PASS [" + id + "]: " + desc);
    } else {
        print("FAIL [" + id + "]: " + desc);
        failures++;
    }
}

function throwsTypeError(fn) {
    try {
        fn();
        return false;
    } catch (e) {
        return (e instanceof TypeError) && e.name === "TypeError";
    }
}

/* 1. Non-finite numbers and -0 in arrays, objects, and top-level */
var arrRes = JSON.stringify([-0, NaN, Infinity, -Infinity]);
check("json-nonfinite-null",
      "JSON.stringify([-0, NaN, Infinity, -Infinity]) returns [0,null,null,null]",
      arrRes === "[0,null,null,null]");

check("json-nonfinite-top-level",
      "JSON.stringify top-level NaN, Infinity, -Infinity return null and -0 returns 0",
      JSON.stringify(NaN) === "null" &&
      JSON.stringify(Infinity) === "null" &&
      JSON.stringify(-Infinity) === "null" &&
      JSON.stringify(-0) === "0");

var objRes = JSON.stringify({ a: NaN, b: Infinity, c: -Infinity, d: -0 });
check("json-nonfinite-object-props",
      "JSON.stringify object properties with non-finite numbers serialize as null",
      objRes === '{"a":null,"b":null,"c":null,"d":0}');

/* 2. Circular references throw TypeError */
var circObj = {};
circObj.self = circObj;
var circArr = [];
circArr.push(circArr);

check("json-circular-typeerror",
      "JSON.stringify throws TypeError on circular object and circular array",
      throwsTypeError(function() { JSON.stringify(circObj); }) &&
      throwsTypeError(function() { JSON.stringify(circArr); }));

var indirectA = {};
var indirectB = { a: indirectA };
indirectA.b = indirectB;
check("json-circular-indirect-typeerror",
      "JSON.stringify throws TypeError on indirect circular reference",
      throwsTypeError(function() { JSON.stringify(indirectA); }));

/* 3. Shared non-circular references are allowed */
var shared = { x: 1 };
var sharedRes = JSON.stringify({ a: shared, b: shared });
check("json-shared-noncircular",
      "JSON.stringify allows shared non-circular references",
      sharedRes === '{"a":{"x":1},"b":{"x":1}}');

if (failures > 0)
    throw new Error("rz-js-json-edge-cases failed: " + failures + " assertion(s)");
