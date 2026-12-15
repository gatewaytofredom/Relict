/* ES2018+ RegExp lookbehind, named capture groups, d flag, and Unicode property escapes */

function check(id, cond, msg) {
    if (!cond) {
        print("FAIL [" + id + "]: " + msg);
        throw new Error("Assertion failed [" + id + "]: " + msg);
    }
    print("PASS [" + id + "]: " + msg);
}

/* 1. Positive and negative lookbehind */
(function () {
    var m1 = /(?<=a)b/.exec("ab");
    check("regexp-lookbehind", m1 !== null && m1[0] === "b" && m1.index === 1,
          "positive lookbehind /(?<=a)b/ matches 'ab' at index 1");

    var m2 = /(?<=a)b/.exec("cb");
    check("regexp-lookbehind", m2 === null,
          "positive lookbehind /(?<=a)b/ does not match 'cb'");

    var m3 = /(?<!a)b/.exec("ab cb");
    check("regexp-lookbehind", m3 !== null && m3[0] === "b" && m3.index === 4,
          "negative lookbehind /(?<!a)b/ skips 'ab' and matches 'cb'");

    var m4 = /(?<=\$)\d+/.exec("$42");
    check("regexp-lookbehind", m4 !== null && m4[0] === "42",
          "positive lookbehind /(?<=\\$)\\d+/ matches '$42'");

    var m5 = /(?<!\$)\d+/.exec("$42 99");
    check("regexp-lookbehind", m5 !== null && m5[0] === "2" && m5.index === 2,
          "negative lookbehind /(?<!\\$)\\d+/ matches '2' after '$4'");

    var m5b = /(?<!\$)\b\d+/.exec("$42 99");
    check("regexp-lookbehind", m5b !== null && m5b[0] === "99" && m5b.index === 4,
          "negative lookbehind /(?<!\\$)\\b\\d+/ matches '99'");

    var m6 = /(?<=(foo|bar))baz/.exec("barbaz");
    check("regexp-lookbehind", m6 !== null && m6[0] === "baz" && m6[1] === "bar",
          "lookbehind with alternation and capture group");

    var m7 = /(?<=a+)b/.exec("aaab");
    check("regexp-lookbehind", m7 !== null && m7[0] === "b" && m7.index === 3,
          "variable-length lookbehind /(?<=a+)b/ matches 'aaab'");
})();

/* 2. Named capture groups, match.groups, \k<name>, and replace $<name> */
(function () {
    var re = /(?<yr>\d{4})-(?<mo>\d{2})-(?<dy>\d{2})/;
    var m = re.exec("2026-12-15");
    check("regexp-named-groups",
          m !== null && m.groups && m.groups.yr === "2026" &&
          m.groups.mo === "12" && m.groups.dy === "15",
          "named capture groups populate match.groups");

    check("regexp-named-groups",
          Object.getPrototypeOf(m.groups) === null,
          "match.groups has null prototype");

    var mOpt = /(?<a>x)|(?<b>y)/.exec("y");
    check("regexp-named-groups",
          mOpt !== null && mOpt.groups && mOpt.groups.a === undefined &&
          mOpt.groups.b === "y",
          "unmatched named capture group is undefined in match.groups");

    var mBack = /(?<word>\w+)-\k<word>/.exec("foo-foo");
    check("regexp-named-groups",
          mBack !== null && mBack[0] === "foo-foo" && mBack.groups.word === "foo",
          "named backreference \\k<name> matches repeated word");

    var rep = "2026-12-15".replace(/(?<yr>\d{4})-(?<mo>\d{2})-(?<dy>\d{2})/,
                                   "$<dy>/$<mo>/$<yr>");
    check("regexp-named-groups", rep === "15/12/2026",
          "String.prototype.replace supports $<name> substitution");

    var noGroups = /(a)/.exec("a");
    check("regexp-named-groups", noGroups.groups === undefined,
          "regexp without named groups has match.groups === undefined");
})();

/* 3. Flag d (match.indices) and Unicode property escapes \p{...} / \P{...} */
(function () {
    var m = /(a)(b)/.exec("xab");
    check("regexp-d-and-unicode-prop", m.indices === undefined,
          "match.indices is undefined without /d flag");

    var md = /(?<first>a)(b)(c)?/d.exec("xab");
    check("regexp-d-and-unicode-prop",
          md !== null && md.indices &&
          md.indices[0][0] === 1 && md.indices[0][1] === 3 &&
          md.indices[1][0] === 1 && md.indices[1][1] === 2 &&
          md.indices[2][0] === 2 && md.indices[2][1] === 3 &&
          md.indices[3] === undefined &&
          md.indices.groups &&
          md.indices.groups.first[0] === 1 && md.indices.groups.first[1] === 2,
          "flag d populates match.indices and match.indices.groups");

    check("regexp-d-and-unicode-prop",
          /^\p{L}+$/u.test("h\u00E9llo") && !/^\p{L}+$/u.test("h\u00E9llo1"),
          "\\p{L} matches Unicode letters under /u");

    check("regexp-d-and-unicode-prop",
          /^\p{N}+$/u.test("12345") && /\P{N}/u.test("a"),
          "\\p{N} and \\P{N} match Unicode numbers and non-numbers under /u");

    check("regexp-d-and-unicode-prop",
          /^[\p{L}\p{N}_]+$/u.test("caf\u00E9_42") && !/^[\p{L}\p{N}_]+$/u.test("caf\u00E9!"),
          "\\p{...} works inside character classes under /u");

    check("regexp-d-and-unicode-prop",
          /\p{ASCII}+/u.test("abc") && !/^\p{ASCII}+$/u.test("\u00E9"),
          "\\p{ASCII} matches ASCII characters under /u");

    var threw = false;
    try {
        new RegExp("\\p{NoSuchProperty}", "u");
    } catch (e) {
        threw = (e instanceof SyntaxError);
    }
    check("regexp-d-and-unicode-prop", threw,
          "unknown Unicode property name throws SyntaxError under /u");
})();
