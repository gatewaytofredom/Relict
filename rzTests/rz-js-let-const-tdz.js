/* Regression test for let/const Temporal Dead Zone (TDZ), const reassignment
 * TypeError, missing const initializer SyntaxError, and redeclaration
 * SyntaxError. Runs in xpcshell AND in the browser (print shim). */

function check(cond, id, msg) {
    if (cond) {
        print("PASS [" + id + "]: " + msg);
    } else {
        print("FAIL [" + id + "]: " + msg);
    }
}

function checkThrows(id, errName, fn, msg) {
    var threw = null;
    try {
        fn();
    } catch (e) {
        threw = e;
    }
    check(threw !== null && threw.name === errName,
          id,
          msg + (threw ? " (got " + threw.name + ")" : " (did not throw)"));
}

/* 1. TDZ ReferenceError cases */
checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ let x = y; let y = 1; }"))();
}, "reading let before declaration in block throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ typeof x; let x = 1; }"))();
}, "typeof let in TDZ throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ let x = y; const y = 1; }"))();
}, "reading const before declaration in block throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("function f(a = b, b = 1) { return a; } f();"))();
}, "default parameter referencing later parameter throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("function f(a = typeof b, b = 1) { return a; } f();"))();
}, "typeof later parameter in default parameter throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ let x = x; }"))();
}, "self-initializing let x = x throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ x = 1; let x = 2; }"))();
}, "assigning to let before declaration throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("switch (1) { case 1: typeof x; break; case 2: let x = 2; }"))();
}, "switch case reading let in TDZ throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("{ const fn = function () { return x; }; fn(); let x = 1; }"))();
}, "closure reading let in TDZ throws ReferenceError");

checkThrows("tdz-ref-error", "ReferenceError", function () {
    (new Function("typeof x; let x = 1;"))();
}, "typeof top-level function let in TDZ throws ReferenceError");

/* 2. const reassignment TypeError and missing initializer / redeclaration SyntaxError */
checkThrows("const-redecl-errors", "TypeError", function () {
    (new Function("const x = 1; x = 2;"))();
}, "reassigning top-level function const throws TypeError");

checkThrows("const-redecl-errors", "TypeError", function () {
    (new Function("{ const x = 1; x = 2; }"))();
}, "reassigning block-scoped const throws TypeError");

checkThrows("const-redecl-errors", "TypeError", function () {
    (new Function("{ const x = 1; x++; }"))();
}, "incrementing block-scoped const throws TypeError");

checkThrows("const-redecl-errors", "TypeError", function () {
    (new Function("const x = 1; x += 2;"))();
}, "compound-assigning const throws TypeError");

checkThrows("const-redecl-errors", "TypeError", function () {
    (new Function("{ const x = 1; (function () { x = 2; })(); }"))();
}, "reassigning const from closure throws TypeError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("const x;");
}, "const without initializer throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("for (const x; false; ) {}");
}, "for (const x; ...) without initializer throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("{ let x = 1; let x = 2; }");
}, "duplicate let in same block throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("{ let x = 1; var x = 2; }");
}, "var redeclaring let in same block throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("{ var x = 1; let x = 2; }");
}, "let redeclaring var in same block throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("let x = 1; let x = 2;");
}, "duplicate top-level let throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("{ const x = 1; const x = 2; }");
}, "duplicate const in same block throws SyntaxError");

checkThrows("const-redecl-errors", "SyntaxError", function () {
    new Function("{ const x = 1; var x = 2; }");
}, "var redeclaring const in same block throws SyntaxError");

/* 3. Valid shadowing and uninitialized let */
(function () {
    var fn = new Function("let x = 1; { let x = 2; } return x;");
    check(fn() === 1, "let-shadowing", "inner block let shadows outer let cleanly");
})();

(function () {
    var fn = new Function("{ let x; return typeof x; }");
    check(fn() === "undefined", "let-uninit-after-decl", "let x; initializes x to undefined at declaration");
})();
