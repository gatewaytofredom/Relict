function check(id, cond, msg) {
    print((cond ? "PASS" : "FAIL") + " [" + id + "]: " + msg);
}

function gcChurn() {
    var i, a = [];
    for (i = 0; i < 2000; i++) {
        a.push({ k: i, s: "json-" + i });
    }
    return a.length;
}

(function() {
    var cases = ["", "   ", "\t\n", "{", "["];
    var i, ok = true;
    for (i = 0; i < cases.length; i++) {
        var threw = false;
        try {
            JSON.parse(cases[i]);
        } catch (e) {
            threw = true;
        }
        if (!threw) ok = false;
        gcChurn();
    }
    check("json-parse-empty-safe", ok, "JSON.parse on empty/invalid strings leaves no uninitialized root");
})();
