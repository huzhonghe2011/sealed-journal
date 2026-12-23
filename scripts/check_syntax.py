"""Optional parse-only comparison with the v2.0.0 baseline. Executes no target code."""
from collections import Counter
from pathlib import Path
import re
import subprocess
from tree_sitter import Language, Parser
import tree_sitter_cpp
import tree_sitter_powershell
import yaml

ROOT = Path(__file__).resolve().parents[1]
BASE = "28026a28823ec94599b9334ff63153fdec191644"
CPP = Parser(Language(tree_sitter_cpp.language()))
PS = Parser(Language(tree_sitter_powershell.language()))


def diagnostics(parser, code):
    # The grammar does not pre-process the Win32 calling convention macros.
    if parser is CPP:
        code = re.sub(rb"\b(CALLBACK|WINAPI)\b", b"", code)
    lines = code.splitlines()
    stack = [parser.parse(code).root_node]
    result = Counter()
    while stack:
        node = stack.pop()
        if node.is_error or node.is_missing:
            row, col = node.start_point
            result[node.type, col, lines[row].strip() if row < len(lines) else b"EOF"] += 1
        elif node.has_error:
            stack.extend(node.children)
    return result


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def main():
    baseline = set(git("ls-tree", "-r", "--name-only", BASE).decode().splitlines())
    cpp = [p for folder in ("src", "tests") for p in (ROOT / folder).rglob("*") if p.suffix in (".cpp", ".hpp")]
    ps = [ROOT / "build.ps1", ROOT / "scripts/package.ps1"]
    for parser, files in ((CPP, cpp), (PS, ps)):
        old = new = 0
        for path in files:
            name = path.relative_to(ROOT).as_posix()
            before = diagnostics(parser, git("show", BASE + ":" + name)) if name in baseline else Counter()
            after = diagnostics(parser, path.read_bytes())
            if after - before:
                raise SystemExit(f"{name} has new grammar diagnostics: {after - before}")
            old += sum(before.values())
            new += sum(after.values())
        print(f"OK {len(files)} {files[0].suffix} group files, grammar diagnostics {old} baseline, {new} now, none new")
    workflow = yaml.safe_load((ROOT / ".github/workflows/build-release.yml").read_text())
    assert "build" in workflow["jobs"] and "arm64-tests" in workflow["jobs"]
    print("OK workflow YAML parsed")


if __name__ == "__main__":
    main()
