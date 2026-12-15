/* Test ES6 class extends Array and Error (and subclasses thereof) */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print('PASS [' + id + ']: ' + name);
  } else {
    failures++;
    print('FAIL [' + id + ']: ' + name);
  }
}

/* 1. class MyArr extends Array with default constructor */
class MyArr extends Array {
  sum() {
    return this.reduce(function(a, b) { return a + b; }, 0);
  }
}
var a1 = new MyArr(1, 2, 3);
check('extends-array', 'instanceof MyArr', a1 instanceof MyArr);
check('extends-array', 'instanceof Array', a1 instanceof Array);
check('extends-array', 'Array.isArray is true', Array.isArray(a1) === true);
check('extends-array', 'length is 3', a1.length === 3);
check('extends-array', 'elements preserved', a1[0] === 1 && a1[1] === 2 && a1[2] === 3);
check('extends-array', 'subclass method sum()', a1.sum() === 6);
a1.push(4);
check('extends-array', 'push updates length', a1.length === 4 && a1[3] === 4);

/* 2. class MyArr2 extends Array with explicit constructor + instance field */
class MyArr2 extends Array {
  tag = 'custom';
  constructor(...args) {
    super(...args);
    this.extra = 99;
  }
}
var a2 = new MyArr2(10, 20);
check('extends-array', 'explicit ctor instanceof MyArr2', a2 instanceof MyArr2);
check('extends-array', 'explicit ctor Array.isArray', Array.isArray(a2) === true);
check('extends-array', 'explicit ctor length', a2.length === 2 && a2[0] === 10 && a2[1] === 20);
check('extends-array', 'explicit ctor this.extra and field', a2.extra === 99 && a2.tag === 'custom');

/* 3. Two-level Array subclassing */
class SubArr extends MyArr {
  constructor(x, y) {
    super(x, y);
    this.sub = true;
  }
}
var a3 = new SubArr(4, 5);
check('extends-array', 'two-level instanceof chain',
      (a3 instanceof SubArr) && (a3 instanceof MyArr) && (a3 instanceof Array) && Array.isArray(a3));
check('extends-array', 'two-level length and method', a3.length === 2 && a3.sum() === 9 && a3.sub === true);

/* 4. class MyErr extends Error with explicit constructor */
class MyErr extends Error {
  constructor(m) {
    super(m);
    this.name = 'MyErr';
  }
}
var e1 = new MyErr('boom');
check('extends-error', 'instanceof MyErr', e1 instanceof MyErr);
check('extends-error', 'instanceof Error', e1 instanceof Error);
check('extends-error', 'message is boom', e1.message === 'boom');
check('extends-error', 'name is MyErr', e1.name === 'MyErr');
check('extends-error', 'toString includes name and message', e1.toString() === 'MyErr: boom');

/* 5. class MyErrDefault extends Error with default constructor */
class MyErrDefault extends Error {}
var e2 = new MyErrDefault('default-boom');
check('extends-error', 'default ctor instanceof MyErrDefault', e2 instanceof MyErrDefault);
check('extends-error', 'default ctor instanceof Error', e2 instanceof Error);
check('extends-error', 'default ctor message', e2.message === 'default-boom');

/* 6. Error subclass with undefined message */
var e3 = new MyErr();
check('extends-error', 'undefined message yields empty string', e3.message === '');

/* 7. Subclass of TypeError */
class MyTypeErr extends TypeError {
  code = 'E_TYPE';
}
var e4 = new MyTypeErr('bad type');
check('extends-error', 'TypeError subclass instanceof chain',
      (e4 instanceof MyTypeErr) && (e4 instanceof TypeError) && (e4 instanceof Error));
check('extends-error', 'TypeError subclass message and field',
      e4.message === 'bad type' && e4.code === 'E_TYPE');

if (failures > 0) {
  throw new Error('Failed ' + failures + ' assertions');
}
