/* Test JSON.stringify replacer (function/array) and space indentation.
   Runs in xpcshell AND the browser: standard JS + print() only. */

function check(cond, id, msg) {
    if (!cond) {
        print("FAIL [" + id + "]: " + msg);
        throw new Error("Assertion failed [" + id + "]: " + msg);
    }
    print("PASS [" + id + "]: " + msg);
}

function eq(got, want, id, msg) {
    check(got === want, id, msg + " (got " + JSON.stringify(got) + ", want " + JSON.stringify(want) + ")");
}

/* --- 1. Function replacer --- */
eq(
    JSON.stringify({ a: 1, b: 2, c: 3 }, function (k, v) {
        if (k === "b") return undefined;
        return typeof v === "number" ? v + 1 : v;
    }),
    '{"a":2,"c":4}',
    "json-replacer-fn",
    "transform and omit object properties"
);

eq(
    JSON.stringify([1, 2, 3], function (k, v) {
        if (k === "1") return undefined;
        return typeof v === "number" ? v * 10 : v;
    }),
    "[10,null,30]",
    "json-replacer-fn",
    "array element omitted becomes null"
);

(function () {
    var log = [];
    var rootObj = { x: { y: 1 }, arr: [10] };
    var res = JSON.stringify(rootObj, function (k, v) {
        log.push(k + ":" + (this === rootObj ? "root" : (this === rootObj.x ? "x" : (this === rootObj.arr ? "arr" : "wrapper"))));
        return v;
    });
    eq(res, '{"x":{"y":1},"arr":[10]}', "json-replacer-fn", "nested traversal output");
    eq(log.join(","), ":wrapper,x:root,y:x,arr:root,0:arr", "json-replacer-fn", "replacer receives key and holder as this");
})();

eq(
    JSON.stringify(undefined, function (k, v) {
        return k === "" && v === undefined ? "replaced" : v;
    }),
    '"replaced"',
    "json-replacer-fn",
    "root undefined replaced by function replacer"
);

eq(
    JSON.stringify({ a: 1 }, function (k, v) {
        if (k === "") return undefined;
        return v;
    }),
    undefined,
    "json-replacer-fn",
    "root returning undefined returns undefined"
);

eq(
    JSON.stringify({ a: 1, b: function () {} }, function (k, v) {
        if (k === "a") return function () {};
        if (k === "b") return 42;
        return v;
    }),
    '{"b":42}',
    "json-replacer-fn",
    "replacer returning function omits property, replacing function serializes"
);

(function () {
    var seenKey = null;
    var obj = {
        item: {
            toJSON: function (k) {
                seenKey = k;
                return "from-toJSON";
            }
        }
    };
    var res = JSON.stringify(obj, function (k, v) {
        if (k === "item") return v + "+replacer";
        return v;
    });
    eq(seenKey, "item", "json-replacer-fn", "toJSON receives property key");
    eq(res, '{"item":"from-toJSON+replacer"}', "json-replacer-fn", "toJSON runs before replacer");
})();

eq(
    JSON.stringify({ a: 1 }, { not: "a-replacer" }),
    '{"a":1}',
    "json-replacer-fn",
    "non-function non-array replacer object is ignored"
);

/* --- 2. Array replacer --- */
eq(
    JSON.stringify({ a: 1, b: 2, c: 3 }, ["c", "a", "c"]),
    '{"c":3,"a":1}',
    "json-replacer-array",
    "filters and orders keys, deduplicates"
);

eq(
    JSON.stringify({ a: 1, b: 2 }, []),
    "{}",
    "json-replacer-array",
    "empty array replacer produces empty object"
);

eq(
    JSON.stringify({ "1": "one", "2": "two", "3": "three", a: "A" }, [2, new String("a"), new Number(1), true, null, {}]),
    '{"2":"two","a":"A","1":"one"}',
    "json-replacer-array",
    "numeric and wrapper keys converted, other types ignored"
);

eq(
    JSON.stringify({ a: { a: 10, b: 20 }, b: 2, arr: [1, 2] }, ["a", "arr"]),
    '{"a":{"a":10},"arr":[1,2]}',
    "json-replacer-array",
    "applies to nested objects but not arrays"
);

/* --- 3. Space indentation --- */
eq(
    JSON.stringify({ a: 1 }, null, 2),
    '{\n  "a": 1\n}',
    "json-space-indent",
    "numeric space 2"
);

eq(
    JSON.stringify({ a: 1 }, null, 15),
    '{\n          "a": 1\n}',
    "json-space-indent",
    "numeric space clamped at 10"
);

eq(
    JSON.stringify({ a: 1 }, null, 2.9),
    '{\n  "a": 1\n}',
    "json-space-indent",
    "numeric space truncated to integer"
);

eq(
    JSON.stringify({ a: 1 }, null, -5),
    '{"a":1}',
    "json-space-indent",
    "negative numeric space produces compact output"
);

eq(
    JSON.stringify({ a: 1 }, null, NaN),
    '{"a":1}',
    "json-space-indent",
    "NaN space produces compact output"
);

eq(
    JSON.stringify({ a: 1 }, null, "-->"),
    '{\n-->"a": 1\n}',
    "json-space-indent",
    "string space"
);

eq(
    JSON.stringify({ a: 1 }, null, "1234567890abcdef"),
    '{\n1234567890"a": 1\n}',
    "json-space-indent",
    "string space clamped at 10 chars"
);

eq(
    JSON.stringify({ a: 1 }, null, ""),
    '{"a":1}',
    "json-space-indent",
    "empty string space produces compact output"
);

eq(
    JSON.stringify({ a: 1 }, null, new Number(3)),
    '{\n   "a": 1\n}',
    "json-space-indent",
    "Number object space"
);

eq(
    JSON.stringify({ a: 1 }, null, new String("..")),
    '{\n.."a": 1\n}',
    "json-space-indent",
    "String object space"
);

eq(
    JSON.stringify({ emptyObj: {}, emptyArr: [], nested: [1, { k: true }] }, null, 2),
    '{\n  "emptyObj": {},\n  "emptyArr": [],\n  "nested": [\n    1,\n    {\n      "k": true\n    }\n  ]\n}',
    "json-space-indent",
    "nested objects/arrays and empty containers"
);

eq(
    JSON.stringify({ a: 1, skip: undefined, b: 2 }, function (k, v) {
        return k === "skip" ? undefined : v;
    }, 2),
    '{\n  "a": 1,\n  "b": 2\n}',
    "json-space-indent",
    "omitted properties do not leave stray commas or newlines"
);
