/* Regression test: indexing, assigning, deleting, and `in`-checking with null key. */
var passed = 0;
var failed = 0;

function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
    passed++;
  } else {
    print("FAIL [" + id + "]: " + msg);
    failed++;
  }
}

var obj = { "null": 42 };
check("get-null-key", obj[null] === 42, "obj[null] === 42");

obj[null] = 99;
check("set-null-key", obj["null"] === 99 && obj[null] === 99, "obj[null] = 99");

check("in-null-key", (null in obj) === true, "null in obj");

delete obj[null];
check("delete-null-key", !(null in obj) && obj[null] === undefined, "delete obj[null]");

var sym = Symbol("k");
obj[sym] = "symval";
obj[null] = "nullval";
check("symbol-and-null-coexist",
      obj[sym] === "symval" && obj[null] === "nullval" && obj["null"] === "nullval",
      "Symbol and null keys coexist without clobbering");

var arr = [];
arr[null] = "x";
check("array-null-key", arr["null"] === "x" && arr.length === 0, "arr[null] sets string property");

if (failed > 0) {
  throw new Error(failed + " assertion(s) failed");
}
