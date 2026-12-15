/* RetroZilla: Function.prototype.bind, Date toISOString/toJSON, ES6 Number/Math test.
 * Runs under xpcshell and in the browser (print shim).  Tagged assertion IDs
 * are parsed by scripts/run_modern_tests.py (PASS/FAIL [id]: ...).
 */

var failures = 0;
var groupFails = { "fn-bind": 0, "date-iso": 0, "number-math": 0 };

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

function approx(a, b, tol) {
    if (a === b)
        return true;
    if (typeof a !== "number" || typeof b !== "number")
        return false;
    var d = a - b;
    if (d < 0)
        d = -d;
    var m = b < 0 ? -b : b;
    if (m < 1)
        m = 1;
    return d <= tol * m;
}

function isNaNVal(x) { return typeof x === "number" && x !== x; }

/* ---------------- Function.prototype.bind ---------------- */

var bindObj = { x: 42 };
function bindTarget(a, b) { return this.x + a + b; }
var boundFn = bindTarget.bind(bindObj, 1);
check("fn-bind", "fn-bind-this-args", "bound this and partial args applied",
      boundFn(2) === 45);
check("fn-bind", "fn-bind-call-args", "call-time args appended after bound args",
      bindTarget.bind(bindObj, 1)(2) === 45 && boundFn(2) === 45);

var seenThis = null, seenArgs = null;
function probe() { seenThis = this; seenArgs = arguments; return arguments.length; }
var boundProbe = probe.bind(bindObj);
check("fn-bind", "fn-bind-this-only", "bind without partial args keeps this",
      boundProbe(7, 8) === 2 && seenThis === bindObj &&
      seenArgs.length === 2 && seenArgs[0] === 7 && seenArgs[1] === 8);

check("fn-bind", "fn-bind-length", "bound function length = target.length - boundArgs",
      bindTarget.bind(bindObj, 1).length === 1 &&
      bindTarget.bind(bindObj, 1, 2, 3).length === 0 &&
      bindTarget.bind(bindObj).length === 2);

function Ctor(v) { this.v = v; }
var BoundCtor = Ctor.bind(null, 7);
var inst = new BoundCtor();
check("fn-bind", "fn-bind-new", "new on bound function constructs target with bound args",
      inst instanceof Ctor && inst.v === 7);
check("fn-bind", "fn-bind-new-extra", "new passes call-time args after bound args",
      new (Ctor.bind(null, 7))().v === 7);

function RetObj() { return { custom: 1 }; }
check("fn-bind", "fn-bind-new-object", "new bound returns target's object result",
      new (RetObj.bind(null))().custom === 1);

var bindThrew = false;
try { Function.prototype.bind.call(5, null); } catch (e) {
    bindThrew = e instanceof TypeError;
}
check("fn-bind", "fn-bind-nonfun", "bind on non-function throws TypeError", bindThrew);

check("fn-bind", "fn-bind", "Function.prototype.bind group passed", groupFails["fn-bind"] === 0);

/* ---------------- Date toISOString / toJSON ---------------- */

var d = new Date(Date.UTC(2026, 11, 10, 12, 34, 56, 789));
check("date-iso", "date-iso-basic", "toISOString formats UTC ISO-8601",
      d.toISOString() === "2026-12-10T12:34:56.789Z");
check("date-iso", "date-iso-tojson", "toJSON returns the ISO string",
      d.toJSON() === "2026-12-10T12:34:56.789Z");
check("date-iso", "date-iso-json", "JSON.stringify(date) uses toJSON",
      JSON.stringify(d) === '"2026-12-10T12:34:56.789Z"');
check("date-iso", "date-iso-json-prop", "JSON.stringify object with date property",
      JSON.stringify({ t: d }) === '{"t":"2026-12-10T12:34:56.789Z"}');

var dPad = new Date(Date.UTC(123, 0, 2, 3, 4, 5, 6));
check("date-iso", "date-iso-pad", "year/month/day/hour zero padded",
      dPad.toISOString() === "0123-01-02T03:04:05.006Z");

var dBig = new Date(0);
dBig.setUTCFullYear(12345, 0, 1);
check("date-iso", "date-iso-exp-year", "expanded positive year uses sign + 6 digits",
      dBig.toISOString() === "+012345-01-01T00:00:00.000Z");
var dNeg = new Date(0);
dNeg.setUTCFullYear(-5, 0, 1);
check("date-iso", "date-iso-neg-year", "expanded negative year uses - + 6 digits",
      dNeg.toISOString() === "-000005-01-01T00:00:00.000Z");

var dEpoch = new Date(0);
check("date-iso", "date-iso-epoch", "epoch formats as 1970-01-01T00:00:00.000Z",
      dEpoch.toISOString() === "1970-01-01T00:00:00.000Z");

var badDate = new Date(NaN);
var isoThrew = false;
try { badDate.toISOString(); } catch (e) {
    isoThrew = e instanceof RangeError;
}
check("date-iso", "date-iso-invalid", "toISOString on invalid date throws RangeError", isoThrew);
check("date-iso", "date-iso-json-null", "JSON.stringify(invalid date) is null",
      JSON.stringify(badDate) === "null");
check("date-iso", "date-iso-tojson-null", "toJSON on invalid date returns null",
      badDate.toJSON() === null);

check("date-iso", "date-iso", "Date toISOString/toJSON group passed", groupFails["date-iso"] === 0);

/* ---------------- ES6 Number statics/constants ---------------- */

check("number-math", "number-isnan-nan", "Number.isNaN(NaN) is true", Number.isNaN(NaN) === true);
check("number-math", "number-isnan-nocoerce", "Number.isNaN does not coerce",
      Number.isNaN("x") === false && Number.isNaN(undefined) === false &&
      Number.isNaN() === false && Number.isNaN({}) === false);
check("number-math", "number-isfinite", "Number.isFinite true for finite numbers",
      Number.isFinite(0) === true && Number.isFinite(-3.5) === true);
check("number-math", "number-isfinite-inf", "Number.isFinite false for Infinity/NaN",
      Number.isFinite(Infinity) === false && Number.isFinite(-Infinity) === false &&
      Number.isFinite(NaN) === false);
check("number-math", "number-isfinite-nocoerce", "Number.isFinite does not coerce",
      Number.isFinite("1") === false && Number.isFinite() === false);
check("number-math", "number-isinteger", "Number.isInteger",
      Number.isInteger(5) === true && Number.isInteger(-0) === true &&
      Number.isInteger(5.5) === false && Number.isInteger(Infinity) === false &&
      Number.isInteger(NaN) === false && Number.isInteger("5") === false);
check("number-math", "number-issafeinteger", "Number.isSafeInteger",
      Number.isSafeInteger(9007199254740991) === true &&
      Number.isSafeInteger(-9007199254740991) === true &&
      Number.isSafeInteger(9007199254740992) === false &&
      Number.isSafeInteger(NaN) === false && Number.isSafeInteger(1.5) === false &&
      Number.isSafeInteger("7") === false);
check("number-math", "number-maxsafe", "Number.MAX_SAFE_INTEGER === 2^53-1",
      Number.MAX_SAFE_INTEGER === 9007199254740991);
check("number-math", "number-epsilon", "Number.EPSILON === 2^-52",
      Number.EPSILON === 2.220446049250313e-16 &&
      1 + Number.EPSILON !== 1 && 1 + Number.EPSILON / 2 === 1);

/* ---------------- ES6 Math methods ---------------- */

check("number-math", "math-trunc", "Math.trunc",
      Math.trunc(4.7) === 4 && Math.trunc(-4.7) === -4 &&
      Math.trunc(0.5) === 0 && Math.trunc(Infinity) === Infinity &&
      Math.trunc(-Infinity) === -Infinity && isNaNVal(Math.trunc(NaN)) &&
      1 / Math.trunc(-0) === -Infinity);
check("number-math", "math-sign", "Math.sign",
      Math.sign(-3) === -1 && Math.sign(3) === 1 && Math.sign(0) === 0 &&
      1 / Math.sign(-0) === -Infinity && Math.sign(-Infinity) === -1 &&
      Math.sign(Infinity) === 1 && isNaNVal(Math.sign(NaN)));
check("number-math", "math-imul", "Math.imul wraps to int32",
      Math.imul(3, 4) === 12 && Math.imul(-1, 1) === -1 &&
      Math.imul(0x10000, 0x10000) === 0 && Math.imul(0xFFFFFFFF, 2) === -2 &&
      Math.imul(2147483647, 2) === -2);
check("number-math", "math-clz32", "Math.clz32",
      Math.clz32(1) === 31 && Math.clz32(0) === 32 && Math.clz32(-1) === 0 &&
      Math.clz32(0x80000000) === 0 && Math.clz32("5") === 29 && Math.clz32(0.5) === 32);
check("number-math", "math-hypot", "Math.hypot",
      Math.hypot(3, 4) === 5 && approx(Math.hypot(5, 12, 13), 18.38477631085024, 1e-15) &&
      Math.hypot() === 0 && Math.hypot(Infinity, 1) === Infinity &&
      isNaNVal(Math.hypot(NaN, 1)) && approx(Math.hypot(1e308, 1e308), 1.4142135623730951e308, 1e-15));
check("number-math", "math-cbrt", "Math.cbrt",
      Math.cbrt(27) === 3 && Math.cbrt(-8) === -2 && Math.cbrt(0) === 0 &&
      1 / Math.cbrt(-0) === -Infinity && approx(Math.cbrt(2), 1.2599210498948732, 1e-15) &&
      Math.cbrt(Infinity) === Infinity && isNaNVal(Math.cbrt(NaN)));
check("number-math", "math-log2", "Math.log2",
      Math.log2(8) === 3 && Math.log2(1) === 0 && Math.log2(0.5) === -1 &&
      Math.log2(0) === -Infinity && isNaNVal(Math.log2(-1)) &&
      approx(Math.log2(10), 3.321928094887362, 1e-15));
check("number-math", "math-log10", "Math.log10",
      Math.log10(1000) === 3 && Math.log10(1) === 0 && Math.log10(0.001) === -3 &&
      Math.log10(0) === -Infinity && isNaNVal(Math.log10(-5)) &&
      approx(Math.log10(2), 0.3010299956639812, 1e-15));
check("number-math", "math-log1p", "Math.log1p",
      Math.log1p(0) === 0 && Math.log1p(-1) === -Infinity &&
      isNaNVal(Math.log1p(-2)) && Math.log1p(Infinity) === Infinity &&
      Math.log1p(1e-20) === 1e-20 &&
      approx(Math.log1p(0.5), 0.4054651081081644, 1e-15));
check("number-math", "math-expm1", "Math.expm1",
      Math.expm1(0) === 0 && 1 / Math.expm1(-0) === -Infinity &&
      Math.expm1(Infinity) === Infinity && Math.expm1(-Infinity) === -1 &&
      isNaNVal(Math.expm1(NaN)) && Math.expm1(1e-20) === 1e-20 &&
      approx(Math.expm1(0.5), 0.6487212707001282, 1e-15));
check("number-math", "math-hyperbolic", "Math.sinh/cosh/tanh",
      approx(Math.sinh(1), 1.1752011936438014, 1e-15) &&
      approx(Math.cosh(1), 1.5430806348152437, 1e-15) &&
      approx(Math.tanh(1), 0.7615941559557649, 1e-15) &&
      Math.sinh(Infinity) === Infinity && Math.sinh(-Infinity) === -Infinity &&
      Math.cosh(Infinity) === Infinity && Math.cosh(-Infinity) === Infinity &&
      Math.tanh(Infinity) === 1 && Math.tanh(-Infinity) === -1 &&
      isNaNVal(Math.sinh(NaN)) && approx(Math.sinh(-1), -1.1752011936438014, 1e-15));
check("number-math", "math-inverse-hyperbolic", "Math.asinh/acosh/atanh",
      approx(Math.asinh(1), 0.881373587019543, 1e-15) &&
      Math.asinh(Infinity) === Infinity && Math.asinh(-Infinity) === -Infinity &&
      Math.acosh(1) === 0 && isNaNVal(Math.acosh(0)) &&
      approx(Math.acosh(2), 1.3169578969248166, 1e-15) &&
      Math.atanh(0) === 0 && Math.atanh(1) === Infinity && Math.atanh(-1) === -Infinity &&
      isNaNVal(Math.atanh(2)) && approx(Math.atanh(0.5), 0.5493061443340549, 1e-15));

check("number-math", "number-math", "ES6 Number/Math group passed", groupFails["number-math"] === 0);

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
print("All bind/date/number-math tests passed!");
