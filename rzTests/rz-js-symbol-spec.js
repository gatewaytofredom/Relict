function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

function throwsTypeError(fn) {
  try {
    fn();
    return false;
  } catch (e) {
    return e instanceof TypeError;
  }
}

// 1. typeof Symbol() === 'symbol', new Symbol() and coercions throw TypeError
(function() {
  var s = Symbol("x");
  var sEmpty = Symbol();
  var f1 = Symbol.for("rz.spec.key");
  var f2 = Symbol.for("rz.spec.key");
  var ok =
    typeof s === "symbol" &&
    typeof sEmpty === "symbol" &&
    s.description === "x" &&
    sEmpty.description === undefined &&
    s.toString() === "Symbol(x)" &&
    sEmpty.toString() === "Symbol()" &&
    String(s) === "Symbol(x)" &&
    Boolean(s) === true &&
    s !== Symbol("x") &&
    f1 === f2 &&
    f1.description === "rz.spec.key" &&
    Symbol.keyFor(f1) === "rz.spec.key" &&
    Symbol.keyFor(s) === undefined &&
    throwsTypeError(function() { new Symbol("x"); }) &&
    throwsTypeError(function() { return "" + s; }) &&
    throwsTypeError(function() { return s + ""; }) &&
    throwsTypeError(function() { return `${s}`; }) &&
    throwsTypeError(function() { return Number(s); }) &&
    throwsTypeError(function() { return +s; }) &&
    throwsTypeError(function() { return Symbol(s); });
  check("symbol-typeof-coercion", ok,
    "typeof Symbol is 'symbol', new/string-concat/number coercions throw TypeError");
})();

// 2. Symbol-keyed properties are distinct and hidden from Object.keys / JSON.stringify / for..in
(function() {
  var s1 = Symbol("k");
  var s2 = Symbol("k");
  var o = { a: 1 };
  o[s1] = 2;
  o[s2] = 3;

  var keys = Object.keys(o);
  var vals = Object.values(o);
  var entries = Object.entries(o);
  var names = Object.getOwnPropertyNames(o);
  var syms = Object.getOwnPropertySymbols(o);
  var own = Reflect.ownKeys(o);
  var forInKeys = [];
  for (var k in o) {
    forInKeys.push(k);
  }
  var json = JSON.stringify(o);

  var delOk = delete o[s1] && !(s1 in o) && (s2 in o);

  var ok =
    o[s2] === 3 &&
    keys.length === 1 && keys[0] === "a" &&
    vals.length === 1 && vals[0] === 1 &&
    entries.length === 1 && entries[0][0] === "a" && entries[0][1] === 1 &&
    names.length === 1 && names[0] === "a" &&
    forInKeys.length === 1 && forInKeys[0] === "a" &&
    json === '{"a":1}' &&
    syms.length === 2 && syms[0] === s1 && syms[1] === s2 &&
    own.length === 3 && own[0] === "a" && own[1] === s1 && own[2] === s2 &&
    delOk;
  check("symbol-hidden-from-keys", ok,
    "Symbol properties hidden from Object.keys/JSON.stringify/for..in, visible in getOwnPropertySymbols/Reflect.ownKeys");
})();

// 3. Symbol.isConcatSpreadable controls Array.prototype.concat spreading
(function() {
  var arr = [1, 2];
  arr[Symbol.isConcatSpreadable] = false;
  var r1 = [0].concat(arr);

  var arrayLike = { 0: "x", 1: "y", length: 2 };
  arrayLike[Symbol.isConcatSpreadable] = true;
  var r2 = ["start"].concat(arrayLike);

  var ok =
    r1.length === 2 && r1[0] === 0 && r1[1] === arr &&
    r2.length === 3 && r2[0] === "start" && r2[1] === "x" && r2[2] === "y";
  check("symbol-concat-spreadable", ok,
    "Symbol.isConcatSpreadable false suppresses array spread and true spreads array-like objects");
})();
