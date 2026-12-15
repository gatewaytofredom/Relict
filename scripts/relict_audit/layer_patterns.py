"""Layer D: deterministic, parser-resilient RCE pattern rules for archaic C/C++.

Rules (ids are what relict-audit-allow must name):
  relict-unbounded-copy        gets/strcpy/strcat/sprintf/vsprintf/lstrcpy/wsprintf...
  relict-scanf-unbounded       scanf family with %s or %[ and no field width
  relict-format-nonliteral     printf family (incl. NSPR, JS_ReportError) with a non-literal format
  relict-alloc-size-overflow   allocation size built with unguarded * , << or +
  relict-memop-length          memcpy/memmove/memset/strncpy length that is signed or a subtraction
  relict-alloca-variable       alloca with a non-constant size
  relict-unchecked-alloc       allocation result dereferenced before any NULL check
  relict-unchecked-io          read/recv result discarded in parser, network and decoder code
  relict-use-after-free        pointer used after free/delete/Release without reassignment
  relict-double-free           pointer freed twice without reassignment
  relict-use-after-release     pointer used after NS_RELEASE/NS_IF_RELEASE (nulled: crash)
  relict-dangling-get          raw pointer kept from .get() of a temporary string or smart pointer
  relict-js-unrooted           GC thing in an unrooted local across a same-kind GC allocation
  relict-js-private-typecheck  JSNative calls JS_GetPrivate(cx, obj) before checking JSClass
  relict-suppression-blanket   NOLINT, cppcheck-suppress, or compiler warning pragmas added
"""

from __future__ import annotations

import re
import time

from .model import Finding
from .srcscan import Source, identifiers, is_constant_ident, is_literal, literal_text

WINDOW_LINES = 25

# ----------------------------------------------------------------- tables
UNBOUNDED_COPY = {"strcpy", "strcat", "wcscpy", "wcscat", "lstrcpy", "lstrcpyA", "lstrcpyW",
                  "lstrcat", "lstrcatA", "lstrcatW", "_tcscpy", "_tcscat", "_mbscpy", "_mbscat",
                  "StrCpy", "StrCpyW", "StrCat", "StrCatW", "PL_strcpy", "PL_strcat"}
UNBOUNDED_PRINTF = {"sprintf": 1, "vsprintf": 1, "wsprintf": 1, "wsprintfA": 1, "wsprintfW": 1,
                    "wvsprintf": 1, "wvsprintfA": 1, "wvsprintfW": 1, "swprintf": 1, "_stprintf": 1}
FORMAT_FUNCS = {
    "printf": 0, "vprintf": 0, "wprintf": 0, "fprintf": 1, "vfprintf": 1, "fwprintf": 1,
    "sprintf": 1, "vsprintf": 1, "snprintf": 2, "_snprintf": 2, "vsnprintf": 2, "_vsnprintf": 2,
    "_snwprintf": 2, "swprintf": 1, "syslog": 1, "wsprintf": 1, "wsprintfA": 1, "wsprintfW": 1,
    "wvsprintf": 1, "wvsprintfA": 1, "wvsprintfW": 1, "PR_snprintf": 2, "PR_smprintf": 0,
    "PR_sprintf_append": 1, "PR_vsnprintf": 2, "PR_vsmprintf": 0, "PR_vsprintf_append": 1,
    "PR_fprintf": 1, "PR_LogPrint": 0, "JS_ReportError": 1, "JS_ReportWarning": 1,
    "nsTextFormatter::snprintf": 2, "nsTextFormatter::smprintf": 0, "nsTextFormatter::ssprintf": 1,
    "nsTextFormatter::vsnprintf": 2, "nsTextFormatter::vsmprintf": 0,
}
SCANF_FUNCS = {"scanf": 0, "fscanf": 1, "sscanf": 1, "swscanf": 1, "vscanf": 0, "vsscanf": 1,
               "vfscanf": 1, "PR_sscanf": 1}
# allocator -> size argument indexes
ALLOC_SIZE = {
    "malloc": (0,), "realloc": (1,), "calloc": (0, 1), "PR_Malloc": (0,), "PR_MALLOC": (0,),
    "PR_Calloc": (0, 1), "PR_CALLOC": (0,), "PR_Realloc": (1,), "PR_REALLOC": (1,),
    "nsMemory::Alloc": (0,), "nsMemory::Realloc": (1,), "NS_Alloc": (0,), "NS_Realloc": (1,),
    "JS_malloc": (1,), "JS_realloc": (2,), "HeapAlloc": (2,), "HeapReAlloc": (3,),
    "LocalAlloc": (1,), "GlobalAlloc": (1,), "VirtualAlloc": (1,), "CoTaskMemAlloc": (0,),
    "PL_ArenaAllocate": (1,), "PL_ARENA_ALLOCATE": (2,), "JS_ARENA_ALLOCATE": (2,),
    "JS_ARENA_ALLOCATE_CAST": (3,), "JS_ARENA_ALLOCATE_TYPE": (2,),
}
NULL_RETURNING_ALLOC = {"malloc", "calloc", "realloc", "PR_Malloc", "PR_MALLOC", "PR_Calloc",
                        "PR_CALLOC", "PR_Realloc", "PR_REALLOC", "PR_NEW", "PR_NEWZAP",
                        "nsMemory::Alloc", "nsMemory::Realloc", "NS_Alloc", "NS_Realloc",
                        "JS_malloc", "JS_realloc", "PL_strdup", "PL_strndup", "strdup", "_strdup",
                        "ToNewCString", "ToNewUnicode", "ToNewUTF8String", "PR_smprintf",
                        "HeapAlloc", "LocalAlloc", "GlobalAlloc"}
MEMOPS = {"memcpy": 2, "memmove": 2, "memset": 2, "strncpy": 2, "strncat": 2, "wcsncpy": 2,
          "CopyMemory": 2, "MoveMemory": 2, "RtlCopyMemory": 2, "RtlMoveMemory": 2, "PL_strncpyz": 2}
ALLOCA = {"alloca", "_alloca", "__builtin_alloca"}
FREES = {"free": 0, "PR_Free": 0, "PR_FREEIF": 0, "PR_DELETE": 0, "nsMemory::Free": 0, "NS_Free": 0,
         "JS_free": 1, "PL_strfree": 0, "PR_smprintf_free": 0, "HeapFree": 2, "LocalFree": 0,
         "GlobalFree": 0}
NULLING_FREES = {"PR_FREEIF", "PR_DELETE"}
READ_FUNCS = {"fread", "read", "recv", "recvfrom", "PR_Read", "PR_Recv", "PR_RecvFrom",
              "ReadFile", "fgets", "_read"}
SIGNED_TYPES = r"(?:signed\s+)?(?:int|long|short|char|PRInt8|PRInt16|PRInt32|PRInt64|PRIntn|jsint|int32|int16|int8|ssize_t|PRIntervalTime_signed)"
TEMP_STRINGS = ("NS_ConvertUTF16toUTF8", "NS_ConvertUTF8toUTF16", "NS_LossyConvertUTF16toASCII",
                "NS_ConvertASCIItoUTF16", "NS_LossyConvertUCS2toASCII", "NS_ConvertUCS2toUTF8",
                "NS_ConvertASCIItoUCS2", "NS_ConvertUTF8toUCS2", "nsCAutoString", "nsAutoString",
                "nsCString", "nsString", "nsXPIDLCString", "nsXPIDLString", "PromiseFlatCString",
                "PromiseFlatString", "NS_LITERAL_STRING_TEMP")

# GC allocators by kind (SpiderMonkey 1.7/1.8 era). Newborn roots protect only the
# most recent allocation of each kind, so a same-kind allocation is the hazard.
GC_ALLOC = {
    "string": {"js_NewString", "js_NewStringCopyN", "js_NewStringCopyZ", "js_NewDependentString",
               "js_ConcatStrings", "js_ValueToString", "js_NumberToString", "js_ValueToSource",
               "JS_NewString", "JS_NewStringCopyN", "JS_NewStringCopyZ", "JS_NewUCString",
               "JS_NewUCStringCopyN", "JS_NewUCStringCopyZ", "JS_ValueToString", "JS_NewDependentString",
               "JS_ConcatStrings", "js_toLowerCase", "js_toUpperCase", "js_QuoteString"},
    "object": {"js_NewObject", "js_ConstructObject", "js_NewArrayObject", "js_NewFunction",
               "js_NewScriptObject", "js_NewRegExpObject", "js_CloneFunctionObject",
               "js_NewBlockObject", "js_NewWithObject", "js_CloneBlockObject", "JS_NewObject",
               "JS_NewArrayObject", "JS_ConstructObject", "JS_ConstructObjectWithArguments",
               "JS_NewFunction", "JS_CloneFunctionObject", "JS_DefineObject", "js_ValueToNonNullObject"},
    "double": {"js_NewDouble", "JS_NewDouble"},
}
GC_ANY = {"js_Invoke", "js_InternalInvoke", "js_InternalCall", "js_InternalGetOrSet",
          "JS_CallFunction", "JS_CallFunctionName", "JS_CallFunctionValue", "js_TryMethod",
          "js_TryValueOf", "js_GC", "JS_GC", "JS_MaybeGC", "js_Execute", "JS_EvaluateScript",
          "JS_EvaluateUCScript", "OBJ_GET_PROPERTY", "OBJ_SET_PROPERTY", "OBJ_DEFINE_PROPERTY",
          "JS_GetProperty", "JS_SetProperty", "JS_DefineProperty", "JS_GetUCProperty",
          "JS_SetUCProperty", "js_GetProperty", "js_SetProperty", "js_DefineProperty",
          "js_DefineNativeProperty", "JS_ConvertValue", "js_ValueToNumber", "js_ValueToECMAInt32",
          "js_ValueToECMAUint32", "JS_ValueToNumber", "js_DefaultValue"}
# Calls that can run arbitrary script (getters, setters, valueOf/toString, resolve hooks,
# user callbacks). Script can allocate any GC thing, replacing every newborn root, so an
# unrooted local across one of these is a definite hazard (high), like a same-kind allocation.
# Defining a property never consults prototype setters, so it runs no script; it can
# still GC while atomizing the name, which is only a hazard for a fresh GC-thing value.
DEFINES = {"OBJ_DEFINE_PROPERTY", "JS_DefineProperty", "js_DefineProperty",
           "js_DefineNativeProperty", "JS_DefineElement", "JS_DefineUCProperty"}
RUNS_SCRIPT = (GC_ANY - {"js_GC", "JS_GC", "JS_MaybeGC"} - DEFINES) | {
    "JS_GetElement", "JS_SetElement", "JS_DeleteElement", "JS_DeleteProperty",
    "JS_LookupProperty", "JS_HasProperty", "js_LookupProperty", "OBJ_LOOKUP_PROPERTY",
    "OBJ_DELETE_PROPERTY", "js_DeleteProperty", "js_GetLengthProperty", "js_SetLengthProperty",
    "JS_GetArrayLength", "JS_ValueToId", "js_ValueToObject", "JS_ValueToObject", "js_ValueToString",
    "JS_ValueToString", "js_ValueToSource", "JS_ValueToECMAInt32", "JS_ValueToECMAUint32",
    "JS_ValueToInt32", "JS_ValueToUint16", "js_ValueToStringId", "js_CallIteratorNext",
    "js_GetMethod", "JS_CallFunctionValue"}
GC_ANY = GC_ANY | RUNS_SCRIPT | DEFINES

ROOT_MARKERS = (r"\*\s*vp\s*=", r"\*\s*rval\s*=", r"\bvp\s*\[[^\]]*\]\s*=", r"\bargv\s*\[[^\]]*\]\s*=",
                r"\bsp\s*\[[^\]]*\]\s*=", r"\bregs\.sp\s*\[[^\]]*\]\s*=", r"\*\s*(?:regs\.)?sp\s*\+\+\s*=",
                r"\bSTORE_OPND\b", r"\bPUSH_OPND\b",
                r"JS_PUSH_\w*TEMP_ROOT\w*\s*\(", r"\bjs_AddRoot\s*\(", r"\bJS_AddRoot\s*\(",
                r"\bJS_AddNamedRoot\s*\(", r"\bjs_PushLocalRoot\s*\(", r"\btvr\.u\.\w+\s*=",
                r"\bfp->rval\s*=", r"_SET_SLOT\s*\(", r"\bJS_SetReservedSlot\s*\(",
                r"\bnsAutoGCRoot\b")


def _f(src, rule, sev, off, msg) -> Finding:
    return Finding(layer="D", tool="relict-patterns", rule=rule, severity=sev, path=src.path,
                   line=src.line_of(off), message=msg)


def _window_before(src: Source, off: int, lines: int = WINDOW_LINES) -> str:
    """Masked text from the start of the enclosing function (or N lines back) to off."""
    fn = src.function_at(off)
    lo = fn[0] if fn else 0
    ln = src.line_of(off)
    lo = max(lo, src._starts[max(0, ln - 1 - lines)])
    return src.masked[lo:off]


def _strip_casts(expr: str) -> str:
    e = expr.strip()
    while True:
        m = re.match(r"^\(\s*(?:const\s+|unsigned\s+|signed\s+)*[A-Za-z_][\w:<> ]*\s*\**\s*\)\s*(.+)$", e, re.S)
        if not m:
            return e
        e = m.group(1).strip()


def _variables(expr: str) -> list:
    """Non-constant identifiers of an expression, ignoring sizeof(...) operands."""
    e = re.sub(r"\bsizeof\s*\([^()]*(?:\([^()]*\)[^()]*)*\)", " 1 ", expr)
    e = re.sub(r"\bsizeof\s+\w+", " 1 ", e)
    out = []
    for name in identifiers(e):
        if is_constant_ident(name) or name in ("unsigned", "signed", "int", "long", "char", "short",
                                               "const", "size_t", "PRUint32", "PRInt32", "PRUint16",
                                               "PRSize", "uint32", "jsuint", "void", "float", "double"):
            continue
        out.append(name)
    return out


def _guarded(window: str, names: list) -> bool:
    """A relational test, overflow bound, or division guard on any of `names`."""
    rel = r"(?<![<>\-])(?:<=?|>=?)(?![<>])"   # a comparison, not << >> or ->
    for n in set(names):
        pat = re.escape(n)
        if re.search(r"%s\s*[^;{}]*\b%s\b|\b%s\b[^;{}]*?%s" % (rel, pat, pat, rel), window):
            return True
    # An overflow bound (PR_UINT32_MAX / n, SIZE_MAX, an overflow check) only counts when
    # the same statement mentions one of the size operands.
    bound = re.compile(r"MAX\b|_MAX|\bmax\b|LIMIT|[Oo]verflow|JS_BIT\(")
    for st in re.split(r"[;{}]", window):
        if bound.search(st) and any(re.search(r"\b%s\b" % re.escape(n), st) for n in names):
            return True
    return False


# ----------------------------------------------------------------- rules
def rule_unbounded(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(UNBOUNDED_COPY | set(UNBOUNDED_PRINTF) | {"gets", "_getws"}):
        if name in ("gets", "_getws"):
            out.append(_f(src, "relict-unbounded-copy", "critical", off,
                          "%s() cannot be bounded; use fgets() or PR_Read() with a buffer size" % name))
            continue
        if name in UNBOUNDED_PRINTF:
            idx = UNBOUNDED_PRINTF[name]
            if len(args) <= idx:
                continue
            fmt, foff = args[idx]
            if is_literal(fmt):
                lit = literal_text(src, fmt, foff)
                if not re.search(r"%[-+ #0]*\d*(?:\.\*)?(?:h|l|ll|L|I64)?[sS\[]", lit):
                    out.append(_f(src, "relict-unbounded-copy", "low", off,
                                  "%s() with a numeric-only format; verify the destination size or use "
                                  "PR_snprintf (MSVCRT _snprintf does not NUL-terminate)" % name))
                    continue
            out.append(_f(src, "relict-unbounded-copy", "high", off,
                          "%s() writes an unbounded string; use PR_snprintf(buf, sizeof(buf), ...)" % name))
            continue
        if len(args) < 2:
            continue
        if is_literal(args[1][0]):
            out.append(_f(src, "relict-unbounded-copy", "low", off,
                          "%s() from a string literal; verify the destination is large enough" % name))
        else:
            out.append(_f(src, "relict-unbounded-copy", "high", off,
                          "%s() copies without a bound; use PL_strncpyz/PL_strcatn or nsCString" % name))
    return out


def rule_scanf(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(set(SCANF_FUNCS)):
        idx = SCANF_FUNCS[name]
        if len(args) <= idx or not is_literal(args[idx][0]):
            continue
        lit = literal_text(src, args[idx][0], args[idx][1])
        if re.search(r"%(?!\d)(?:\*)?(?:h|l|ll|L)?[s\[]", lit):
            out.append(_f(src, "relict-scanf-unbounded", "high", off,
                          "%s() with %%s or %%[ and no field width overflows the destination" % name))
    return out


def _enclosing_variadic(src: Source, off: int) -> bool:
    fn = src.function_at(off)
    return bool(fn and "..." in fn[2])


def _param_names(header: str) -> set:
    m = re.search(r"\(([^()]*(?:\([^()]*\)[^()]*)*)\)\s*(?:const\s*)?(?::[^{]*)?$", header.strip(), re.S)
    if not m:
        return set()
    names = set()
    for p in m.group(1).split(","):
        ids = identifiers(p)
        if ids:
            names.add(ids[-1])
    return names


def rule_format(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(set(FORMAT_FUNCS)):
        idx = FORMAT_FUNCS[name]
        if len(args) <= idx:
            continue
        fmt = _strip_casts(args[idx][0])
        if is_literal(fmt) or (re.match(r"^\w+$", fmt) and is_constant_ident(fmt)):
            continue
        fn = src.function_at(off)
        params = _param_names(fn[2]) if fn else set()
        forwarded = re.match(r"^\w+$", fmt) and fmt in params
        if "v" in name.split("::")[-1][:3].lower() and forwarded:
            continue  # va_list forwarding wrapper: the caller's format is checked at its call site
        if forwarded and _enclosing_variadic(src, off):
            sev, why = "low", "forwarded from a variadic wrapper; verify every caller passes a literal"
        else:
            sev, why = "high", "attacker-influenced format strings allow memory reads and %n writes"
        out.append(_f(src, "relict-format-nonliteral", sev, off,
                      "%s() format argument `%s` is not a string literal: %s" % (name, fmt.strip()[:60], why)))
    return out


def _size_risk(expr: str) -> tuple:
    """(severity or None, description) for an allocation size expression."""
    e = _strip_casts(expr)
    vars_ = _variables(e)
    if not vars_:
        return None, ""
    if re.search(r"\bstrlen\s*\(|\bLength\s*\(\s*\)", e) and not re.search(r"[*]|<<", e):
        return None, ""  # strlen(x) + 1 style sizes cannot wrap in practice
    mul = re.search(r"[*]|<<", re.sub(r"\bsizeof\s*\([^)]*\)", "S", e))
    factors = [v for v in set(vars_)]
    if mul:
        if len(factors) >= 2:
            return "high", "product of untrusted factors %s" % ", ".join(sorted(factors)[:4])
        return "medium", "%s multiplied without an overflow check" % factors[0]
    if "+" in e:
        return "low", "addition with %s can wrap" % ", ".join(sorted(factors)[:3])
    return None, ""


def rule_alloc_size(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(set(ALLOC_SIZE)):
        for idx in ALLOC_SIZE[name]:
            if len(args) <= idx:
                continue
            sev, desc = _size_risk(args[idx][0])
            if not sev:
                continue
            if _guarded(_window_before(src, off), _variables(args[idx][0])):
                continue
            out.append(_f(src, "relict-alloc-size-overflow", sev, off,
                          "%s() size `%s`: %s; check against PR_UINT32_MAX / sizeof before allocating"
                          % (name, " ".join(args[idx][0].split())[:70], desc)))
    for m in re.finditer(r"\bnew\s+(?:\(\s*\w+\s*\)\s*)?[\w:]+(?:\s*<[^;>]*>)?\s*\*?\s*\[([^\];]+)\]", src.masked):
        sev, desc = _size_risk(m.group(1))
        if sev and not _guarded(_window_before(src, m.start()), _variables(m.group(1))):
            out.append(_f(src, "relict-alloc-size-overflow", sev, m.start(),
                          "new[] count `%s`: %s (operator new[] multiplies by the element size)"
                          % (" ".join(m.group(1).split())[:60], desc)))
    return out


def _declared_signed(src: Source, off: int, name: str) -> bool:
    fn = src.function_at(off)
    lo = src._starts[max(0, src.line_of(fn[0]) - 3)] if fn else 0
    text = (fn[2] if fn else "") + " " + src.masked[lo:off]
    return bool(re.search(r"\b%s\s+\**\s*%s\b(?!\s*\()" % (SIGNED_TYPES, re.escape(name)), text))


def rule_memops(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(set(MEMOPS)):
        idx = MEMOPS[name]
        if len(args) <= idx:
            continue
        ln = _strip_casts(args[idx][0])
        window = _window_before(src, off)
        sub = re.match(r"^\(?\s*([\w.\->\[\]]+)\s*-\s*([\w.\->\[\]]+)\s*\)?$", ln)
        if sub and not any(is_constant_ident(x) or x.isdigit() for x in sub.groups()):
            a, b = sub.groups()
            ea, eb = re.escape(a), re.escape(b)
            # only a comparison between the two operands proves a - b cannot underflow
            related = re.search(r"\b%s\s*[<>]=?\s*%s\b|\b%s\s*[<>]=?\s*%s\b|\bPR_MIN\s*\(|\bJS_MIN\s*\("
                                % (ea, eb, eb, ea), window)
            if not related:
                out.append(_f(src, "relict-memop-length", "medium", off,
                              "%s() length `%s` can underflow to a huge size_t; check %s >= %s first"
                              % (name, " ".join(ln.split()), a, b)))
            continue
        if re.match(r"^\w+$", ln) and not is_constant_ident(ln) and _declared_signed(src, off, ln):
            if not re.search(r"\b%s\s*(?:<|>=|<=|>)\s*0\b|\b0\s*(?:<|>|<=|>=)\s*%s\b" % (ln, ln), window):
                # An upper bound without a lower bound is the classic exploitable shape:
                # `if (len > MAX) return;` lets a negative len through.
                upper = re.search(r"\b%s\s*>=?\s*\w|\w\s*<=?\s*%s\b" % (ln, ln), window)
                out.append(_f(src, "relict-memop-length", "high" if upper else "medium", off,
                              "%s() length `%s` is a signed integer with %s; a negative value becomes "
                              "a huge size_t" % (name, ln, "only an upper-bound check" if upper
                                                 else "no >= 0 check")))
    return out


def rule_alloca(src: Source) -> list:
    out = []
    for name, off, args, _ in src.calls(ALLOCA):
        if args and _variables(args[0][0]):
            out.append(_f(src, "relict-alloca-variable", "high", off,
                          "%s() with a variable size `%s` can exhaust or jump the stack guard"
                          % (name, " ".join(args[0][0].split())[:60])))
    return out


def _lhs_before(src: Source, off: int) -> str:
    """Assignment target for `X = [cast] alloc(` ending at `off`, or ''."""
    seg = src.masked[max(0, off - 200):off]
    m = re.search(r"([A-Za-z_][\w]*(?:\s*(?:->|\.)\s*[A-Za-z_]\w*)*)\s*=\s*(?:\([^()]*\)\s*)*$", seg)
    if not m:
        return ""
    if re.search(r"[=!<>]=\s*(?:\([^()]*\)\s*)*$", seg):
        return ""
    return re.sub(r"\s+", "", m.group(1))


def _first_check_or_use(after: str, x: str) -> str:
    """'check', 'use', or '' for the first null test or dereference of x in `after`."""
    ex = re.escape(x)
    check = re.compile(r"!\s*\(?\s*%s\b(?!\s*(?:->|\.|\[))|\b%s\s*(?:==|!=)|\bif\s*\(\s*%s\s*\)|"
                       r"\b(?:NS_ENSURE_TRUE|NS_ENSURE_ARG_POINTER|NS_ENSURE_STATE|JS_ENSURE)\s*\(\s*%s\b|"
                       r"\b%s\s*(?:\?|&&|\|\|)|\breturn\s+\(?\s*%s\s*\)?\s*;|\b%s\s*\)\s*(?:return|goto)"
                       % (ex, ex, ex, ex, ex, ex, ex))
    use = re.compile(r"\b%s\s*(?:->|\[)|\*\s*\(?\s*%s\b(?!\s*=[^=])|"
                     r"\b(?:memcpy|memmove|memset|strcpy|strcat|strncpy|sprintf|PL_strncpyz)\s*\(\s*%s\b"
                     % (ex, ex, ex))
    mc, mu = check.search(after), use.search(after)
    if mc and (not mu or mc.start() <= mu.start()):
        return "check"
    if mu:
        return "use"
    return ""


def rule_unchecked_alloc(src: Source) -> list:
    out = []
    for name, off, args, close in src.calls(NULL_RETURNING_ALLOC):
        x = _lhs_before(src, off)
        if not x:
            pre = src.masked[max(0, off - 120):off]
            if re.search(r"\b(?:memcpy|memset|memmove|strcpy)\s*\(\s*(?:\([^()]*\)\s*)?$", pre):
                out.append(_f(src, "relict-unchecked-alloc", "high", off,
                              "%s() result is written through without a NULL check" % name))
            continue
        fn = src.function_at(off)
        end = fn[1] if fn else min(len(src.masked), close + 2000)
        stmt_end = src.masked.find(";", close)
        if stmt_end < 0:
            continue
        after = src.masked[stmt_end + 1:min(end, stmt_end + 1600)]
        if _first_check_or_use(after, x) == "use":
            out.append(_f(src, "relict-unchecked-alloc", "high", off,
                          "`%s` from %s() is dereferenced before any NULL check (allocation can fail "
                          "on untrusted sizes and Win9x low memory)" % (x, name)))
    return out


def rule_unchecked_io(src: Source, tier: int) -> list:
    if tier != 1:
        return []
    out = []
    for name, off, args, close in src.calls(READ_FUNCS):
        tok, pos = src.prev_token(off)
        if tok not in (";", "{", "}", ")", "else", ":"):
            continue
        if tok == ")":
            seg = src.masked[max(0, pos - 12):pos + 1]
            if re.search(r"\(\s*void\s*\)$", seg):
                continue
        out.append(_f(src, "relict-unchecked-io", "medium", off,
                      "%s() result is ignored; a short or failed read leaves the buffer partly "
                      "uninitialized" % name))
    for m in re.finditer(r"->\s*(Read|ReadSegments)\s*\(", src.masked):
        start = src.masked.rfind("\n", 0, m.start()) + 1
        line = src.masked[start:m.start()]
        if re.match(r"^\s*[\w\->\.\[\]]+\s*$", line):
            out.append(_f(src, "relict-unchecked-io", "medium", m.start(),
                          "nsIInputStream::%s() nsresult ignored; the byte count may be garbage"
                          % m.group(1)))
    return out


def _scan_after_release(src, x, start, block_end):
    """Return ('use'|'free'|'', offset) for the first use or re-free of x before reassignment."""
    ex = re.escape(x)
    seg = src.masked[start:block_end]
    reassign = re.compile(r"(?<![=!<>])\b%s\s*=(?!=)" % ex)
    use = re.compile(r"\b%s\s*(?:->|\[)|\*\s*%s\b" % (ex, ex))
    refree = re.compile(r"\b(?:free|PR_Free|nsMemory::Free|NS_Free|PL_strfree|PR_smprintf_free)\s*\(\s*"
                        r"(?:\([^()]*\)\s*)?%s\s*\)|\bdelete\s*(?:\[\s*\]\s*)?%s\s*;|\bJS_free\s*\(\s*\w+\s*,\s*%s\s*\)"
                        % (ex, ex, ex))
    mr, mu, mf = reassign.search(seg), use.search(seg), refree.search(seg)
    cands = [(m.start(), k) for m, k in ((mu, "use"), (mf, "free")) if m]
    if not cands:
        return "", -1
    first = min(cands)
    if mr and mr.start() < first[0]:
        return "", -1
    return first[1], start + first[0]


def _path_leaves(seg: str) -> bool:
    """True when straight-line flow cannot get from the start of seg to its end:
    a return/goto/break/continue at the segment's own brace depth that is later
    followed by a label at that depth (the second site is reached by a jump)."""
    depth, leaves = 0, False
    for m in re.finditer(r"[{}]|\b(return|goto|break|continue)\b|^\s*([A-Za-z_]\w*)\s*:(?!:)", seg, re.M):
        tok = m.group(0)
        if tok == "{":
            depth += 1
        elif tok == "}":
            depth -= 1
        elif depth <= 0 and m.group(1):
            leaves = True
        elif depth <= 0 and m.group(2) and m.group(2) not in ("default", "public", "private", "protected"):
            if leaves:
                return True
    return False


def _block_end(src: Source, off: int) -> int:
    """Offset of the `}` closing the innermost block that contains off."""
    depth = 0
    m = src.masked
    i = off
    n = len(m)
    while i < n:
        c = m[i]
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                return i
            depth -= 1
        i += 1
    return n


def rule_lifetime(src: Source) -> list:
    out = []
    events = []
    for name, off, args, close in src.calls(set(FREES)):
        idx = FREES[name]
        if len(args) > idx:
            x = re.sub(r"\s+", "", _strip_casts(args[idx][0]))
            if re.match(r"^[A-Za-z_][\w]*(?:->\w+|\.\w+)*$", x):
                events.append((off, close, x, name, name in NULLING_FREES))
    for m in re.finditer(r"\bdelete\s*(\[\s*\])?\s*([A-Za-z_]\w*(?:->\w+)*)\s*;", src.masked):
        events.append((m.start(), m.end() - 1, m.group(2), "delete", False))
    for m in re.finditer(r"\b([A-Za-z_]\w*(?:->\w+)*)\s*->\s*Release\s*\(\s*\)\s*;", src.masked):
        events.append((m.start(), m.end() - 1, m.group(1), "->Release()", False))
    for m in re.finditer(r"\bNS_(?:IF_)?RELEASE\s*\(\s*([A-Za-z_]\w*(?:->\w+)*)\s*\)", src.masked):
        events.append((m.start(), m.end() - 1, m.group(1), "NS_RELEASE", True))
    for off, close, x, how, nulls in events:
        fn = src.function_at(off)
        if not fn:
            continue
        if how == "->Release()":
            # Refcounting: Release only frees when the last reference goes. Skip borrowed
            # parameters (the caller's reference keeps the object alive) and points
            # where this function still holds more AddRefs than Releases.
            ex = re.escape(x)
            if x.split("->")[0] in _param_names(fn[2]):
                continue
            body = src.masked[fn[0]:close + 1]
            adds = len(re.findall(r"\b%s\s*->\s*AddRef\s*\(|\bNS_(?:IF_)?ADDREF\s*\(\s*%s\s*\)" % (ex, ex), body))
            rels = len(re.findall(r"\b%s\s*->\s*Release\s*\(" % ex, body))
            alias = re.search(r"\b%s\s*=\s*(\w+)\s*;" % ex, src.masked[fn[0]:off])
            if adds > rels or (alias and alias.group(1) in _param_names(fn[2]) and adds >= rels):
                continue
        stmt_end = src.masked.find(";", close)
        if stmt_end < 0:
            continue
        kind, at = _scan_after_release(src, x, stmt_end + 1, _block_end(src, stmt_end + 1))
        if not kind:
            continue
        if _path_leaves(src.masked[stmt_end + 1:at]):
            continue    # e.g. success-path frees, `return`, then a `fail:` label: two paths
        if nulls:
            if kind == "use" and how == "NS_RELEASE":
                out.append(_f(src, "relict-use-after-release", "medium", at,
                              "`%s` is dereferenced after NS_RELEASE nulled it (line %d)"
                              % (x, src.line_of(off))))
            continue
        if kind == "use":
            out.append(_f(src, "relict-use-after-free", "high", at,
                          "`%s` is dereferenced after %s on line %d with no reassignment in between"
                          % (x, how, src.line_of(off))))
        else:
            out.append(_f(src, "relict-double-free", "high", at,
                          "`%s` is freed again after %s on line %d with no reassignment in between"
                          % (x, how, src.line_of(off))))
    return out


def rule_dangling_get(src: Source) -> list:
    out = []
    temps = "|".join(TEMP_STRINGS)
    pat = re.compile(r"(?:[\w:<>]+\s*\*\s*|=\s*)\w*\s*=?\s*(?:%s|nsCOMPtr\s*<[^>]+>|nsRefPtr\s*<[^>]+>)"
                     r"\s*\([^;]*?\)\s*\.\s*(?:get|BeginReading)\s*\(\s*\)\s*;" % temps)
    for m in pat.finditer(src.masked):
        s = m.group(0)
        if "=" not in s.split("(")[0]:
            continue
        out.append(_f(src, "relict-dangling-get", "high", m.start(),
                      "pointer kept from .get() of a temporary; the buffer is freed at the end of "
                      "the statement (use-after-free)"))
    return out


def _unconditional_return(seg: str) -> bool:
    """A `return` in seg that every path reaches: at brace depth 0 and not the body of
    a braceless if/else/case (which ends with `)`, `else`, or `:` before it)."""
    depth = 0
    for m in re.finditer(r"[{}]|\breturn\b", seg):
        tok = m.group(0)
        if tok == "{":
            depth += 1
        elif tok == "}":
            depth -= 1
        elif depth <= 0:
            before = seg[:m.start()]
            cut = max(before.rfind(";"), before.rfind("{"), before.rfind("}"))
            head = before[cut + 1:].strip()
            if not head:
                return True
    return False


ROOT_PUSH = re.compile(r"\bJS_PUSH_(?:SINGLE_)?TEMP_ROOT\w*\s*\(")
ROOT_POP = re.compile(r"\bJS_POP_TEMP_ROOT\s*\(")


def _block_start(m: str, off: int) -> int:
    """Start of the innermost `{` block, or of a braceless if/else body, containing off."""
    depth = 0
    i = off - 1
    while i >= 0:
        c = m[i]
        if c == "}":
            depth += 1
        elif c == "{":
            if depth == 0:
                return i + 1
            depth -= 1
        elif c == ";" and depth == 0:
            # braceless body: `if (...) return x;` starts after the previous statement
            stmt = m[i + 1:off]
            if re.match(r"\s*(?:if\b|else\b|case\b|default\b)", stmt):
                return i + 1
        i -= 1
    return 0


def rule_js_roots(src: Source) -> list:
    """Temp-root discipline. JS_PUSH_TEMP_ROOT links a stack slot into cx; returning
    before JS_POP_TEMP_ROOT leaves cx->tempValueRooters pointing into a dead frame that
    every later GC walks (stack use-after-return). Rooting N > 1 slots from the address
    of a scalar local assumes adjacent locals, which C does not guarantee."""
    if "JS_PUSH_" not in src.text:
        return []
    out = []
    m = src.masked
    for f0, f1, _hdr in src._find_functions():
        body = m[f0:f1]
        if not ROOT_PUSH.search(body):
            continue
        live = 0
        for t in re.finditer(r"\bJS_PUSH_(?:SINGLE_)?TEMP_ROOT\w*\s*\(|\bJS_POP_TEMP_ROOT\s*\(|\breturn\b", body):
            tok = t.group(0)
            if tok.startswith("JS_PUSH"):
                live += 1
            elif tok.startswith("JS_POP"):
                live = max(0, live - 1)
            elif live > 0:
                at = f0 + t.start()
                if not ROOT_POP.search(m[_block_start(m, at):at]):
                    out.append(_f(src, "relict-js-root-leak", "high", at,
                                  "return while a JS_PUSH_TEMP_ROOT is still linked into cx: the "
                                  "rooter list keeps pointing into this dead stack frame and the next "
                                  "GC walks it; JS_POP_TEMP_ROOT first (or goto the cleanup label)"))
        for c in re.finditer(r"\bJS_PUSH_TEMP_ROOT\s*\(\s*\w+\s*,\s*(\d+)\s*,\s*&\s*([A-Za-z_]\w*)\s*,", body):
            n, name = int(c.group(1)), c.group(2)
            if n > 1 and re.search(r"\bjsval\b[^;(){}]*\b%s\b(?!\s*\[)" % re.escape(name), m[f0 - 2000 if f0 > 2000 else 0:f1]) \
                    and not re.search(r"\bjsval\s+%s\s*\[" % re.escape(name), m[max(0, f0 - 2000):f1]):
                out.append(_f(src, "relict-js-root-layout", "high", f0 + c.start(),
                              "JS_PUSH_TEMP_ROOT(cx, %d, &%s, ...) roots %d consecutive jsvals from a "
                              "scalar local; C does not lay out separate locals contiguously, so the "
                              "others are unrooted and unrelated stack words are scanned; use a "
                              "jsval array" % (n, name, n)))
    return out


def rule_js_unrooted(src: Source) -> list:
    if not (src.path.startswith("js/") or "JS_" in src.text or "js_" in src.text):
        return []
    out = []
    kind_of = {}
    for k, names in GC_ALLOC.items():
        for n in names:
            kind_of[n] = k
    root_re = re.compile("|".join(ROOT_MARKERS))
    for name, off, args, close in src.calls(set(kind_of)):
        x = _lhs_before(src, off)
        if not x or not re.match(r"^[A-Za-z_]\w*$", x) or x in ("rval", "ok"):
            continue
        fn = src.function_at(off)
        if not fn:
            continue
        if re.search(r"\bJS_EnterLocalRootScope\s*\(|\bjs_EnterLocalRootScope\s*\(", src.masked[fn[0]:off]):
            continue
        stmt_end = src.masked.find(";", close)
        body = src.masked[stmt_end + 1:fn[1]]
        same_kind = GC_ALLOC[kind_of[name]]
        hazard = re.compile(r"\b(%s)\s*\(" % "|".join(sorted(same_kind | GC_ANY, key=len, reverse=True)))
        reassign = re.compile(r"(?<![=!<>])\b%s\s*=(?!=)" % re.escape(x))
        for hz in hazard.finditer(body):
            pre = body[:hz.start()]
            stmt_start = max(pre.rfind(";"), pre.rfind("{"), pre.rfind("}")) + 1
            stmt = body[stmt_start:body.find(";", hz.start()) + 1]
            if any(root_re.search(st) and re.search(r"\b%s\b" % re.escape(x), st)
                   for st in re.split(r"[;{}]", pre)):
                break  # stored into a rooted location before the hazard
            # Also recognize jsval arrays/slots registered via JS_PUSH_TEMP_ROOT before the hazard.
            before_hz = src.masked[fn[0]:stmt_end + 1 + hz.start()]
            pushed = set(re.findall(
                r"\bJS_PUSH_(?:SINGLE_)?TEMP_ROOT(?:_OBJECT|_STRING|_DOUBLE)?\s*\([^,]+,(?:[^,]+,)?\s*&?\s*([A-Za-z_]\w*)",
                before_hz))
            if pushed:
                slot_pat = r"\b(?:%s)\s*(?:\[[^\]]*\])?\s*=" % "|".join(re.escape(p) for p in pushed)
                if any(re.search(slot_pat, st) and re.search(r"\b%s\b" % re.escape(x), st)
                       for st in re.split(r"[;{}]", pre)):
                    break  # stored into a temp-rooted slot/array before the hazard
            if reassign.search(pre) or _unconditional_return(pre):
                break
            if re.search(r"\b%s\s*=" % re.escape(x), stmt):
                break  # the hazard's own result replaces x
            rest = body[hz.end():]
            # Used again later on (before any reassignment)? Then it must survive the hazard.
            use = re.search(r"\b%s\b" % re.escape(x), rest)
            again = reassign.search(rest)
            if (use and not (again and again.start() <= use.start())) or \
                    re.search(r"\b%s\b" % re.escape(x), stmt.replace(hz.group(0), "", 1)):
                # A same-kind allocation replaces the newborn root: definite unrooting.
                # Script can allocate anything: as definite as a same-kind allocation.
                sev = "high" if (hz.group(1) in same_kind or hz.group(1) in RUNS_SCRIPT) else "medium"
                out.append(_f(src, "relict-js-unrooted", sev, stmt_end + 1 + hz.start(),
                              "%s `%s` from %s() (line %d) is unrooted across %s(), which can run the GC "
                              "and drop the newborn root; root it (JS_PUSH_TEMP_ROOT_*, *vp, argv) first"
                              % (kind_of[name], x, name, src.line_of(off), hz.group(1))))
            break
    return out


TYPECHECK_RE = re.compile(
    r"\b(?:JS_InstanceOf|JS_GetInstancePrivate|JS_GET_CLASS|OBJ_GET_CLASS|STOBJ_GET_CLASS|"
    r"JS_IsArrayObject|js_GetClass|CLASP)\s*\(")


def rule_js_private_typecheck(src: Source) -> list:
    """JSNative must validate obj's JSClass before calling JS_GetPrivate(cx, obj)."""
    if "JS_GetPrivate" not in src.text:
        return []
    out = []
    m = src.masked
    for f0, f1, hdr in src._find_functions():
        if not ("JSContext" in hdr and "JSObject" in hdr and re.search(r"\bjsval\s*\*", hdr)):
            continue
        if not re.search(r"\b(?:uintN|unsigned)\s+\w+", hdr):
            continue
        mo = re.search(r"\bJSObject\s*\*\s*([A-Za-z_]\w*)", hdr)
        if not mo:
            continue
        obj_param = mo.group(1)
        body = m[f0:f1]
        gp = re.search(r"\bJS_GetPrivate\s*\(\s*[^,]+,\s*%s\s*\)" % re.escape(obj_param), body)
        if not gp:
            continue
        before = body[:gp.start()]
        if TYPECHECK_RE.search(before):
            continue
        out.append(_f(src, "relict-js-private-typecheck", "high", f0 + gp.start(),
                      "JSNative calls JS_GetPrivate(cx, %s) before validating %s's JSClass; "
                      "verify class with JS_InstanceOf/JS_GetInstancePrivate/JS_GET_CLASS first"
                      % (obj_param, obj_param)))
    return out


SUPPRESS_RE = re.compile(r"\bNOLINT(?:NEXTLINE|BEGIN|END)?\b|cppcheck-suppress|"
                         r"#\s*pragma\s+(?:warning\s*\(\s*(?:disable|push\s*,\s*\d)|"
                         r"(?:GCC|clang)\s+diagnostic\s+ignored)|__pragma\s*\(\s*warning\s*\(\s*disable")


def rule_suppressions(src: Source) -> list:
    out = []
    for i, line in enumerate(src.lines, 1):
        m = SUPPRESS_RE.search(line)
        if m:
            out.append(Finding(layer="D", tool="relict-patterns", rule="relict-suppression-blanket",
                               severity="high", path=src.path, line=i,
                               message="`%s` hides analyzer or compiler findings; use "
                                       "relict-audit-allow(<exact-rule>): <justification> instead"
                                       % m.group(0).strip()))
    return out


ALL_RULES = (rule_unbounded, rule_scanf, rule_format, rule_alloc_size, rule_memops, rule_alloca,
             rule_unchecked_alloc, rule_lifetime, rule_dangling_get, rule_js_unrooted, rule_js_roots,
             rule_js_private_typecheck, rule_suppressions)


def analyze_text(path: str, text: str, tier: int) -> list:
    src = Source(path, text)
    out = []
    for rule in ALL_RULES:
        out.extend(rule(src))
    out.extend(rule_unchecked_io(src, tier))
    seen, uniq = set(), []
    for f in out:
        k = (f.line, f.rule, f.message)
        if k not in seen:
            seen.add(k)
            uniq.append(f)
    return uniq


def run_layer(repo: str, paths: list, classify, log) -> tuple:
    import os
    t0 = time.time()
    findings, failures = [], {}
    for p in paths:
        try:
            with open(os.path.join(repo, p), encoding="utf-8", errors="replace") as fp:
                text = fp.read()
        except OSError as exc:
            failures[p] = [str(exc)]
            continue
        tier, _ = classify(p)
        try:
            findings.extend(analyze_text(p, text, tier))
        except Exception as exc:  # a rule bug must surface, never pass silently
            failures[p] = ["pattern engine error: %r" % exc]
            log("  D pattern engine error on %s: %r" % (p, exc))
    return findings, {"status": "DEGRADED" if failures else "PASS", "tool": "relict-patterns (stdlib)",
                      "files": len(paths), "failures": failures, "seconds": round(time.time() - t0, 1)}
