/* Arrow lexical arguments, no .prototype, and param/array destructuring+rest */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print('PASS [' + id + ']: ' + name);
  } else {
    failures++;
    print('FAIL [' + id + ']: ' + name);
  }
}

/* 1. Arrow lexical arguments and no .prototype */
(function () {
  function sumArgs() {
    return (() => arguments[0] + arguments[1])();
  }
  function makeArgsReader() {
    return () => arguments[0] + ':' + arguments[1] + ':' + arguments.length;
  }
  function nestedHeavyArrow() {
    return (() => {
      var k = 10;
      return () => arguments[0] + k;
    })()();
  }
  var fn = () => {};
  var reader = makeArgsReader('x', 'y');

  check('arrow-lexical-args-proto',
        'arrow inherits enclosing arguments and has no prototype property',
        sumArgs(3, 4) === 7 &&
        reader() === 'x:y:2' &&
        nestedHeavyArrow(5) === 15 &&
        !('prototype' in fn) &&
        fn.prototype === undefined);

  check('arrow-args-param-shadow',
        'arrow formal named arguments shadows outer arguments',
        (function () {
          return ((arguments) => arguments)(42);
        })(99) === 42);
})();

/* 2. Arrow destructuring+default+rest params and array destructuring+default+rest */
(function () {
  var f1 = ({ a, b = 2 }, ...r) => a + b + r.length;
  var f2 = ({ a, b = 2 } = { a: 5 }, ...r) => a + b + r.length;
  var f3 = ([x, y = 4], ...r) => x + y + r.join(',');

  let [a, b = 9, ...r] = [1];
  const [c, d = 9, ...r2] = [10, 20, 30, 40];
  var forOut = [];
  for (const [p, q = 99, ...rest] of [[1], [2, 3, 4, 5]]) {
    forOut.push(p + ':' + q + ':' + rest.join('|'));
  }

  check('param-array-destr-rest',
        'arrow param destructuring+rest and array destructuring defaults+rest',
        f1({ a: 10 }, 1, 2, 3) === 15 &&
        f2(undefined, 7, 8) === 9 &&
        f3([3], 'a', 'b') === '7a,b' &&
        a === 1 && b === 9 && Array.isArray(r) && r.length === 0 &&
        c === 10 && d === 20 && r2.join(',') === '30,40' &&
        forOut.join(';') === '1:99:;2:3:4|5');
})();

if (failures) {
  throw failures + ' FAILURES';
}
print('ALL ARROW AND DESTRUCTURING EDGE TESTS PASSED');
