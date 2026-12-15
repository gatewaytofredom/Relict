function check(id, cond, msg) {
    print((cond ? "PASS" : "FAIL") + " [" + id + "]: " + msg);
}

(function() {
    function* g() { yield 1; return 2; }
    var inst = g();
    var proto = Object.getPrototypeOf(inst);

    var r1 = inst.next();
    var r2 = inst.next();
    check("gen-normal", r1.value === 1 && !r1.done && r2.value === 2 && r2.done,
          "normal generator next works");

    var threwNext = false, threwRet = false, threwThrow = false;
    var victim = { a: 0x414141, b: 0x424242 };
    try { proto.next.call(victim); } catch (e) { threwNext = (e instanceof TypeError); }
    try { proto.return.call(victim, 99); } catch (e) { threwRet = (e instanceof TypeError); }
    try { proto.throw.call(victim, new Error("x")); } catch (e) { threwThrow = (e instanceof TypeError); }

    check("gen-next-typecheck", threwNext, "Generator.prototype.next rejects non-generator receiver");
    check("gen-return-typecheck", threwRet, "Generator.prototype.return rejects non-generator receiver");
    check("gen-throw-typecheck", threwThrow, "Generator.prototype.throw rejects non-generator receiver");

    // Calling next() directly on Generator.prototype (NULL private) must not return uninitialized jsval
    var protoRes = proto.next();
    check("gen-proto-next-defined", protoRes && protoRes.done === true && protoRes.value === undefined,
          "Generator.prototype.next returns {value: undefined, done: true}");
})();
