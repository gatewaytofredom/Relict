function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
  }
}

/* 1. yield* [1, 2] and yield* otherGen() delegation + inner return value */
(function () {
  function* inner() {
    yield "a";
    yield "b";
    return "RET";
  }
  function* outer() {
    var r = yield* inner();
    yield r;
  }
  var out = [];
  for (var x of outer()) out.push(x);

  function* arrGen() {
    yield 0;
    yield* [1, 2];
    yield 3;
  }
  var out2 = [];
  for (var y of arrGen()) out2.push(y);

  check("yield-star-delegation",
        out.join(",") === "a,b,RET" && out2.join(",") === "0,1,2,3",
        "yield* generator and array delegation");
})();

/* 2. gen.return(v) allows finally blocks to yield before closing */
(function () {
  function* g() {
    try {
      yield 1;
      yield 2;
    } finally {
      yield 99;
    }
  }
  var it = g();
  var r1 = it.next();
  var r2 = it.return(50);
  var r3 = it.next();
  check("gen-return-finally",
        r1.value === 1 && r1.done === false &&
        r2.value === 99 && r2.done === false &&
        r3.value === 50 && r3.done === true,
        "gen.return(50) yields 99 in finally then returns 50");
})();

/* 3. yield* forwarding .next(arg), .throw(e), and .return(v) */
(function () {
  function* innerSend() {
    var x = yield 10;
    return x * 2;
  }
  function* outerSend() {
    return yield* innerSend();
  }
  var itS = outerSend();
  var s1 = itS.next();
  var s2 = itS.next(21);
  check("yield-star-send",
        s1.value === 10 && s1.done === false &&
        s2.value === 42 && s2.done === true,
        "yield* forwards next(arg) and evaluates to inner return");

  function* innerThrow() {
    try {
      yield 1;
    } catch (e) {
      yield "caught:" + e;
    }
    return "ok";
  }
  function* outerThrow() {
    return yield* innerThrow();
  }
  var itT = outerThrow();
  itT.next();
  var t1 = itT.throw("boom");
  var t2 = itT.next();
  check("yield-star-throw",
        t1.value === "caught:boom" && t1.done === false &&
        t2.value === "ok" && t2.done === true,
        "yield* forwards throw(e) to inner generator");

  var finRan = false;
  function* innerRet() {
    try {
      yield 1;
      yield 2;
    } finally {
      finRan = true;
    }
  }
  function* outerRet() {
    yield* innerRet();
  }
  var itR = outerRet();
  itR.next();
  var r = itR.return(42);
  check("yield-star-return",
        finRan === true && r.value === 42 && r.done === true,
        "yield* forwards return(v) to inner generator");
})();

/* 4. yield* empty generator, string, and gen.return edge cases */
(function () {
  function* empty() { return "EMPTY"; }
  function* useEmpty() { return yield* empty(); }
  var re = useEmpty().next();
  check("yield-star-empty",
        re.value === "EMPTY" && re.done === true,
        "yield* empty generator returns immediately without yielding");

  function* strGen() { yield* "xy"; }
  var so = [];
  for (var c of strGen()) so.push(c);
  check("yield-star-string",
        so.join(",") === "x,y",
        "yield* delegates to string @@iterator");

  function* finOverride() {
    try { yield 1; } finally { return 88; }
  }
  var itO = finOverride();
  itO.next();
  var ro = itO.return(33);
  check("gen-return-finally-override",
        ro.value === 88 && ro.done === true,
        "explicit return in finally overrides gen.return(v)");
})();
