function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

// 1. Array.isArray on Proxy and Proxy.revocable TypeError + function revoke
(function() {
  var pArr = new Proxy([], {});
  var pNested = new Proxy(pArr, {});
  var pObj = new Proxy({}, {});
  var rev = Proxy.revocable({ a: 1 }, {});
  var revArr = Proxy.revocable([], {});
  var before = rev.proxy.a;
  var revokeType = typeof rev.revoke;
  var errs = 0;

  rev.revoke();
  rev.revoke();
  revArr.revoke();

  try { void rev.proxy.a; } catch (e) { if (e instanceof TypeError && e.name === "TypeError") errs++; }
  try { rev.proxy.a = 2; } catch (e) { if (e instanceof TypeError && e.name === "TypeError") errs++; }
  try { void ("a" in rev.proxy); } catch (e) { if (e instanceof TypeError && e.name === "TypeError") errs++; }
  try { delete rev.proxy.a; } catch (e) { if (e instanceof TypeError && e.name === "TypeError") errs++; }
  try { Array.isArray(revArr.proxy); } catch (e) { if (e instanceof TypeError && e.name === "TypeError") errs++; }

  check("proxy-array-revocable",
    Array.isArray(pArr) === true &&
    Array.isArray(pNested) === true &&
    Array.isArray(pObj) === false &&
    before === 1 &&
    revokeType === "function" &&
    errs === 5,
    "Array.isArray unwraps Proxy and revoked Proxy throws TypeError with function revoke");
})();

// 2. Reflect.get(receiver), Reflect.construct(newTarget), Reflect.ownKeys
(function() {
  var o = { get x() { return this.y; }, y: 1 };
  var po = new Proxy(o, {});
  var getRecvOk = (Reflect.get(o, "x", { y: 99 }) === 99) &&
                  (Reflect.get(po, "x", { y: 77 }) === 77);

  function Add(a, b) { this.sum = a + b; }
  function Other() {}
  var inst = Reflect.construct(Add, [3, 4], Other);
  var seenNT = null;
  var pAdd = new Proxy(Add, {
    construct: function(target, args, newTarget) {
      seenNT = newTarget;
      return { sum: args[0] + args[1] + 10 };
    }
  });
  var inst2 = Reflect.construct(pAdd, [3, 4], Other);
  var constructOk = (inst.sum === 7) &&
                    (Object.getPrototypeOf(inst) === Other.prototype) &&
                    (seenNT === Other) &&
                    (inst2.sum === 17);

  var s = Symbol("s");
  var ko = { b: 1, 0: 2, a: 3 };
  ko[s] = 4;
  Object.defineProperty(ko, "hidden", { value: 5, enumerable: false, configurable: true });
  var ks = Reflect.ownKeys(ko);
  var ownKeysOk = (ks.length === 5) &&
                  (ks[0] === "0") &&
                  (typeof ks[0] === "string") &&
                  (ks[1] === "b") &&
                  (ks[2] === "a") &&
                  (ks[3] === "hidden") &&
                  (ks[4] === s);

  check("reflect-spec",
    getRecvOk && constructOk && ownKeysOk,
    "Reflect.get receiver, Reflect.construct newTarget, and Reflect.ownKeys match ES6");
})();

// 3. Object/Reflect.isExtensible, preventExtensions, and Proxy traps
(function() {
  var t = {};
  var called = [];
  var p = new Proxy(t, {
    isExtensible: function(target) {
      called.push("isExt");
      return Object.isExtensible(target);
    },
    preventExtensions: function(target) {
      called.push("prevExt");
      Object.preventExtensions(target);
      return true;
    }
  });

  var e1 = Object.isExtensible(p);
  var ret = Object.preventExtensions(p);
  var e2 = Object.isExtensible(p);

  var t2 = {};
  var r1 = Reflect.isExtensible(t2);
  var rPrev = Reflect.preventExtensions(t2);
  var r2 = Reflect.isExtensible(t2);

  var invErrs = 0;
  var pBadExt = new Proxy({}, { isExtensible: function() { return false; } });
  try { Object.isExtensible(pBadExt); } catch (e) { if (e instanceof TypeError) invErrs++; }

  var pBadPrev = new Proxy({}, { preventExtensions: function() { return true; } });
  try { Reflect.preventExtensions(pBadPrev); } catch (e) { if (e instanceof TypeError) invErrs++; }

  check("proxy-extensibility",
    e1 === true &&
    ret === p &&
    e2 === false &&
    called.join(",") === "isExt,prevExt,isExt" &&
    r1 === true &&
    rPrev === true &&
    r2 === false &&
    invErrs === 2,
    "isExtensible/preventExtensions traps, Reflect methods, and invariants work");
})();
