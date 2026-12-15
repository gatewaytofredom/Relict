function check(id, cond, msg) {
  if (cond) {
    print("PASS [" + id + "]: " + msg);
  } else {
    print("FAIL [" + id + "]: " + msg);
    throw new Error("FAIL [" + id + "]: " + msg);
  }
}

/* 1. new.target in functions, classes, and arrows */
(function() {
  function F() {
    return new.target;
  }
  function FArrow() {
    return (() => new.target)();
  }
  function FNestedArrow() {
    return (() => () => new.target)();
  }
  function FBoth(v) {
    this.v = v;
    return (() => [this.v, new.target])();
  }

  class A {
    constructor() {
      this.t = new.target ? new.target.name : "undef";
      this.fn = () => new.target;
    }
  }
  class B extends A {}

  var syntaxErr = false;
  try {
    new Function("return new.target;");
  } catch (e) {
    syntaxErr = (e && e.name === "SyntaxError");
  }

  var bothNew = new FBoth(42);
  var bothCall = FBoth(99);
  var a = new A();
  var b = new B();

  var ok =
    new F() === F &&
    F() === undefined &&
    new FArrow() === FArrow &&
    FArrow() === undefined &&
    new FNestedArrow()() === FNestedArrow &&
    FNestedArrow()() === undefined &&
    bothNew[0] === 42 && bothNew[1] === FBoth &&
    bothCall[1] === undefined &&
    a.t === "A" && b.t === "B" &&
    a.fn() === A && b.fn() === B &&
    syntaxErr;

  check("new-target", ok, "new.target works in constructors, classes, and arrows");
})();

/* 2. super() and super.m() inside arrow functions */
(function() {
  class Base {
    constructor(x) {
      this.x = x;
    }
    greet() {
      return "hi " + this.x;
    }
  }
  class Sub extends Base {
    constructor(x) {
      (() => super(x))();
    }
    g() {
      return (() => super.greet())();
    }
    gNested() {
      return (() => () => super.greet())()();
    }
    gRef() {
      return (() => super.greet)();
    }
  }
  class SubSpread extends Base {
    constructor(...args) {
      (() => () => super(...args))()();
    }
  }
  class SubErr extends Error {
    constructor(msg) {
      (() => super(msg))();
      this.name = "SubErr";
    }
  }

  var s = new Sub("rz");
  var sp = new SubSpread("spread");
  var se = new SubErr("boom");
  var ok =
    s.x === "rz" &&
    s.g() === "hi rz" &&
    s.gNested() === "hi rz" &&
    typeof s.gRef() === "function" &&
    sp.x === "spread" &&
    (se instanceof SubErr) &&
    (se instanceof Error) &&
    se.message === "boom";

  check("arrow-super", ok, "super() and super.m() work inside arrow functions");
})();

/* 3. super() in non-constructor class methods still throws SyntaxError */
(function() {
  function isSyntaxError(code) {
    try {
      new Function(code);
      return false;
    } catch (e) {
      return e && e.name === "SyntaxError";
    }
  }

  var ok =
    isSyntaxError("class C { m() { super(); } }") &&
    isSyntaxError("class B {} class C extends B { m() { super(); } }") &&
    isSyntaxError("class B {} class C extends B { m() { (() => super())(); } }") &&
    isSyntaxError("class C { constructor() { super(); } }");

  check("super-early-error", ok, "super() outside derived constructor throws SyntaxError");
})();
