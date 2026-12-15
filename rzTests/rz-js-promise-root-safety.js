function check(id, cond, msg) {
    print((cond ? "PASS" : "FAIL") + " [" + id + "]: " + msg);
}

(function() {
    var i, p1, p2, p3, p4;
    var items = [];
    for (i = 0; i < 32; i++) {
        items.push(Promise.resolve(i));
    }
    p1 = Promise.all(items);
    p2 = Promise.allSettled(items);
    p3 = Promise.race(items);
    p4 = Promise.any(items);
    var pf = Promise.resolve(42).finally(function() { return 99; });
    check("promise-combinators-created",
          typeof p1 === "object" && typeof p2 === "object" &&
          typeof p3 === "object" && typeof p4 === "object" &&
          typeof pf === "object",
          "Promise combinators and finally rooted cleanly");
})();
