/* ES2018 object destructuring rest properties */
var failures = 0;
function check(id, name, cond) {
  if (cond) {
    print('PASS [' + id + ']: ' + name);
  } else {
    failures++;
    print('FAIL [' + id + ']: ' + name);
  }
}

/* 1. Basic object rest (const, var, let) */
(function () {
  const { a, ...rest } = { a: 1, b: 2, c: 3 };
  check('obj-rest-basic', 'const object rest copies remaining own enumerable props',
        a === 1 && rest.b === 2 && rest.c === 3 &&
        !('a' in rest) && Object.keys(rest).sort().join(',') === 'b,c');

  var { x, ...r1 } = { x: 10, y: 20 };
  check('obj-rest-basic-var', 'var object rest',
        x === 10 && r1.y === 20 && !('x' in r1));

  let { p, ...r2 } = { p: true, q: false };
  check('obj-rest-basic-let', 'let object rest',
        p === true && r2.q === false && !('p' in r2));

  var proto = { inherited: 99 };
  var src = Object.create(proto);
  src.a = 1;
  src.b = 2;
  Object.defineProperty(src, 'hidden', { value: 42, enumerable: false });
  const { a: a2, ...ownRest } = src;
  check('obj-rest-own-enum', 'object rest copies only own enumerable properties',
        a2 === 1 && ownRest.b === 2 &&
        !('inherited' in ownRest) && !('hidden' in ownRest));
})();

/* 2. Object rest with defaults and in function parameters */
(function () {
  const o = { a: 1, c: 3 };
  const { a, b = 7, ...rest } = o;
  check('obj-rest-defaults', 'const object rest with default value',
        a === 1 && b === 7 && rest.c === 3 &&
        !('a' in rest) && !('b' in rest));

  function fn({ x, y = 5, ...r }) {
    return x + ':' + y + ':' + Object.keys(r).sort().join('|') + ':' + r.z;
  }
  check('obj-rest-param', 'function parameter object rest with default',
        fn({ x: 2, z: 9 }) === '2:5:z:9');

  function fnDef({ x = 1, ...r } = { x: 10, y: 20 }) {
    return x + ':' + r.y + ':' + ('x' in r);
  }
  check('obj-rest-param-default', 'function parameter default with object rest',
        fnDef() === '10:20:false' && fnDef({ y: 30 }) === '1:30:false');

  var arrow = ({ a: av, b: bv = 2, ...ar }) => av + bv + ar.c;
  check('obj-rest-arrow-param', 'arrow function parameter object rest with default',
        arrow({ a: 10, c: 3 }) === 15);
})();

/* 3. for-of loop object destructuring rest */
(function () {
  var items = [{ a: 1, c: 3 }, { a: 2, b: 8, d: 4 }];
  var out = [];
  for (const { a, b = 7, ...rest } of items) {
    out.push(a + ':' + b + ':' + Object.keys(rest).join('|'));
  }
  check('obj-rest-for-of', 'for (const { a, b = 7, ...rest } of items)',
        out.join(';') === '1:7:c;2:8:d');
})();

/* 4. Nested object rest */
(function () {
  var data = { a: 1, nested: { b: 2, c: 3, d: 4 }, e: 5 };
  const { a, nested: { b, ...innerRest }, ...outerRest } = data;
  check('obj-rest-nested', 'nested object destructuring rest',
        a === 1 && b === 2 &&
        innerRest.c === 3 && innerRest.d === 4 && !('b' in innerRest) &&
        outerRest.e === 5 && !('a' in outerRest) && !('nested' in outerRest));
})();

/* 5. Assignment destructuring, renamed/string/numeric keys, rest-only */
(function () {
  var a, rest;
  ({ a, ...rest } = { a: 1, b: 2, c: 3 });
  check('obj-rest-assign', 'assignment expression object rest',
        a === 1 && rest.b === 2 && rest.c === 3 && !('a' in rest));

  const { k: renamed, 'str-key': sk, 0: numk, ...rem } = {
    k: 1, 'str-key': 2, 0: 3, keep: 4
  };
  check('obj-rest-keys', 'renamed, string, and numeric keys excluded from rest',
        renamed === 1 && sk === 2 && numk === 3 &&
        rem.keep === 4 && !('k' in rem) && !('str-key' in rem) && !('0' in rem));

  const { ...copy } = { x: 1, y: 2 };
  check('obj-rest-only', 'rest-only pattern copies all own enumerable props',
        copy.x === 1 && copy.y === 2);
})();

if (failures) {
  throw failures + ' FAILURES';
}
print('ALL OBJECT DESTRUCTURING REST TESTS PASSED');
