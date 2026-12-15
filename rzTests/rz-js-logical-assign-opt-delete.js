/* Logical assignment short-circuiting, optional delete, and ??/&&/|| precedence */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print('PASS [' + id + ']: ' + name);
  } else {
    failures++;
    print('FAIL [' + id + ']: ' + name);
  }
}

/* 1. Logical assignment short-circuiting (setters & rhs not invoked) */
(function () {
  var sets = 0;
  var rhsCalls = 0;
  var o = {
    _x: 1,
    get x() { return this._x; },
    set x(v) { sets++; this._x = v; }
  };
  function rhs(val) { rhsCalls++; return val; }

  o.x ||= rhs(2);
  o.x ??= rhs(3);
  o._y = 0;
  var o2 = {
    get y() { return o._y; },
    set y(v) { sets++; o._y = v; }
  };
  o2.y &&= rhs(4);
  var shortCircuitOk = (sets === 0 && rhsCalls === 0 && o.x === 1 && o2.y === 0);

  /* Bracket element short-circuiting */
  var keyCalls = 0;
  function key() { keyCalls++; return 'x'; }
  o[key()] ||= rhs(9);
  o[key()] ??= rhs(10);
  o2[key().replace('x', 'y')] &&= rhs(11);
  var elemShortOk = (sets === 0 && rhsCalls === 0 && keyCalls === 3);

  /* Local and property assignments that DO assign */
  var a = 0, b = 1, c = null;
  a ||= 5;
  b &&= 6;
  c ??= 7;
  o.x &&= rhs(42);
  o2.y ||= rhs(88);
  var c2 = null;
  var o3 = {
    get z() { return c2; },
    set z(v) { sets++; c2 = v; }
  };
  o3.z ??= rhs(99);

  check('logical-assign-shortcircuit',
        '||=, &&=, ??= short-circuit without invoking setters or rhs',
        shortCircuitOk && elemShortOk &&
        a === 5 && b === 6 && c === 7 &&
        o.x === 42 && o2.y === 88 && o3.z === 99 &&
        sets === 3 && rhsCalls === 3);
})();

/* 2. Optional chaining delete (delete a?.x, delete a?.[k], delete a?.b.c) */
(function () {
  var a = null;
  var u = undefined;
  var b = { x: 1, y: 2 };
  var keyEval = 0;
  function getKey() { keyEval++; return 'y'; }

  var r1 = delete a?.x;
  var r2 = delete u?.x;
  var r3 = delete a?.[getKey()];
  var r4 = delete b?.x;
  var r5 = delete b?.[getKey()];

  var nested = { inner: { prop: 10 } };
  var r6 = delete a?.inner.prop;
  var r7 = delete nested?.inner.prop;

  var calls = 0;
  var fnObj = { f: function () { calls++; return 1; } };
  var r8 = delete a?.f();
  var r9 = delete fnObj?.f();

  check('optional-delete',
        'delete a?.x returns true for nullish and deletes on objects',
        r1 === true && r2 === true && r3 === true &&
        r4 === true && !('x' in b) &&
        r5 === true && !('y' in b) && keyEval === 1 &&
        r6 === true && r7 === true && !('prop' in nested.inner) &&
        r8 === true && r9 === true && calls === 1);
})();

/* 3. Unparenthesized mixing of ?? with || or && throws SyntaxError */
(function () {
  function isSyntaxError(code) {
    try {
      new Function(code);
      return false;
    } catch (e) {
      return e instanceof SyntaxError;
    }
  }

  var throwsOk =
    isSyntaxError('a ?? b || c;') &&
    isSyntaxError('a ?? b && c;') &&
    isSyntaxError('a || b ?? c;') &&
    isSyntaxError('a && b ?? c;') &&
    isSyntaxError('a || b && c ?? d;');

  var parensOk =
    eval('(null ?? 0) || 42') === 42 &&
    eval('null ?? (0 || 42)') === 42 &&
    eval('(1 && 0) ?? 42') === 0 &&
    eval('1 && (null ?? 42)') === 42 &&
    eval('null ?? undefined ?? 99') === 99;

  check('nullish-mix-syntaxerror',
        'unparenthesized ?? mixed with || or && throws SyntaxError',
        throwsOk && parensOk);
})();

if (failures) {
  throw failures + ' FAILURES';
}
print('ALL LOGICAL ASSIGN AND OPTIONAL DELETE TESTS PASSED');
