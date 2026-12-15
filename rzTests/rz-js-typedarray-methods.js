/* RetroZilla: ArrayBuffer.isView and TypedArray static/prototype methods.
 * Runs under xpcshell and in the browser. */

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
        return (e instanceof TypeError) || (e && e.name === "TypeError");
    }
}

function toArr(ta) {
    return Array.prototype.slice.call(ta);
}

/* ---------------- ArrayBuffer.isView ---------------- */

var ab = new ArrayBuffer(16);
var dv = new DataView(ab);
var viewCtors = [
    Int8Array, Uint8Array, Uint8ClampedArray,
    Int16Array, Uint16Array,
    Int32Array, Uint32Array,
    Float32Array, Float64Array
];

var allViewsTrue = (typeof ArrayBuffer.isView === "function") &&
                   (ArrayBuffer.isView.length === 1) &&
                   (ArrayBuffer.isView(dv) === true);
for (var i = 0; i < viewCtors.length; i++) {
    var inst = new viewCtors[i](ab);
    if (ArrayBuffer.isView(inst) !== true)
        allViewsTrue = false;
    if (ArrayBuffer.isView(inst.subarray(0, 1)) !== true)
        allViewsTrue = false;
}
check("arraybuffer-isview",
      "ArrayBuffer.isView returns true for all 9 TypedArrays, subarray, and DataView",
      allViewsTrue);

var nonViewsFalse =
    ArrayBuffer.isView(ab) === false &&
    ArrayBuffer.isView({}) === false &&
    ArrayBuffer.isView([]) === false &&
    ArrayBuffer.isView(null) === false &&
    ArrayBuffer.isView(undefined) === false &&
    ArrayBuffer.isView(0) === false &&
    ArrayBuffer.isView("abc") === false &&
    ArrayBuffer.isView(true) === false &&
    ArrayBuffer.isView(function () {}) === false &&
    ArrayBuffer.isView() === false;
check("arraybuffer-isview",
      "ArrayBuffer.isView returns false for ArrayBuffer, plain objects, arrays, and primitives",
      nonViewsFalse);

/* ---------------- TypedArray.from & TypedArray.of ---------------- */

var ctxObj = { mult: 3 };
var fromArr = Uint16Array.from([1, 2, 3], function (x, idx) {
    return x * this.mult + idx;
}, ctxObj);
check("typedarray-proto-methods",
      "TypedArray.from converts array with mapfn and thisArg",
      (fromArr instanceof Uint16Array) && toArr(fromArr).join(",") === "3,7,11");

var fromSet = Int32Array.from(new Set([10, 20, 30]));
check("typedarray-proto-methods",
      "TypedArray.from consumes Set iterable",
      (fromSet instanceof Int32Array) && toArr(fromSet).join(",") === "10,20,30");

var fromStr = Uint8Array.from("123");
check("typedarray-proto-methods",
      "TypedArray.from consumes String iterable",
      (fromStr instanceof Uint8Array) && toArr(fromStr).join(",") === "1,2,3");

var fromLike = Int8Array.from({ length: 3, 0: -5, 1: 0, 2: 127 });
check("typedarray-proto-methods",
      "TypedArray.from consumes array-like object",
      (fromLike instanceof Int8Array) && toArr(fromLike).join(",") === "-5,0,127");

var fromTa = Uint8Array.from(new Int16Array([1, 2, 300]));
check("typedarray-proto-methods",
      "TypedArray.from converts another TypedArray",
      (fromTa instanceof Uint8Array) && toArr(fromTa).join(",") === "1,2,44");

check("typedarray-proto-methods",
      "TypedArray.from throws TypeError on null/undefined or non-callable mapfn",
      throwsTypeError(function () { Uint8Array.from(null); }) &&
      throwsTypeError(function () { Uint8Array.from([1], 42); }));

var ofF32 = Float32Array.of(1.5, 2.5);
var ofU8 = Uint8Array.of(256, -1, 42);
var ofEmpty = Int16Array.of();
check("typedarray-proto-methods",
      "TypedArray.of creates instances from arguments",
      (ofF32 instanceof Float32Array) && toArr(ofF32).join(",") === "1.5,2.5" &&
      (ofU8 instanceof Uint8Array) && toArr(ofU8).join(",") === "0,255,42" &&
      (ofEmpty instanceof Int16Array) && ofEmpty.length === 0);

/* ---------------- TypedArray.prototype.map & .filter ---------------- */

var base = new Int16Array([10, 2, 30, 4]);
var mapped = base.map(function (v, idx, ta) {
    return v + idx + (ta === base ? 1 : 0);
});
check("typedarray-proto-methods",
      "TypedArray.prototype.map returns new TypedArray of same class",
      (mapped instanceof Int16Array) && mapped !== base &&
      toArr(mapped).join(",") === "11,4,33,8");

var filtered = base.filter(function (v, idx, ta) {
    return v > 5 && ta === base && idx >= 0;
});
check("typedarray-proto-methods",
      "TypedArray.prototype.filter returns new TypedArray of same class",
      (filtered instanceof Int16Array) && filtered !== base &&
      toArr(filtered).join(",") === "10,30");

check("typedarray-proto-methods",
      "TypedArray.prototype.map/filter throw TypeError on non-callable callback",
      throwsTypeError(function () { base.map(123); }) &&
      throwsTypeError(function () { base.filter(null); }));

/* ---------------- TypedArray.prototype.sort ---------------- */

var sInt = new Int32Array([10, 2, -5, 100, 1]);
var sRet = sInt.sort();
check("typedarray-proto-methods",
      "TypedArray.prototype.sort sorts numerically by default and returns this",
      sRet === sInt && toArr(sInt).join(",") === "-5,1,2,10,100");

var sFloat = new Float64Array([NaN, 1, 0, -0, -2, Infinity, -Infinity]);
sFloat.sort();
check("typedarray-proto-methods",
      "TypedArray.prototype.sort orders -Infinity < -2 < -0 < +0 < 1 < Infinity < NaN",
      sFloat[0] === -Infinity && sFloat[1] === -2 &&
      sFloat[2] === 0 && (1 / sFloat[2]) === -Infinity &&
      sFloat[3] === 0 && (1 / sFloat[3]) === Infinity &&
      sFloat[4] === 1 && sFloat[5] === Infinity && isNaN(sFloat[6]));

sInt.sort(function (a, b) { return b - a; });
check("typedarray-proto-methods",
      "TypedArray.prototype.sort honors custom comparefn",
      toArr(sInt).join(",") === "100,10,2,1,-5");

check("typedarray-proto-methods",
      "TypedArray.prototype.sort throws TypeError on non-callable comparefn",
      throwsTypeError(function () { sInt.sort(42); }));

/* ---------------- TypedArray.prototype.slice ---------------- */

var slSrc = new Int16Array([10, 20, 30, 40]);
var sl1 = slSrc.slice(1, 3);
var sl2 = slSrc.slice(-2);
var slNaN = slSrc.slice(0, NaN);
check("typedarray-proto-methods",
      "TypedArray.prototype.slice copies range into new TypedArray",
      (sl1 instanceof Int16Array) && sl1.buffer !== slSrc.buffer &&
      toArr(sl1).join(",") === "20,30" &&
      toArr(sl2).join(",") === "30,40" &&
      slNaN.length === 0);

/* ---------------- TypedArray.prototype.fill & .copyWithin ---------------- */

var cw = new Uint8Array([1, 2, 3, 4, 5]);
var cwRet = cw.copyWithin(0, 3);
check("typedarray-proto-methods",
      "TypedArray.prototype.copyWithin copies range and returns this",
      cwRet === cw && toArr(cw).join(",") === "4,5,3,4,5");

var cwOverlap = new Uint8Array([1, 2, 3, 4, 5]);
cwOverlap.copyWithin(1, 0, 3);
check("typedarray-proto-methods",
      "TypedArray.prototype.copyWithin handles overlapping forward copy",
      toArr(cwOverlap).join(",") === "1,1,2,3,5");

var flRet = cw.fill(9, 2, 4);
check("typedarray-proto-methods",
      "TypedArray.prototype.fill fills range and returns this",
      flRet === cw && toArr(cw).join(",") === "4,5,9,9,5");

var flEmpty = new Uint8Array([1, 2, 3]);
flEmpty.fill();
check("typedarray-proto-methods",
      "TypedArray.prototype.fill() with no args fills with 0 for integer view",
      toArr(flEmpty).join(",") === "0,0,0");

if (failures > 0)
    throw new Error(failures + " checks failed");
print("All typedarray-methods tests passed!");
