#!/usr/bin/env python3
"""Unit tests for scripts/static_audit.py and scripts/relict_audit/ (stdlib unittest)."""

from __future__ import annotations

import os
import sys
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts"))

from relict_audit import compdb, layer_compiler, layer_cppcheck, layer_patterns, layer_tidy  # noqa: E402
from relict_audit import pipeline, scope, tools  # noqa: E402
from relict_audit.model import Finding, apply_suppressions  # noqa: E402
from relict_audit.srcscan import mask  # noqa: E402


def rules(text, path="netwerk/x.cpp", tier=1):
    return [(f.line, f.rule, f.severity) for f in layer_patterns.analyze_text(path, text, tier)]


def has(found, rule, line=None, severity=None):
    return any(r == rule and (line is None or ln == line) and (severity is None or sev == severity)
               for ln, r, sev in found)


class MaskTests(unittest.TestCase):
    def test_comments_and_strings_are_blanked_but_quotes_kept(self):
        src = 'a = "strcpy(x, y)"; /* strcpy(a, b) */ // gets(c)\nb;'
        m = mask(src)
        self.assertEqual(len(m), len(src))
        self.assertNotIn("strcpy", m)
        self.assertNotIn("gets", m)
        self.assertIn('"', m)
        self.assertEqual(m.count("\n"), 1)

    def test_rules_ignore_code_in_comments_and_strings(self):
        found = rules('void f(char *b) {\n  /* strcpy(b, user); */\n  puts("sprintf(b, s)");\n}\n')
        self.assertEqual(found, [])


class PatternRuleTests(unittest.TestCase):
    def test_unbounded_copy_severity_by_source(self):
        found = rules('void f(char *u) {\n char b[8];\n strcpy(b, u);\n strcpy(b, "ok");\n'
                      ' sprintf(b, "%d", 1);\n sprintf(b, "%s", u);\n gets(b);\n}\n')
        self.assertTrue(has(found, "relict-unbounded-copy", 3, "high"))
        self.assertTrue(has(found, "relict-unbounded-copy", 4, "low"))
        self.assertTrue(has(found, "relict-unbounded-copy", 5, "low"))
        self.assertTrue(has(found, "relict-unbounded-copy", 6, "high"))
        self.assertTrue(has(found, "relict-unbounded-copy", 7, "critical"))

    def test_declarations_definitions_and_members_are_not_calls(self):
        found = rules('char *strcpy(char *, const char *);\n'
                      'PR_IMPLEMENT(char *) PL_strcpy(char *d, const char *s) { return d; }\n'
                      'void g(Obj o, char *b, char *u) { o.strcpy(b, u); o->sprintf(b, u); }\n')
        self.assertEqual([r for r in found if r[1] == "relict-unbounded-copy"], [])

    def test_format_nonliteral_and_wrapper_forwarding(self):
        found = rules('void Log(const char *fmt, ...) {\n va_list ap;\n vfprintf(stderr, fmt, ap);\n}\n'
                      'void W(const char *fmt, ...) {\n printf(fmt);\n}\n'
                      'void f(const char *msg, char *o) {\n printf(msg);\n PR_snprintf(o, 9, msg);\n'
                      ' printf("%s", msg);\n JS_ReportError(cx, msg);\n}\n')
        self.assertFalse(has(found, "relict-format-nonliteral", 3))
        self.assertTrue(has(found, "relict-format-nonliteral", 6, "low"))
        self.assertTrue(has(found, "relict-format-nonliteral", 9, "high"))
        self.assertTrue(has(found, "relict-format-nonliteral", 10, "high"))
        self.assertFalse(has(found, "relict-format-nonliteral", 11))
        self.assertTrue(has(found, "relict-format-nonliteral", 12, "high"))

    def test_alloc_size_overflow_and_guards(self):
        found = rules('void f(PRUint32 n, PRUint32 m, PRUint32 w) {\n'
                      ' char *a = (char *) malloc(n * m);\n'
                      ' char *b = (char *) PR_Malloc(w * sizeof(PRUnichar));\n'
                      ' if (n > PR_UINT32_MAX / m) return;\n'
                      ' char *c = (char *) PR_Malloc(n * m);\n'
                      ' char *d = (char *) malloc(strlen(s) + 1);\n'
                      ' PRUnichar *e = new PRUnichar[n * m];\n'
                      ' x = (y << 8) | z;\n char *g = (char *) malloc(y * z);\n}\n')
        self.assertTrue(has(found, "relict-alloc-size-overflow", 2, "high"))
        self.assertTrue(has(found, "relict-alloc-size-overflow", 3, "medium"))
        self.assertFalse(has(found, "relict-alloc-size-overflow", 5))
        self.assertFalse(has(found, "relict-alloc-size-overflow", 6))
        self.assertFalse(has(found, "relict-alloc-size-overflow", 7))  # guarded by line 4
        # a shift operator is not a comparison guard
        self.assertTrue(has(found, "relict-alloc-size-overflow", 9, "high"))

    def test_memop_lengths(self):
        found = rules('void f(char *d, const char *s, PRInt32 len, PRInt32 ok, PRUint32 a, PRUint32 b) {\n'
                      ' if (len > 64) return;\n memcpy(d, s, len);\n'
                      ' if (ok < 0 || ok > 64) return;\n memcpy(d, s, ok);\n'
                      ' memcpy(d, s, a - b);\n if (a >= b) memcpy(d, s, a - b);\n}\n')
        self.assertTrue(has(found, "relict-memop-length", 3, "high"))
        self.assertFalse(has(found, "relict-memop-length", 5))
        self.assertTrue(has(found, "relict-memop-length", 6, "medium"))
        self.assertFalse(has(found, "relict-memop-length", 7))

    def test_unchecked_alloc_only_when_used_before_check(self):
        found = rules('char *f(PRUint32 n) {\n char *p = (char *) PR_Malloc(n);\n p[0] = 0;\n'
                      ' char *q = (char *) PR_Malloc(n);\n if (!q) return 0;\n q[0] = 0;\n'
                      ' char *r = (char *) malloc(n);\n return r;\n}\n')
        self.assertTrue(has(found, "relict-unchecked-alloc", 2, "high"))
        self.assertFalse(has(found, "relict-unchecked-alloc", 4))
        self.assertFalse(has(found, "relict-unchecked-alloc", 7))

    def test_lifetime_rules(self):
        found = rules('void f(Rec *keep) {\n Rec *r = (Rec *) malloc(8);\n free(r);\n r->len = 1;\n'
                      ' char *b = (char *) malloc(8);\n free(b);\n b = 0;\n free(b);\n'
                      ' char *c = (char *) malloc(8);\n PR_Free(c);\n PR_Free(c);\n'
                      ' Obj *o = new Obj();\n delete o;\n o->x = 1;\n'
                      ' NS_RELEASE(mFoo);\n mFoo->Bar();\n}\n')
        self.assertTrue(has(found, "relict-use-after-free", 4, "high"))
        self.assertFalse(has(found, "relict-double-free", 8))
        self.assertTrue(has(found, "relict-double-free", 11, "high"))
        self.assertTrue(has(found, "relict-use-after-free", 14, "high"))
        self.assertTrue(has(found, "relict-use-after-release", 16, "medium"))

    def test_free_on_success_path_then_fail_label_is_not_double_free(self):
        found = rules('int f(void) {\n char *a = (char *) malloc(8);\n if (!a) goto fail;\n'
                      ' free(a);\n return 1;\n fail:\n free(a);\n return 0;\n}\n'
                      'int g(void) {\n char *b = (char *) malloc(8);\n free(b);\n'
                      ' if (x) return 1;\n free(b);\n return 0;\n}\n')
        self.assertFalse(has(found, "relict-double-free", 7))
        self.assertTrue(has(found, "relict-double-free", 14, "high"))

    def test_release_respects_refcount_balance_and_borrowed_params(self):
        found = rules('void f(nsISupports *aBorrowed) {\n aBorrowed->Release();\n aBorrowed->AddRef();\n'
                      ' nsISupports *raw = aBorrowed;\n raw->AddRef();\n raw->AddRef();\n'
                      ' raw->Release();\n raw->Release();\n'
                      ' Obj *o = new Obj();\n NS_ADDREF(o);\n o->Release();\n o->mValue = 1;\n}\n')
        self.assertFalse(has(found, "relict-use-after-free", 3))
        self.assertFalse(has(found, "relict-use-after-free", 8))
        self.assertTrue(has(found, "relict-use-after-free", 12, "high"))

    def test_dangling_get_and_alloca_and_scanf(self):
        found = rules('void f(const nsAString &v, PRUint32 n, const char *l) {\n'
                      ' const char *s = NS_ConvertUTF16toUTF8(v).get();\n'
                      ' NS_ConvertUTF16toUTF8 keep(v);\n const char *t = keep.get();\n'
                      ' char *a = (char *) alloca(n);\n char *k = (char *) alloca(16);\n'
                      ' char nm[8];\n sscanf(l, "%s", nm);\n sscanf(l, "%7s", nm);\n}\n')
        self.assertTrue(has(found, "relict-dangling-get", 2, "high"))
        self.assertFalse(has(found, "relict-dangling-get", 4))
        self.assertTrue(has(found, "relict-alloca-variable", 5, "high"))
        self.assertFalse(has(found, "relict-alloca-variable", 6))
        self.assertTrue(has(found, "relict-scanf-unbounded", 8, "high"))
        self.assertFalse(has(found, "relict-scanf-unbounded", 9))

    def test_js_unrooted_same_kind_and_rooted_variants(self):
        bad = rules('JSString *f(JSContext *cx) {\n JSString *a;\n JSString *b;\n'
                    ' a = JS_NewStringCopyZ(cx, "a");\n b = JS_NewStringCopyZ(cx, "b");\n'
                    ' return JS_ConcatStrings(cx, a, b);\n}\n', path="js/src/x.c")
        self.assertTrue(has(bad, "relict-js-unrooted", 5, "high"))
        good = rules('JSString *f(JSContext *cx, jsval *vp) {\n JSString *a;\n JSString *b;\n'
                     ' a = JS_NewStringCopyZ(cx, "a");\n *vp = STRING_TO_JSVAL(a);\n'
                     ' b = JS_NewStringCopyZ(cx, "b");\n return JS_ConcatStrings(cx, a, b);\n}\n',
                     path="js/src/x.c")
        self.assertFalse(has(good, "relict-js-unrooted"))

    def test_js_unrooted_across_script_but_define_is_medium(self):
        found = rules('JSBool f(JSContext *cx, JSObject *src, jsval *rval) {\n JSObject *arr;\n jsval v;\n'
                      ' arr = JS_NewArrayObject(cx, 0, NULL);\n if (!arr) return JS_FALSE;\n'
                      ' if (!JS_GetElement(cx, src, 0, &v)) return JS_FALSE;\n'
                      ' if (!JS_SetElement(cx, arr, 0, &v)) return JS_FALSE;\n'
                      ' *rval = OBJECT_TO_JSVAL(arr);\n return JS_TRUE;\n}\n'
                      'JSBool g(JSContext *cx, JSObject *o) {\n JSString *s;\n'
                      ' s = JS_NewStringCopyZ(cx, "x");\n'
                      ' JS_DefineProperty(cx, o, "k", STRING_TO_JSVAL(s), NULL, NULL, 0);\n'
                      ' return s != NULL;\n}\n', path="js/src/x.c")
        self.assertTrue(has(found, "relict-js-unrooted", 6, "high"))   # getter can run script
        self.assertTrue(has(found, "relict-js-unrooted", 14, "medium"))

    def test_js_root_leak_and_layout(self):
        found = rules('JSBool f(JSContext *cx, JSObject *o) {\n jsval key, val;\n jsval two[2];\n'
                      ' JSTempValueRooter tvr, tvr2;\n JS_PUSH_TEMP_ROOT(cx, 2, &key, &tvr);\n'
                      ' if (!JS_GetElement(cx, o, 0, &key))\n  return JS_FALSE;\n'
                      ' if (!JS_GetElement(cx, o, 1, &val)) {\n  JS_POP_TEMP_ROOT(cx, &tvr);\n'
                      '  return JS_FALSE;\n }\n JS_POP_TEMP_ROOT(cx, &tvr);\n'
                      ' JS_PUSH_TEMP_ROOT(cx, 2, two, &tvr2);\n'
                      ' if (!JS_GetElement(cx, o, 2, &two[0])) goto out;\n'
                      ' out:\n JS_POP_TEMP_ROOT(cx, &tvr2);\n return JS_TRUE;\n}\n', path="js/src/x.c")
        self.assertTrue(has(found, "relict-js-root-layout", 5, "high"))
        self.assertTrue(has(found, "relict-js-root-leak", 7, "high"))
        self.assertFalse(has(found, "relict-js-root-leak", 10))
        self.assertFalse(has(found, "relict-js-root-layout", 13))
        self.assertFalse(has(found, "relict-js-root-leak", 17))

    def test_js_unrooted_recognizes_temp_root_array_and_auto_root(self):
        rooted = rules('JSBool f(JSContext *cx, JSObject *src) {\n jsval roots[2];\n JSTempValueRooter tvr;\n'
                       ' JSObject *a = JS_NewArrayObject(cx, 0, NULL);\n roots[0] = OBJECT_TO_JSVAL(a);\n'
                       ' JS_PUSH_TEMP_ROOT(cx, 2, roots, &tvr);\n JS_GetElement(cx, src, 0, &roots[1]);\n'
                       ' JS_POP_TEMP_ROOT(cx, &tvr);\n return a != NULL;\n}\n', path="js/src/x.c")
        self.assertFalse(has(rooted, "relict-js-unrooted"))
        unpushed = rules('JSBool f(JSContext *cx, JSObject *src) {\n jsval roots[2];\n'
                         ' JSObject *a = JS_NewArrayObject(cx, 0, NULL);\n roots[0] = OBJECT_TO_JSVAL(a);\n'
                         ' JS_GetElement(cx, src, 0, &roots[1]);\n return a != NULL;\n}\n', path="js/src/x.c")
        self.assertTrue(has(unpushed, "relict-js-unrooted", 5, "high"))
        autoroot = rules('void f(JSContext *cx) {\n JSObject *a = JS_NewArrayObject(cx, 0, NULL);\n'
                         ' nsAutoGCRoot root(&a, &rv);\n JS_NewObject(cx, NULL, NULL, NULL);\n'
                         ' use(a);\n}\n', path="content/canvas/src/x.cpp")
        self.assertFalse(has(autoroot, "relict-js-unrooted"))

    def test_js_private_typecheck(self):
        bad = rules('static JSBool gen_send(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval) {\n'
                    ' JSGenerator *gen = (JSGenerator *)JS_GetPrivate(cx, obj);\n'
                    ' if (!JS_InstanceOf(cx, obj, &js_GeneratorClass, argv)) return JS_FALSE;\n'
                    ' return gen != NULL;\n}\n', path="js/src/jsiter.c")
        self.assertTrue(has(bad, "relict-js-private-typecheck", 2, "high"))
        good = rules('static JSBool gen_send(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval) {\n'
                     ' if (!JS_InstanceOf(cx, obj, &js_GeneratorClass, argv)) return JS_FALSE;\n'
                     ' JSGenerator *gen = (JSGenerator *)JS_GetPrivate(cx, obj);\n'
                     ' return gen != NULL;\n}\n', path="js/src/jsiter.c")
        self.assertFalse(has(good, "relict-js-private-typecheck"))

    def test_unchecked_io_only_in_tier1(self):
        src = 'void f(PRFileDesc *fd, char *b) {\n PR_Read(fd, b, 10);\n (void) PR_Read(fd, b, 10);\n}\n'
        self.assertTrue(has(rules(src, tier=1), "relict-unchecked-io", 2))
        self.assertFalse(has(rules(src, tier=1), "relict-unchecked-io", 3))
        self.assertFalse(has(rules(src, tier=2), "relict-unchecked-io"))


class RootingIdiomTests(unittest.TestCase):
    def test_cppcheck_autovariables_on_push_temp_root_is_downgraded(self):
        text = "x;\n  JS_PUSH_TEMP_ROOT(cx, 1, &v, &tvr);\n  *p = &local;\n"
        a = Finding("C", "cppcheck", "autoVariables", "high", "js/src/a.c", 2, "m")
        b = Finding("C", "cppcheck", "autoVariables", "high", "js/src/a.c", 3, "m")
        pipeline._rooting_idiom([a, b], lambda p: text)
        self.assertEqual((a.severity, b.severity), ("low", "high"))
        self.assertIn("relict-js-root-leak", a.extra["downgraded"])


class SuppressionTests(unittest.TestCase):
    def _finding(self, rule, line):
        return Finding(layer="D", tool="relict-patterns", rule=rule, severity="high", path="a.c",
                       line=line, message="m")

    def test_blanket_suppressions_are_findings(self):
        found = rules('int f() { return 0; } // NOLINT\n#pragma warning(disable: 4996)\n'
                      '#pragma GCC diagnostic ignored "-Wformat-security"\n/* cppcheck-suppress nullPointer */\n')
        self.assertEqual(sum(1 for r in found if r[1] == "relict-suppression-blanket"), 4)

    def test_exact_rule_with_justification_suppresses(self):
        text = ("x;\n/* relict-audit-allow(relict-unbounded-copy): source is a 4-byte literal checked above */\n"
                "strcpy(a, b);\n")
        f = self._finding("relict-unbounded-copy", 3)
        problems = apply_suppressions([f], lambda p: text)
        self.assertTrue(f.suppressed)
        self.assertEqual(problems, [])

    def test_missing_justification_or_wildcard_is_rejected(self):
        text = ("strcpy(a, b); /* relict-audit-allow(relict-unbounded-copy) */\n"
                "strcpy(a, b); /* relict-audit-allow(*): looks fine to me, honestly */\n"
                "strcpy(a, b); /* relict-audit-allow(other-rule): this justification is long */\n")
        fs = [self._finding("relict-unbounded-copy", n) for n in (1, 2, 3)]
        problems = apply_suppressions(fs, lambda p: text)
        self.assertFalse(any(f.suppressed for f in fs))
        self.assertEqual(sorted(p.line for p in problems), [1, 2])
        self.assertTrue(all(p.rule == "relict-suppression-invalid" for p in problems))


class ScopeTests(unittest.TestCase):
    def test_parse_diff_lines(self):
        diff = ("diff --git a/x.c b/x.c\n--- a/x.c\n+++ b/x.c\n@@ -1,0 +2,3 @@\n+a\n+b\n+c\n"
                "@@ -10 +14 @@\n-x\n+y\n@@ -20,2 +23,0 @@\n-gone\n-gone\n"
                "diff --git a/old.h b/old.h\n--- a/old.h\n+++ /dev/null\n@@ -1 +0,0 @@\n-x\n")
        lines = scope.parse_diff_lines(diff)
        self.assertEqual(lines, {"x.c": {2, 3, 4, 14}})

    def test_line_scope_and_file_scope(self):
        s = scope.Scope("lines", {"a.c": {3}, "b.c": scope.ALL_LINES})
        self.assertTrue(s.in_scope("a.c", 3))
        self.assertFalse(s.in_scope("a.c", 4))
        self.assertTrue(s.in_scope("b.c", 999))
        self.assertFalse(s.in_scope("c.c", 1))

    def test_canary_dir_is_classified(self):
        cfg = scope.load_config(REPO)
        self.assertEqual(scope.classify(cfg["canary_dir"] + "/x.c", cfg)[1], "canary")
        self.assertEqual(scope.classify("netwerk/protocol/http/src/a.cpp", cfg)[0], 1)
        self.assertEqual(scope.classify("fuzz/a.cpp", cfg), (3, "test-harness"))
        self.assertEqual(scope.classify("modules/brotli/src/dec/decode.c", cfg)[1], "vendored")


class CompdbTests(unittest.TestCase):
    def _tree(self, top, obj):
        t = compdb.ObjTree.__new__(compdb.ObjTree)
        t.path, t.platform, t.topsrcdir = obj, "linux", top
        return t

    def test_normalize_args_drops_outputs_and_rewrites_paths(self):
        with tempfile.TemporaryDirectory() as d:
            top, repo = os.path.join(d, "main"), os.path.join(d, "wt")
            obj = os.path.join(top, "obj")
            rw = compdb.Rewriter(repo, self._tree(top, obj), os.path.join(d, "shadow"))
            toks = ["ccache", "c++", "-o", "a.o", "-c", "-I" + top + "/layout/style", "-include",
                    top + "/config/gcc_hidden.h", "-Wp,-MD,.deps/a.pp", "-pipe", "-DX=1",
                    top + "/layout/style/a.cpp"]
            args, src = compdb.normalize_args(toks, obj + "/layout/style", rw)
            self.assertEqual(src, repo + "/layout/style/a.cpp")
            self.assertEqual(args[0], "c++")
            self.assertIn("-I" + repo + "/layout/style", args)
            self.assertIn(repo + "/config/gcc_hidden.h", args)
            for gone in ("-o", "a.o", "-c", "-pipe", "-Wp,-MD,.deps/a.pp", "ccache"):
                self.assertNotIn(gone, args)

    def test_clang_args_drop_visibility_include_and_target_win32(self):
        tu = compdb.TU("x/a.cpp", "win32", "/o", ["i686-w64-mingw32-g++", "-include", "/s/config/gcc_hidden.h",
                                                  "-fno-lifetime-dse", "-Werror", "-DA"], "/s/x/a.cpp", "make-dryrun")
        a = compdb.clang_args(tu)
        self.assertEqual(a[:2], ["clang++", "--target=i686-w64-mingw32"])
        self.assertNotIn("-include", a)
        self.assertNotIn("-fno-lifetime-dse", a)
        self.assertNotIn("-Werror", a)
        self.assertIn("-DA", a)


class ToolOutputTests(unittest.TestCase):
    def setUp(self):
        self.tu = compdb.TU("a/b.c", "linux", "/w", ["gcc"], "/w/a/b.c", "make-dryrun")
        self.mapper = lambda p, cwd="": p

    def test_gcc_werror_is_a_finding_and_plain_error_is_a_parse_failure(self):
        out = ("a/b.c:3:5: error: format not a string literal and no format arguments [-Werror=format-security]\n"
               "a/b.c:9:1: warning: array subscript 16 is outside array bounds [-Warray-bounds=]\n"
               "a/b.c:10:1: warning: unused variable [-Wunused-variable]\n"
               "a/b.c:12:3: error: expected ';' before '}' token\n")
        f, errs = layer_compiler.parse_output(out, self.tu, self.mapper)
        self.assertEqual(sorted(x.rule for x in f), ["Warray-bounds", "Wformat-security"])
        self.assertEqual(len(errs), 1)

    def test_cppcheck_parse_failures_and_noise(self):
        out = ("a/b.c\t5\t1\terror\tdoubleFree\tMemory freed twice.\n"
               "a/b.c\t6\t1\twarning\tduplInheritedMember\tnoise\n"
               "a/b.c\t7\t1\terror\tsyntaxError\tsyntax error\n")
        f, errs = layer_cppcheck.parse_output(out, self.tu, self.mapper)
        self.assertEqual([(x.rule, x.severity) for x in f], [("doubleFree", "high")])
        self.assertEqual(len(errs), 1)

    def test_tidy_aliases_and_errors(self):
        out = ("a/b.c:2:3: warning: 'signed char' to 'int' [bugprone-signed-char-misuse,cert-str34-c]\n"
               "a/b.c:4:1: error: unknown type name 'Foo' [clang-diagnostic-error]\n"
               "a/b.c:5:1: warning: Use of memory after it is freed [clang-analyzer-unix.Malloc]\n")
        f, errs = layer_tidy.parse_output(out, self.tu, self.mapper, "clang-tidy")
        self.assertEqual([x.rule for x in f], ["bugprone-signed-char-misuse", "clang-analyzer-unix.Malloc"])
        self.assertEqual(f[0].extra.get("aliases"), ["cert-str34-c"])
        self.assertEqual(f[1].severity, "high")
        self.assertEqual(len(errs), 1)


class NotRunTests(unittest.TestCase):
    def test_missing_tools_report_not_run(self):
        tu = compdb.TU("a.c", "linux", "/", ["gcc"], "/a.c", "make-dryrun")
        none = tools.Tool("x", "")
        f, st = layer_cppcheck.run_layer([tu], none, "", lambda p, c="": p, 1, 5, 0, lambda m: None)
        self.assertEqual(st["status"], "NOT RUN")
        f, st = layer_tidy.run_layer([tu], {}, none, none, lambda p, c="": p, 1, 5, 0, lambda m: None)
        self.assertEqual(st["status"], "NOT RUN")


class GatingTests(unittest.TestCase):
    def test_only_in_scope_unsuppressed_findings_at_threshold_gate(self):
        cfg = scope.load_config(REPO)
        s = scope.Scope("lines", {"netwerk/a.c": {5}})
        fs = [Finding("D", "t", "r1", "high", "netwerk/a.c", 5, "m"),
              Finding("D", "t", "r2", "medium", "netwerk/a.c", 5, "m"),
              Finding("D", "t", "r3", "high", "netwerk/a.c", 6, "m"),
              Finding("D", "t", "r4", "high", "upstream/b.h", 1, "m")]
        kept, dropped = pipeline.postprocess(REPO, cfg, s, fs, "high")
        self.assertEqual(dropped, 1)
        self.assertEqual({f.rule: f.gating for f in kept}, {"r1": True, "r2": False, "r3": False})


@unittest.skipUnless(compdb.find_objtrees(REPO).get("linux") and tools.find_clang(),
                     "needs a configured obj-linux-release and clang")
class CanaryEndToEndTest(unittest.TestCase):
    def test_canary_detects_every_planted_bug(self):
        from relict_audit import canary
        cfg = scope.load_config(REPO)
        with tempfile.TemporaryDirectory() as out:
            opts = pipeline.Options(out=out, jobs=4, timeout=600, mem_mb=4096)
            ok, lines, _ = canary.run(REPO, cfg, opts, lambda m: None, ["linux"])
        self.assertTrue(ok, "\n".join(lines))


if __name__ == "__main__":
    unittest.main()
