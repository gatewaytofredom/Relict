function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

// 1. new AggregateError([e1, e2], 'msg')
var e1 = new Error("first");
var e2 = new TypeError("second");
var agg = new AggregateError([e1, e2], "msg");
check("aggregate-error-ctor",
  agg instanceof AggregateError &&
  agg instanceof Error &&
  agg.name === "AggregateError" &&
  agg.message === "msg" &&
  Array.isArray(agg.errors) &&
  agg.errors.length === 2 &&
  agg.errors[0] === e1 &&
  agg.errors[1] === e2,
  "new AggregateError([e1, e2], 'msg') creates Error with .errors and .name === 'AggregateError'");

// 2. Called as function without new
var aggNoNew = AggregateError(["a", "b"], "no-new");
check("aggregate-error-no-new",
  aggNoNew instanceof AggregateError &&
  aggNoNew instanceof Error &&
  aggNoNew.name === "AggregateError" &&
  aggNoNew.message === "no-new" &&
  aggNoNew.errors.join(",") === "a,b",
  "AggregateError() without new constructs AggregateError");

// 3. Default message when omitted
var aggNoMsg = new AggregateError([1]);
check("aggregate-error-default-msg",
  aggNoMsg.message === "" && aggNoMsg.errors.length === 1 && aggNoMsg.errors[0] === 1,
  "default message is empty string");

// 4. Iterable errors (Set)
var s = new Set();
s.add(10);
s.add(20);
var aggSet = new AggregateError(s, "from-set");
check("aggregate-error-iterable",
  Array.isArray(aggSet.errors) && aggSet.errors.length === 2 &&
  aggSet.errors[0] === 10 && aggSet.errors[1] === 20,
  "AggregateError accepts iterable Set");

// 5. Non-iterable throws TypeError
var threwTypeError = false;
try {
  new AggregateError(null, "bad");
} catch (ex) {
  threwTypeError = (ex instanceof TypeError);
}
check("aggregate-error-non-iterable",
  threwTypeError,
  "AggregateError(null) throws TypeError");

// 6. Promise.any([Promise.reject(1), Promise.reject(2)]) rejects with AggregateError
var anyDone = false;
Promise.any([Promise.reject(1), Promise.reject(2)]).then(
  function(v) {
    check("promise-any-rejects", false, "should not fulfill, got " + v);
  },
  function(err) {
    anyDone = true;
    check("promise-any-rejects",
      err instanceof AggregateError &&
      err instanceof Error &&
      err.name === "AggregateError" &&
      Array.isArray(err.errors) &&
      err.errors.length === 2 &&
      err.errors[0] === 1 &&
      err.errors[1] === 2,
      "Promise.any rejects with AggregateError([1, 2])");
  }
);

// 7. Promise.any([]) rejects with AggregateError([])
var emptyDone = false;
Promise.any([]).then(
  function(v) {
    check("promise-any-empty", false, "should not fulfill, got " + v);
  },
  function(err) {
    emptyDone = true;
    check("promise-any-empty",
      err instanceof AggregateError &&
      err.name === "AggregateError" &&
      Array.isArray(err.errors) &&
      err.errors.length === 0,
      "Promise.any([]) rejects with empty AggregateError");
  }
);

// 8. Promise.any with one fulfillment
var winDone = false;
Promise.any([Promise.reject("e1"), Promise.resolve("ok"), Promise.reject("e2")]).then(
  function(v) {
    winDone = true;
    check("promise-any-fulfills", v === "ok", "Promise.any fulfills with first resolved value");
  },
  function(err) {
    check("promise-any-fulfills", false, "should not reject: " + err);
  }
);

Promise.resolve().then(function() {
  Promise.resolve().then(function() {
    check("promise-any-settled", anyDone && emptyDone && winDone,
      "all Promise.any assertions settled");
  });
});
