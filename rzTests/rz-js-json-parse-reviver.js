function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

// 1. JSON.parse reviver walks nested objects/arrays bottom-up and deletes keys returning undefined
(function testReviverWalk() {
  var order = [];
  var thisChecks = true;
  var parsed = JSON.parse('{"a":1,"b":{"c":2,"d":[3,4]},"e":5}', function(k, v) {
    order.push(k);
    if (k === "a") return undefined;
    if (k === "c") return undefined;
    if (k === "0") return undefined;
    if (k === "1") {
      if (!Array.isArray(this) || this[1] !== 4) thisChecks = false;
      return v * 10;
    }
    if (k === "e") {
      if (typeof this !== "object" || this.e !== 5) thisChecks = false;
      return v * 10;
    }
    return v;
  });

  var expectedOrder = "a,c,0,1,d,b,e,";
  var walkOk =
    order.join(",") === expectedOrder &&
    thisChecks &&
    !("a" in parsed) &&
    parsed.b && typeof parsed.b === "object" &&
    !("c" in parsed.b) &&
    Array.isArray(parsed.b.d) &&
    parsed.b.d.length === 2 &&
    !(0 in parsed.b.d) &&
    parsed.b.d[0] === undefined &&
    parsed.b.d[1] === 40 &&
    parsed.e === 50;

  check("json-reviver-walk", walkOk,
    "reviver walks nested objects/arrays bottom-up, binds holder as this, and deletes undefined keys (order=" + order.join(",") + ")");
})();

// 2. Root reviver returning undefined and primitive root with reviver
(function testReviverRootAndNonCallable() {
  var rootUndef = JSON.parse('{"x":1}', function(k, v) {
    if (k === "") return undefined;
    return v;
  });
  var primRev = JSON.parse('42', function(k, v) {
    return k === "" ? v + 1 : v;
  });
  var nonCallable = JSON.parse('{"x":7}', { notAFunction: true });
  check("json-reviver-root",
    rootUndef === undefined && primRev === 43 && nonCallable && nonCallable.x === 7,
    "reviver handles root undefined return, primitive root, and non-callable reviver");
})();

// 3. Unescaped control characters 0x00-0x1F in JSON strings throw SyntaxError
(function testControlCharErrors() {
  var allRejected = true;
  var firstBad = -1;
  var code;
  for (code = 0; code <= 0x1F; code++) {
    var threw = false;
    try {
      JSON.parse('"' + String.fromCharCode(code) + '"');
    } catch (e) {
      if (e && e.name === "SyntaxError") {
        threw = true;
      }
    }
    if (!threw) {
      allRejected = false;
      firstBad = code;
      break;
    }
  }

  var keyRejected = false;
  try {
    JSON.parse('{"a\x01b":1}');
  } catch (e) {
    if (e && e.name === "SyntaxError") {
      keyRejected = true;
    }
  }

  var escapedOk = false;
  try {
    var s = JSON.parse('"\\u0000\\u0001\\b\\f\\n\\r\\t\\u001f"');
    escapedOk = (s === "\x00\x01\b\f\n\r\t\x1f");
  } catch (e) {
    escapedOk = false;
  }

  check("json-control-char-error",
    allRejected && keyRejected && escapedOk,
    "unescaped 0x00-0x1F control chars throw SyntaxError while escaped ones parse (firstBad=" + firstBad + ")");
})();
