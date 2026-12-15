"""Human-readable summary and triage views of a pipeline result."""

from __future__ import annotations

from collections import Counter, OrderedDict

from .model import PRIORITIES, SEV_RANK, format_finding

LAYER_NAMES = OrderedDict([
    ("A", "compile database + clang parse check"),
    ("B", "compiler security diagnostics (GCC / MinGW GCC)"),
    ("C-clang", "clang-tidy + Clang Static Analyzer"),
    ("C-cppcheck", "cppcheck + gecko.cfg"),
    ("D", "relict-patterns (deterministic RCE rules)"),
])


def layer_lines(layers: dict) -> list:
    out = []
    for key, name in LAYER_NAMES.items():
        if key not in layers:
            continue
        st = layers[key]
        detail = st.get("tool") or st.get("detail", "")
        if key == "A":
            detail = "%d TUs %s; parsed %s; gaps: %d documented, %d unexpected" % (
                st.get("tus", 0), st.get("fidelity", {}), st.get("parsed", "-"),
                len(st.get("gaps_unbuildable", {})), len(st.get("gaps_unexpected", {})))
        nfail = len(st.get("failures", {}))
        out.append("%-8s %-10s %-48s %s%s%s" % (
            st["status"], key, name, detail,
            ("; %d parse/tool failures" % nfail) if nfail else "",
            (" (%.0fs)" % st["seconds"]) if "seconds" in st else ""))
    return out


def sites(findings: list) -> list:
    """Group findings at the same path:line into one triage site."""
    groups = OrderedDict()
    for f in findings:
        groups.setdefault((f.path, f.line), []).append(f)
    out = []
    for (path, line), fs in groups.items():
        top = max(fs, key=lambda f: (SEV_RANK.get(f.severity, 0), -PRIORITIES.index(f.priority)))
        out.append({
            "path": path, "line": line, "priority": min(f.priority for f in fs),
            "severity": top.severity, "tools": sorted({f.tool for f in fs}),
            "rules": sorted({f.rule for f in fs}), "gating": any(f.gating for f in fs),
            "in_scope": any(f.in_scope for f in fs), "origin": top.origin, "tier": top.tier,
            "message": top.message, "findings": fs,
        })
    out.sort(key=lambda s: (s["priority"], -SEV_RANK.get(s["severity"], 0), -len(s["tools"]),
                            s["path"], s["line"]))
    return out


def summary_text(meta: dict, result: dict, limit: int = 60) -> str:
    fs = result["findings"]
    lines = [
        "RetroZilla static audit (%s)" % meta.get("mode", ""),
        "repo:   %s @ %s" % (meta.get("repo"), meta.get("head", "")[:12]),
        "scope:  %s; %d files (%d TUs), %s lines" % (
            meta.get("scope_desc"), meta.get("files", 0), meta.get("tus", 0), meta.get("scope_mode")),
        "gate:   findings on in-scope lines with severity >= %s fail" % meta.get("fail_on"),
        "",
        "LAYERS",
    ]
    lines += ["  " + l for l in layer_lines(result["layers"])]
    a = result["layers"].get("A", {})
    for p, why in sorted(a.get("gaps_unbuildable", {}).items()):
        lines.append("  coverage gap (Layer D only): %s: %s" % (p, why))
    for p, why in sorted(a.get("gaps_unexpected", {}).items()):
        lines.append("  UNEXPECTED gap: %s: %s" % (p, why))
    for key, st in result["layers"].items():
        for p, errs in sorted(st.get("failures", {}).items())[:20]:
            lines.append("  %s failure: %s: %s" % (key, p, errs[0][:200]))
    scoped = [f for f in fs if f.in_scope]
    lines += ["", "FINDINGS  in-scope: %d (gating %d, suppressed %d)  context-only: %d  "
              "out-of-scope dropped: %d" % (len(scoped), result["gating"],
                                           sum(1 for f in fs if f.suppressed),
                                           len(fs) - len(scoped), result["dropped_out_of_scope"])]
    pc = Counter(f.priority for f in scoped)
    lines.append("  by priority (in-scope): " + ", ".join("%s=%d" % (p, pc.get(p, 0)) for p in PRIORITIES))
    tc = Counter("%s/%s" % (f.layer, f.tool) for f in scoped)
    lines.append("  by layer/tool (in-scope): " + ", ".join("%s=%d" % kv for kv in sorted(tc.items())))
    rc = Counter(f.rule for f in scoped if SEV_RANK.get(f.severity, 0) >= SEV_RANK["medium"])
    lines.append("  top rules (in-scope, >= medium): " + ", ".join("%s=%d" % kv for kv in rc.most_common(12)))
    gating = [f for f in fs if f.gating]
    if gating:
        lines += ["", "GATING FINDINGS (first %d of %d)" % (min(limit, len(gating)), len(gating))]
        lines += ["  " + format_finding(f) for f in gating[:limit]]
    lines += ["", "RESULT: %s%s (%.0fs)" % (
        result["verdict"],
        (" [NOT RUN: %s]" % ", ".join(result["not_run"])) if result["not_run"] else "",
        result["seconds"])]
    if result["degraded"]:
        lines.append("  degraded layers (parse/tool failures make the run FAIL): %s"
                     % ", ".join(result["degraded"]))
    return "\n".join(lines) + "\n"


def triage_markdown(meta: dict, result: dict, max_sites: int = 400) -> str:
    """Draft triage list: sites grouped across tools, ranked by priority and agreement."""
    fs = [f for f in result["findings"] if not f.suppressed]
    all_sites = sites(fs)
    out = ["# Static audit triage draft", "",
           "Scope: %s (%s lines). Head %s. Unverified tool output: every entry needs review." % (
               meta.get("scope_desc"), meta.get("scope_mode"), meta.get("head", "")[:12]), ""]
    area = Counter()
    for s in all_sites:
        if s["in_scope"] and SEV_RANK.get(s["severity"], 0) >= SEV_RANK["medium"]:
            area["/".join(s["path"].split("/")[:2])] += 1
    out += ["## In-scope sites (severity >= medium) by area", "", "| Area | Sites |", "| :--- | ---: |"]
    out += ["| `%s` | %d |" % kv for kv in area.most_common(40)]
    for pr in PRIORITIES:
        group = [s for s in all_sites if s["priority"] == pr and s["in_scope"]]
        if not group:
            continue
        out += ["", "## %s (%d in-scope sites)" % (pr, len(group)), ""]
        for s in group[:max_sites]:
            out.append("- `%s:%d` **%s** [%s] %s; tools: %s; origin: %s" % (
                s["path"], s["line"], s["severity"], ", ".join(s["rules"]), s["message"][:160],
                ", ".join(s["tools"]), s["origin"]))
    return "\n".join(out) + "\n"
