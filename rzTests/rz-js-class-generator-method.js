/* Test ES6 class generator methods: instance, static, computed, and error cases */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print('PASS [' + id + ']: ' + name);
  } else {
    failures++;
    print('FAIL [' + id + ']: ' + name);
  }
}

/* 1. Basic instance generator method */
class A {
  *g() {
    yield 1;
    yield 2;
    return 3;
  }
}
var a = new A();
var it = a.g();
var r1 = it.next();
var r2 = it.next();
var r3 = it.next();
check('class-gen-method', 'first yield', r1.value === 1 && r1.done === false);
check('class-gen-method', 'second yield', r2.value === 2 && r2.done === false);
check('class-gen-method', 'return value', r3.value === 3 && r3.done === true);

var collected = [];
for (var v of a.g()) {
  collected.push(v);
}
check('class-gen-method', 'for-of iteration', collected.length === 2 && collected[0] === 1 && collected[1] === 2);

/* 2. Static and computed generator methods */
var key1 = 'compGen';
var key2 = 'staticCompGen';
class B {
  static *sg() {
    yield 10;
    yield 20;
  }
  *[key1]() {
    yield 30;
  }
  static *[key2]() {
    yield 40;
  }
  *get() {
    yield 99;
  }
}
var sIt = B.sg();
check('class-gen-static', 'static generator yield 1', sIt.next().value === 10);
check('class-gen-static', 'static generator yield 2', sIt.next().value === 20);
check('class-gen-static', 'static generator done', sIt.next().done === true);
check('class-gen-static', 'computed generator method', (new B())[key1]().next().value === 30);
check('class-gen-static', 'static computed generator method', B[key2]().next().value === 40);
check('class-gen-static', 'generator method named get', (new B()).get().next().value === 99);

/* 3. Default parameters referencing arguments inside generator method */
class C {
  *m(x = arguments[1], y) {
    yield x;
    yield y;
  }
}
var cm = (new C()).m(undefined, 'second');
check('class-gen-method', 'default param arguments[1]', cm.next().value === 'second');
check('class-gen-method', 'second param', cm.next().value === 'second');

/* 4. Subclass generator method using super */
class Base {
  val() { return 7; }
}
class Sub extends Base {
  *g() {
    yield super.val() + 1;
  }
}
check('class-gen-method', 'super call in generator method', (new Sub()).g().next().value === 8);

/* 5. SyntaxError cases must throw cleanly without crashing */
function throwsSyntaxError(src) {
  try {
    eval(src);
    return false;
  } catch (e) {
    return e instanceof SyntaxError;
  }
}
check('class-gen-method', 'invalid yield ternary throws SyntaxError',
      throwsSyntaxError('class E1 { *g() { yield ? yield : yield; } }'));
check('class-gen-method', 'missing generator method name throws SyntaxError',
      throwsSyntaxError('class E2 { *() {} }'));
check('class-gen-method', 'generator constructor throws SyntaxError',
      throwsSyntaxError('class E3 { *constructor() {} }'));

if (failures > 0) {
  throw new Error('Failed ' + failures + ' assertions');
}
