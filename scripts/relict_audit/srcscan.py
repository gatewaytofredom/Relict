"""Lightweight C/C++ source scanning for Layer D: masking, calls, functions.

No compiler is needed, so this works on TUs that no toolchain on the host can
parse (OS/2 code, Windows backslash includes) and inside macro bodies.
"""

from __future__ import annotations

import bisect
import re

_LEX_RE = re.compile(
    r'//[^\n]*'                              # line comment
    r'|/\*.*?\*/'                            # block comment
    r'|(?:\bL|\bu8|\bu|\bU)?"(?:\\.|[^"\\\n])*"'  # string literal (optional prefix)
    r"|'(?:\\.|[^'\\\n])*'",                 # char literal
    re.S)

IDENT_RE = re.compile(r"[A-Za-z_]\w*")
KEYWORDS_BEFORE_CALL = {"return", "else", "do", "case", "sizeof", "throw", "goto", "delete", "new",
                        "and", "or", "not"}
CONTROL = {"if", "for", "while", "switch", "do", "else", "return", "sizeof", "catch"}
NON_FUNC_HEADS = ("struct", "class", "union", "enum", "namespace", "extern", "typedef")


def mask(text: str) -> str:
    """Blank comments and string/char contents, preserving offsets and newlines.

    String literals keep their quotes (and any L/u prefix) so callers can tell a
    literal argument from an expression.
    """
    def repl(m):
        s = m.group(0)
        if s.startswith(("//", "/*")):
            return re.sub(r"[^\n]", " ", s)
        q = s.index(s[-1])
        return s[:q + 1] + re.sub(r"[^\n]", " ", s[q + 1:-1]) + s[-1]
    return _LEX_RE.sub(repl, text)


class Source:
    def __init__(self, path: str, text: str):
        self.path = path
        self.text = text
        self.masked = mask(text)
        self.lines = text.splitlines()
        self._starts = [0]
        for m in re.finditer(r"\n", text):
            self._starts.append(m.end())
        self.funcs = self._find_functions()
        self._func_starts = [f[0] for f in self.funcs]

    def line_of(self, off: int) -> int:
        return bisect.bisect_right(self._starts, off)

    def line_text(self, lineno: int) -> str:
        return self.lines[lineno - 1] if 0 < lineno <= len(self.lines) else ""

    # functions ------------------------------------------------------------
    def _find_functions(self) -> list:
        """(body_start, body_end, header) for every function body, by brace matching."""
        m = self.masked
        stack = []          # entries: (offset, is_function)
        funcs = []
        last_sep = 0
        in_func = 0
        for tok in re.finditer(r"[{};]|^\s*#[^\n]*(?:\\\n[^\n]*)*", m, re.M):
            t = tok.group(0)
            if t.lstrip().startswith("#"):
                last_sep = tok.end()
                continue
            if t == ";":
                if not in_func:
                    last_sep = tok.end()
                continue
            if t == "{":
                is_func = False
                if not in_func:
                    head = m[last_sep:tok.start()].strip()
                    first = IDENT_RE.match(head)
                    if ("(" in head and not head.endswith("=") and
                            not (first and first.group(0) in NON_FUNC_HEADS and not head.rstrip().endswith(")"))
                            and not (first and first.group(0) in CONTROL)):
                        is_func = True
                        in_func += 1
                        stack.append((tok.end(), True, head))
                        continue
                stack.append((tok.end(), False, ""))
                if not in_func:
                    last_sep = tok.end()
                continue
            if t == "}" and stack:
                start, was_func, head = stack.pop()
                if was_func:
                    in_func -= 1
                    funcs.append((start, tok.start(), head))
                if not in_func:
                    last_sep = tok.end()
        funcs.sort()
        return funcs

    def function_at(self, off: int):
        i = bisect.bisect_right(self._func_starts, off) - 1
        if i >= 0 and self.funcs[i][0] <= off <= self.funcs[i][1]:
            return self.funcs[i]
        return None

    # calls ----------------------------------------------------------------
    def prev_token(self, off: int) -> tuple:
        """(token, offset) of the token before `off` in masked text."""
        i = off - 1
        m = self.masked
        while i >= 0 and m[i] in " \t\r\n\\":
            i -= 1
        if i < 0:
            return "", -1
        if m[i].isalnum() or m[i] == "_":
            j = i
            while j >= 0 and (m[j].isalnum() or m[j] == "_"):
                j -= 1
            return m[j + 1:i + 1], j + 1
        if m[i] in ">-" and i > 0 and m[i - 1:i + 1] == "->":
            return "->", i - 1
        if m[i] == ":" and i > 0 and m[i - 1] == ":":
            return "::", i - 1
        return m[i], i

    def is_call_site(self, name_start: int, qualified: bool = False) -> bool:
        tok, pos = self.prev_token(name_start)
        if tok in (".", "->"):
            return False
        if tok == "::" and not qualified:
            ptok, _ = self.prev_token(pos)
            return not (ptok and (ptok[0].isalnum() or ptok[0] == "_"))
        if tok and (tok[0].isalpha() or tok[0] == "_"):
            if tok in ("define", "undef", "ifdef", "ifndef", "defined"):
                return False
            # `return f(`, or a statement macro such as `PR_BEGIN_MACRO f(`; any other
            # identifier before the name makes it a declaration (`char f(`).
            return tok in KEYWORDS_BEFORE_CALL or (tok.upper() == tok and not tok.isdigit())
        if tok in ("*", "&"):
            ptok, _ = self.prev_token(pos)
            if ptok and (ptok[0].isalpha() or ptok[0] == "_") and ptok not in KEYWORDS_BEFORE_CALL:
                return False  # `char *strcpy(` is a declaration
        return True

    def split_args(self, open_paren: int) -> tuple:
        """Split the argument list starting at `(`: ([(text, offset)], close_offset)."""
        m = self.masked
        depth = 0
        args = []
        start = open_paren + 1
        i = open_paren
        n = len(m)
        while i < n:
            c = m[i]
            if c in "([{":
                depth += 1
            elif c in ")]}":
                depth -= 1
                if depth == 0:
                    if m[start:i].strip() or args:
                        args.append((m[start:i], start))
                    return args, i
            elif c == "," and depth == 1:
                args.append((m[start:i], start))
                start = i + 1
            elif c == ";" and depth <= 1:
                break
            i += 1
        return args, -1

    def calls(self, names, qualified_ok: bool = False):
        """Yield (name, name_offset, args, close_offset) for call sites of `names`."""
        if not names:
            return
        alt = "|".join(sorted((re.escape(n) for n in names), key=len, reverse=True))
        for mt in re.finditer(r"(?<![\w.>:])(%s)\s*\(" % alt, self.masked):
            name = mt.group(1)
            if not self.is_call_site(mt.start(1), qualified="::" in name or qualified_ok):
                continue
            args, close = self.split_args(mt.end() - 1)
            if close < 0:
                continue
            nxt = self.masked[close + 1:close + 200].lstrip()
            if nxt.startswith("{") or re.match(r"(?:const\s*)?\{", nxt):
                continue  # a definition such as `PR_IMPLEMENT(char *) PL_strcpy(...) {`
            yield name, mt.start(1), args, close


def is_literal(arg: str) -> bool:
    a = arg.strip()
    while a.startswith("(") and a.endswith(")"):
        a = a[1:-1].strip()
    return bool(re.match(r'^(?:L|u8|u|U)?"', a)) or a.startswith(("NS_LITERAL", "NS_L("))


def literal_text(src: Source, arg: str, off: int) -> str:
    """Original (unmasked) text of a literal argument, string pieces concatenated."""
    lead = len(arg) - len(arg.lstrip())
    raw = src.text[off + lead: off + len(arg)]
    return "".join(re.findall(r'"((?:\\.|[^"\\])*)"', raw))


def identifiers(expr: str) -> list:
    return IDENT_RE.findall(expr)


CONST_IDENT_RE = re.compile(r"^(?:[A-Z][A-Z0-9_]*|k[A-Z]\w*)$")


def is_constant_ident(name: str) -> bool:
    """ALL_CAPS macros and kConstants are treated as compile-time constants."""
    return bool(CONST_IDENT_RE.match(name))
