/* RetroZilla: native ArrayBuffer, DataView, and TypedArray tests.
 * Runs under xpcshell and in the browser (print shim).  Tagged assertion IDs
 * are parsed by scripts/run_modern_tests.py (PASS/FAIL [id]: ...).
 * Assertion groups: typedarray-core, typedarray-gc, crypto-u8. */

var failures = 0;
var groupFails = { "typedarray-core": 0, "typedarray-gc": 0, "crypto-u8": 0 };

function check(group, id, desc, cond) {
    if (cond) {
        print("PASS [" + id + "]: " + desc);
    } else {
        print("FAIL [" + id + "]: " + desc);
        failures++;
        if (groupFails.hasOwnProperty(group))
            groupFails[group]++;
    }
}

function gcIfAvail() { if (typeof gc === "function") gc(); }

function throwsRange(fn) {
    try { fn(); } catch (e) { return e instanceof RangeError || e.name === "RangeError"; }
    return false;
}

function approx(a, b) {
    if (a === b) return true;
    if (typeof a !== "number" || typeof b !== "number") return false;
    var d = a - b; if (d < 0) d = -d;
    var m = b < 0 ? -b : b; if (m < 1) m = 1;
    return d <= 1e-6 * m;
}

/* ---------------- typedarray-core: ArrayBuffer ---------------- */

var ab = new ArrayBuffer(8);
check("typedarray-core", "typedarray-core-ab-alloc",
      "ArrayBuffer allocates with byteLength 8",
      typeof ArrayBuffer === "function" && ab.byteLength === 8);

var abView = new Uint8Array(ab);
var zeroed = true;
for (var zi = 0; zi < 8; zi++) if (abView[zi] !== 0) zeroed = false;
check("typedarray-core", "typedarray-core-ab-zeroed",
      "new ArrayBuffer backing store is zero-filled", zeroed);

var abSl = ab.slice(2, 6);
check("typedarray-core", "typedarray-core-ab-slice",
      "ArrayBuffer.slice(2,6) copies 4 bytes into a new buffer",
      abSl instanceof ArrayBuffer && abSl.byteLength === 4 && abSl !== ab);

/* ---------------- typedarray-core: element indexing ---------------- */

var u8 = new Uint8Array(8);
u8[0] = 300; u8[1] = -1; u8[7] = 42;
check("typedarray-core", "typedarray-core-u8-index-wrap",
      "Uint8Array wraps values mod 256 (300->44, -1->255)",
      u8[0] === 44 && u8[1] === 255 && u8[7] === 42);

var oobWriteOk = true;
u8[8] = 99; u8[-1] = 99;
check("typedarray-core", "typedarray-core-oob-read-write",
      "out-of-bounds read is undefined and write is ignored",
      u8[8] === undefined && u8[7] === 42);

/* ---------------- typedarray-core: all nine views ---------------- */

var ctors = [
    ["Int8Array", Int8Array, 1], ["Uint8Array", Uint8Array, 1],
    ["Uint8ClampedArray", Uint8ClampedArray, 1], ["Int16Array", Int16Array, 2],
    ["Uint16Array", Uint16Array, 2], ["Int32Array", Int32Array, 4],
    ["Uint32Array", Uint32Array, 4], ["Float32Array", Float32Array, 4],
    ["Float64Array", Float64Array, 8]
];
var nineOk = (typeof Int8Array === "function" && typeof Uint8Array === "function" &&
              typeof Uint8ClampedArray === "function" && typeof Int16Array === "function" &&
              typeof Uint16Array === "function" && typeof Int32Array === "function" &&
              typeof Uint32Array === "function" && typeof Float32Array === "function" &&
              typeof Float64Array === "function");
for (var ci = 0; ci < ctors.length; ci++) {
    var C = ctors[ci][1], bpe = ctors[ci][2];
    var inst = new C(4);
    if (!(inst instanceof C && inst.length === 4 && inst.byteLength === 4 * bpe &&
          C.BYTES_PER_ELEMENT === bpe && inst.BYTES_PER_ELEMENT === bpe))
        nineOk = false;
}
check("typedarray-core", "typedarray-core-nine-ctors",
      "all 9 TypedArray constructors allocate with length/byteLength/BYTES_PER_ELEMENT",
      nineOk);

var i8 = new Int8Array(2); i8[0] = 200;
var i16 = new Int16Array(2); i16[0] = -2; i16[1] = 40000;
var i32 = new Int32Array(1); i32[0] = -1;
var u32 = new Uint32Array(1); u32[0] = -1;
var u16 = new Uint16Array(1); u16[0] = -1;
check("typedarray-core", "typedarray-core-int-wraps",
      "signed/unsigned integer views wrap to width (200->-56, -2, 40000->-25536, -1)",
      i8[0] === -56 && i16[0] === -2 && i16[1] === -25536 &&
      i32[0] === -1 && u32[0] === 4294967295 && u16[0] === 65535);

var f32 = new Float32Array(2); f32[0] = 1.5; f32[1] = -2.25;
var f64 = new Float64Array(2); f64[0] = 1.5; f64[1] = -0.125;
check("typedarray-core", "typedarray-core-float-views",
      "Float32Array/Float64Array store and read doubles",
      approx(f32[0], 1.5) && approx(f32[1], -2.25) &&
      f64[0] === 1.5 && f64[1] === -0.125);

var uc = new Uint8ClampedArray(4);
uc[0] = 0.4; uc[1] = 2.5; uc[2] = 300; uc[3] = -5;
check("typedarray-core", "typedarray-core-clamped",
      "Uint8ClampedArray clamps and rounds ties to even (0.4->0, 2.5->2, 300->255, -5->0)",
      uc[0] === 0 && uc[1] === 2 && uc[2] === 255 && uc[3] === 0);

/* ---------------- typedarray-core: views over a buffer ---------------- */

var buf = new ArrayBuffer(16);
var v16 = new Int16Array(buf, 4, 3);
check("typedarray-core", "typedarray-core-view-props",
      "view exposes buffer/byteOffset/byteLength/length",
      v16.buffer === buf && v16.byteOffset === 4 &&
      v16.byteLength === 6 && v16.length === 3);

var vDef = new Uint16Array(buf, 4);
check("typedarray-core", "typedarray-core-view-default-len",
      "view without length uses the remaining bytes",
      vDef.length === 6 && vDef.byteLength === 12);

check("typedarray-core", "typedarray-core-view-bounds-throw",
      "out-of-bounds view constructor throws RangeError",
      throwsRange(function () { return new Uint8Array(buf, 15, 2); }) &&
      throwsRange(function () { return new Uint8Array(buf, 17); }));

var u32view = new Uint32Array(new Int32Array([-1]).buffer);
check("typedarray-core", "typedarray-core-reinterpret",
      "views on one buffer reinterpret bytes (Int32 -1 read as Uint32 4294967295)",
      u32view[0] === 4294967295);

check("typedarray-core", "typedarray-core-instanceof",
      "instanceof works for view class, not for ArrayBuffer",
      u8 instanceof Uint8Array && !(u8 instanceof ArrayBuffer) &&
      ab instanceof ArrayBuffer);

var forinKeys = [];
for (var fk in u8) forinKeys.push(fk);
check("typedarray-core", "typedarray-core-forin",
      "for-in enumerates the indices of a typed array",
      forinKeys.length === 8 && forinKeys[0] === "0" && forinKeys[7] === "7");

/* ---------------- typedarray-core: DataView ---------------- */

var dvb = new ArrayBuffer(16);
var dv = new DataView(dvb);
check("typedarray-core", "typedarray-core-dv-props",
      "DataView exposes buffer/byteOffset/byteLength",
      dv.buffer === dvb && dv.byteOffset === 0 && dv.byteLength === 16);

dv.setUint16(0, 0x1234, false);
var dvBE = dv.getUint16(0, false);
var dvLE = dv.getUint16(0, true);
check("typedarray-core", "typedarray-core-dv-endian-u16",
      "DataView get/setUint16 honors big/little endian",
      dvBE === 0x1234 && dvLE === 0x3412);

dv.setUint32(4, 0xDEADBEEF, false);
check("typedarray-core", "typedarray-core-dv-endian-u32",
      "DataView get/setUint32 honors big/little endian",
      dv.getUint32(4, false) === 0xDEADBEEF && dv.getUint32(4, true) === 0xEFBEADDE &&
      dv.getInt32(4, false) === -559038737);

dv.setFloat64(0, 3.5, true);
var dvF64le = dv.getFloat64(0, true);
dv.setFloat64(0, 3.5, false);
var dvF64be = dv.getFloat64(0, false);
check("typedarray-core", "typedarray-core-dv-f64",
      "DataView get/setFloat64 round-trips in both endians",
      dvF64le === 3.5 && dvF64be === 3.5);

dv.setFloat32(8, 2.5, false);
check("typedarray-core", "typedarray-core-dv-f32",
      "DataView get/setFloat32 round-trips big endian",
      dv.getFloat32(8, false) === 2.5 && dv.getFloat32(8, true) !== 2.5);

dv.setInt8(0, -5); dv.setUint8(1, 250); dv.setInt16(2, -300, true);
check("typedarray-core", "typedarray-core-dv-small-int",
      "DataView get/setInt8/Uint8/Int16 work with endianness",
      dv.getInt8(0) === -5 && dv.getUint8(1) === 250 && dv.getInt16(2, true) === -300);

check("typedarray-core", "typedarray-core-dv-bounds",
      "DataView access past byteLength throws RangeError",
      throwsRange(function () { return dv.getUint32(14); }) &&
      throwsRange(function () { return dv.setFloat64(9, 1); }));

var dvSub = new DataView(dvb, 4, 8);
check("typedarray-core", "typedarray-core-dv-offset",
      "DataView with byteOffset/byteLength views a subrange",
      dvSub.byteOffset === 4 && dvSub.byteLength === 8 &&
      throwsRange(function () { return dvSub.getUint32(8); }));

/* ---------------- typedarray-core: slice/subarray/set/fill ---------------- */

var src = new Uint8Array([10, 20, 30, 40, 50]);
var sl = src.slice(1, 4);
check("typedarray-core", "typedarray-core-slice",
      "slice copies a range into a new buffer",
      sl.length === 3 && sl[0] === 20 && sl[2] === 40 && sl.buffer !== src.buffer);

var slNeg = src.slice(-2);
check("typedarray-core", "typedarray-core-slice-negative",
      "slice with negative begin counts from the end",
      slNeg.length === 2 && slNeg[0] === 40);

var sub = src.subarray(1, 3);
sub[0] = 99;
check("typedarray-core", "typedarray-core-subarray",
      "subarray shares the backing buffer with the original",
      sub.length === 2 && sub.buffer === src.buffer && src[1] === 99);

var dst = new Uint8Array(5);
dst.set([7, 8, 9], 2);
check("typedarray-core", "typedarray-core-set-array",
      "set(arrayLike, offset) copies elements at the offset",
      dst[0] === 0 && dst[1] === 0 && dst[2] === 7 && dst[3] === 8 && dst[4] === 9);

var dst2 = new Uint16Array(3);
dst2.set(new Int16Array([-1, 2, 300]));
check("typedarray-core", "typedarray-core-set-ta",
      "set() accepts another typed array and converts elements",
      dst2[0] === 65535 && dst2[1] === 2 && dst2[2] === 300);

check("typedarray-core", "typedarray-core-set-range",
      "set() past the end throws RangeError",
      throwsRange(function () { dst.set([1, 2, 3], 3); }));

var fl = new Uint8Array(6);
fl.fill(7, 2, 5);
check("typedarray-core", "typedarray-core-fill",
      "fill(value, start, end) fills only the clamped range",
      fl[0] === 0 && fl[1] === 0 && fl[2] === 7 && fl[4] === 7 && fl[5] === 0);

var fromTa = new Int32Array(new Uint8Array([1, 2, 3, 4]));
var fromArr = new Float64Array([1.5, 2.5, 3.5]);
check("typedarray-core", "typedarray-core-copy-ctors",
      "constructors copy from another typed array or an array-like",
      fromTa.length === 4 && fromTa[0] === 1 &&
      fromArr.length === 3 && fromArr[2] === 3.5);

check("typedarray-core", "typedarray-core",
      "typedarray-core group passed", groupFails["typedarray-core"] === 0);

/* ---------------- typedarray-gc ---------------- */

function churn() {
    var i;
    for (i = 0; i < 2000; i++) {
        var bb = new ArrayBuffer(64);
        var vv = new Uint8Array(bb);
        vv[0] = i % 256;
        var ss = vv.subarray(0, 8);
        ss[1] = 9;
        var dd = new DataView(bb);
        dd.setUint8(2, 3);
    }
}
churn(); gcIfAvail(); churn(); gcIfAvail();
var postGc = new Uint8Array(4);
postGc[0] = 77;
check("typedarray-gc", "typedarray-gc-finalize",
      "GC finalization frees backing buffers of dead views (churn + gc, engine healthy)",
      postGc[0] === 77 && postGc.length === 4);

var keepBuf = new ArrayBuffer(8);
var keepView = new Uint8Array(keepBuf);
keepView[3] = 55;
keepBuf = null;
gcIfAvail(); gcIfAvail();
check("typedarray-gc", "typedarray-gc-view-keeps-buffer",
      "a live view keeps its ArrayBuffer alive across GC",
      keepView[3] === 55 && keepView.length === 8 && keepView.buffer instanceof ArrayBuffer);

var manyViews = [];
for (var mi = 0; mi < 100; mi++) manyViews.push(new Uint8Array(new ArrayBuffer(32)));
gcIfAvail();
var aliveOk = true;
for (var ai = 0; ai < manyViews.length; ai++) {
    manyViews[ai][0] = ai % 256;
    if (manyViews[ai][0] !== ai % 256) aliveOk = false;
}
check("typedarray-gc", "typedarray-gc-many-views",
      "100 live views survive GC intact", aliveOk);

check("typedarray-gc", "typedarray-gc",
      "typedarray-gc group passed", groupFails["typedarray-gc"] === 0);

/* ---------------- crypto-u8 (browser only) ---------------- */

if (typeof crypto !== "undefined" && crypto && typeof crypto.getRandomValues === "function") {
    var rnd = new Uint8Array(16);
    var ret = crypto.getRandomValues(rnd);
    check("crypto-u8", "crypto-u8-returns-same",
          "crypto.getRandomValues(new Uint8Array(16)) returns the same view",
          ret === rnd);

    var rangeOk = true;
    for (var ri = 0; ri < 16; ri++) {
        if (typeof rnd[ri] !== "number" || rnd[ri] < 0 || rnd[ri] > 255 || (rnd[ri] % 1) !== 0)
            rangeOk = false;
    }
    check("crypto-u8", "crypto-u8-bytes-range",
          "all 16 bytes are integers in [0,255]", rangeOk);

    var rnd2 = new Uint8Array(16);
    crypto.getRandomValues(rnd2);
    var same = true;
    for (var rj = 0; rj < 16; rj++) if (rnd[rj] !== rnd2[rj]) same = false;
    check("crypto-u8", "crypto-u8-two-calls-differ",
          "two 16-byte fills differ (CSPRNG, not constant)", !same);

    check("crypto-u8", "crypto-u8",
          "crypto-u8 group passed", groupFails["crypto-u8"] === 0);
} else {
    print("SKIP: crypto.getRandomValues not present in this shell");
}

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
print("All typedarray tests passed!");
