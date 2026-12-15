/* ES2017-2021 syntax: numeric separators, trailing param/call commas,
 * class new-only constructor, non-constructible methods, class strict mode.
 */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print("PASS [" + id + "]: " + name);
  } else {
    failures++;
    print("FAIL [" + id + "]: " + name);
  }
}

function throwsSyntaxError(code) {
  try {
    new Function(code);
    return false;
  } catch (e) {
    return e && e.name === "SyntaxError";
  }
}

function throwsTypeError(fn) {
  try {
    fn();
    return false;
  } catch (e) {
    return e && e.name === "TypeError";
  }
}

/* 1. Numeric separators */
check("numeric-separators", "decimal 1_000_000", 1_000_000 === 1000000);
check("numeric-separators", "hex 0xFF_FF", 0xFF_FF === 65535);
check("numeric-separators", "binary 0b1010_0101", 0b1010_0101 === 165);
check("numeric-separators", "octal 0o7_7", 0o7_7 === 63);
check("numeric-separators", "float 1_2.3_4e1_0", 1_2.3_4e1_0 === 12.34e10);
check("numeric-separators", "leading dot .1_2", .1_2 === 0.12);
check("numeric-separators", "reject double underscore 1__0", throwsSyntaxError("return 1__0;"));
check("numeric-separators", "reject trailing underscore 1_", throwsSyntaxError("return 1_;"));
check("numeric-separators", "reject leading zero 0_1", throwsSyntaxError("return 0_1;"));
check("numeric-separators", "reject hex prefix 0x_1", throwsSyntaxError("return 0x_1;"));
check("numeric-separators", "reject dot adjacent 1._2", throwsSyntaxError("return 1._2;"));
check("numeric-separators", "reject exp adjacent 1e_2", throwsSyntaxError("return 1e_2;"));

/* 2. Trailing commas in function params and calls */
function declTrailing(a, b,) { return a + b; }
var exprTrailing = function(a,) { return a * 2; };
var arrowTrailing = (a, b,) => a - b;
var arrowSingleTrailing = (x,) => x + 10;
class ClassTrailing {
  m(a, b,) { return a * b; }
}
var objTrailing = {
  m(a,) { return a + 1; }
};
check("trailing-param-commas", "function declaration trailing comma", declTrailing(3, 4,) === 7);
check("trailing-param-commas", "function expression trailing comma", exprTrailing(5,) === 10);
check("trailing-param-commas", "arrow multi-param trailing comma", arrowTrailing(9, 2,) === 7);
check("trailing-param-commas", "arrow single-param trailing comma", arrowSingleTrailing(5,) === 15);
check("trailing-param-commas", "class method trailing comma", (new ClassTrailing()).m(3, 5,) === 15);
check("trailing-param-commas", "object method trailing comma", objTrailing.m(6,) === 7);
check("trailing-param-commas", "reject rest trailing comma", throwsSyntaxError("function f(a, ...r,) {}"));
check("trailing-param-commas", "reject arrow rest trailing comma", throwsSyntaxError("var f = (a, ...r,) => a;"));

/* 3. Class constructor new-only, non-constructible methods, class strict mode */
class BaseNewOnly {
  constructor(x) { this.x = x; }
  m() { return this.x; }
}
class SubNewOnly extends BaseNewOnly {
  constructor(x) { super(x + 1); }
}
var shorthandObj = { m() { return 42; } };

check("class-new-only", "base class called without new throws TypeError", throwsTypeError(function() { BaseNewOnly(1); }));
check("class-new-only", "derived class called without new throws TypeError", throwsTypeError(function() { SubNewOnly(1); }));
check("class-new-only", "base class with new succeeds", (new BaseNewOnly(7)).x === 7);
check("class-new-only", "derived class with new succeeds", (new SubNewOnly(7)).x === 8);
check("class-new-only", "new on shorthand method throws TypeError", throwsTypeError(function() { new shorthandObj.m(); }));
check("class-new-only", "new on class method throws TypeError", throwsTypeError(function() { new (new BaseNewOnly(1)).m(); }));
check("class-new-only", "shorthand method normal call works", shorthandObj.m() === 42);
check("class-new-only", "class body strict mode nested function this is undefined",
      (new (class { m() { return (function() { return this; })(); } })()).m() === undefined);

if (failures > 0) {
  throw new Error(failures + " failure(s)");
}
