function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

// 1. String.prototype.replaceAll with RegExp and string
(function() {
  var nonGlobalThrew = false;
  try {
    "aaa".replaceAll(/a/, "b");
  } catch (e) {
    nonGlobalThrew = (e instanceof TypeError) && (e.name === "TypeError");
  }
  var s1 = "aaa".replaceAll(/a/g, "b");
  var s2 = "a-b-c".replaceAll("-", "_");
  var s3 = "a1b2".replaceAll(/([a-z])(\d)/g, "$2$1");
  var s4 = "ab".replaceAll(/([a-z])/g, function(m) { return m.toUpperCase(); });
  check("string-replaceall-regex",
    s1 === "bbb" && s2 === "a_b_c" && s3 === "1a2b" && s4 === "AB" && nonGlobalThrew,
    "replaceAll handles global RegExp, string search, and throws TypeError on non-global RegExp");
})();

// 2. String.raw and String.prototype.matchAll
(function() {
  var raw1 = String.raw`a\nb\t${1 + 2}`;
  var raw2 = String.raw({ raw: ["x", "y", "z"] }, 1, 2);
  var raw3 = String.raw({ raw: "abc" }, 0, 1);

  var matches = [];
  for (var m of "a1b2".matchAll(/[a-z](\d)/g)) {
    matches.push(m[0] + ":" + m[1] + "@" + m.index);
  }

  var zeroMatches = [];
  for (var zm of "ab".matchAll(/(?:)/g)) {
    zeroMatches.push(zm.index);
  }

  var strMatches = [];
  for (var sm of "xaxb".matchAll("x")) {
    strMatches.push(sm.index);
  }

  var reOrig = /a/g;
  reOrig.lastIndex = 1;
  var origRes = [];
  for (var om of "aba".matchAll(reOrig)) {
    origRes.push(om.index);
  }

  var nonGlobalMatchAllThrew = false;
  try {
    "aaa".matchAll(/a/);
  } catch (e) {
    nonGlobalMatchAllThrew = (e instanceof TypeError) && (e.name === "TypeError");
  }

  check("string-raw-matchall",
    raw1 === "a\\nb\\t3" &&
    raw2 === "x1y2z" &&
    raw3 === "a0b1c" &&
    matches.join(",") === "a1:1@0,b2:2@2" &&
    zeroMatches.join(",") === "0,1,2" &&
    strMatches.join(",") === "0,2" &&
    origRes.join(",") === "2" &&
    reOrig.lastIndex === 1 &&
    nonGlobalMatchAllThrew,
    "String.raw and String.prototype.matchAll conform to ES6/ES2020");
})();

// 3. Tagged template arrays are frozen and identity-cached per call site
(function() {
  function tagCapture(strs, a, b) {
    return strs;
  }
  function siteA() {
    return tagCapture`hi\n${1}and${2}!`;
  }
  function siteB() {
    return tagCapture`hi\n${1}and${2}!`;
  }
  var t1 = siteA();
  var t2 = siteA();
  var t3 = siteB();

  var cookedOk = (t1.join("|") === "hi\n|and|!");
  var rawOk = (t1.raw.join("|") === "hi\\n|and|!");
  var cachedOk = (t1 === t2) && (t1.raw === t2.raw) && (t1 !== t3);
  var frozenOk = Object.isFrozen(t1) && Object.isFrozen(t1.raw);

  check("tagged-template-cache",
    cookedOk && rawOk && cachedOk && frozenOk,
    "tagged template arrays are frozen and identity-cached per call site");
})();
