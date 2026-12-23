"""Offline source, resource and documentation checks. No compiler or build tools."""
from pathlib import Path
import re
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]


def read(name):
    return (ROOT / name).read_text(encoding="utf-8")


def check(condition, message):
    if not condition:
        raise SystemExit("FAIL " + message)


def check_versions():
    rc = read("resources/app.rc")
    manifest = ET.fromstring(read("resources/app.manifest"))
    check(manifest.find("{urn:schemas-microsoft-com:asm.v1}assemblyIdentity").get("version")
          == "2.1.0.0", "assembly version")
    for kind in ("File", "Product"):
        check(f"{kind.upper()}VERSION 2,1,0,0" in rc and f'"{kind}Version", "2.1.0"' in rc, kind)
    check(read("src/gui/strings.cpp").count("2.1.0") == 2, "About dialog")
    check("latest_protocol = Protocol::v2" in read("src/journal/protocol.hpp"), "wire protocol")
    for name in ("README.md", "README.en.md", "docs/BUILD.md", "docs/BUILD.en.md"):
        for arch in ("x64", "arm64"):
            check(f"Journal-v2.1.0-windows-{arch}.zip" in read(name), name + " " + arch)
    package = read("scripts/package.ps1")
    for term in ("'2.1.0'", "0x8664", "0xaa64", "Journal-v$version-windows-$arch.zip",
                 "libsodium-LICENSE.txt", "SHA256SUMS.txt", "GITHUB_REF_NAME"):
        check(term in package, "package " + term)
    check("./scripts/package.ps1" in read(".github/workflows/build-release.yml"), "package entry")
    print("OK 2.1.0 resources, archive protocol, x64 and ARM64 package references")


def check_inputs():
    units = re.findall(r"'((?:src|tests)/[^']+\.cpp)'", read("build.ps1"))
    files = [p for folder in ("src", "tests") for p in (ROOT / folder).rglob("*")
             if p.suffix in (".cpp", ".hpp")]
    actual = [p.relative_to(ROOT).as_posix() for p in files if p.suffix == ".cpp"]
    check(sorted(units) == sorted(actual), "build input mismatch")
    check("v21_tests(fixtures.path)" in read("tests/main.cpp"), "test entry")
    for p in files:
        for inc in re.findall(r'^#include "([^"]+)"', p.read_text(encoding="utf-8"), re.M):
            check((p.parent / inc).is_file(), f"{p} -> {inc}")
    print(f"OK {len(files)} C++ files, {len(units)} build units and local includes")
    return "\n".join(p.read_text(encoding="utf-8") for p in files)


def check_ui(source):
    keys = re.findall(r"^    (\w+),$", read("src/gui/strings.hpp"), re.M)
    texts = read("src/gui/strings.cpp").split("constexpr Translation texts[] = {\n")[1].split("};")[0]
    rows = re.findall(r'^    \{L"(.+)", L"(.+)"\},$', texts, re.M)
    check(len(keys) == len(rows) == len(set(keys)), "translation table")
    check(not (set(re.findall(r"\bText::(\w+)", source)) - set(keys) - {"count"}), "missing UI key")
    check(all(re.search("[一-龥]", zh) for _, zh in rows), "missing Chinese translation")
    resources = re.findall(r"^#define (ID\w+) (\d+)$", read("resources/resource.h"), re.M)
    check(len(resources) == len(dict(resources)) == len(set(dict(resources).values())), "resource IDs")
    rc = read("resources/app.rc")
    used = set(re.findall(r"\bID(?:D_|C_|_)\w+", source + rc))
    check(not (used - set(dict(resources)) - {"IDC_ARROW", "IDC_SIZEWE"}), str(used - set(dict(resources))))
    for name, _ in resources:
        if name.startswith(("IDC_", "IDD_")):
            check(name in rc, "missing dialog resource " + name)
    check("buttons, IDCANCEL, TD_WARNING_ICON" in read("src/gui/dialogs.cpp"), "confirmation default")
    path_dialog = rc.split("IDD_PATH_CONFIRM DIALOGEX")[1].split("END")[0]
    check('DEFPUSHBUTTON "Cancel", IDCANCEL' in path_dialog and
          'SetFocus(GetDlgItem(h, IDCANCEL))' in read("src/gui/tools.cpp"), "path confirmation focus")
    print(f"OK {len(rows)} bilingual UI pairs, {len(resources)} application IDs and cancel default")


def check_boundaries():
    shell = read("src/journal/recycle.cpp")
    check("->RecycleItem(" in shell and "still_selected(target)" in shell and
          not re.search(r"DeleteFile|RemoveDirectory|DeleteItem|remove_all|SHFileOperation", shell),
          "recycle-only shell operation")
    cleanup = read("src/journal/checkpoint.cpp").split("void forget_location(")[1]
    check("current != expected" in cleanup and "vacant_location" in cleanup and
          "cursor_file_" not in cleanup and ".checkpoint" not in cleanup and
          cleanup.index("remove_local_file(path)") < cleanup.index("remove_local_file(file)"),
          "cleanup scope")
    for name, boundary, mode in (("src/gui/tools.cpp", "void check_backup(", "ReadOnly::copy"),
                                 ("src/journal/locations.cpp", "Presence probe_location(", "ReadOnly::probe")):
        body = read(name).split(boundary)[1]
        check(mode in body and not re.search(r"resume_policy|remember_location|inspect\(true\)", body), mode)
    print("OK source guards for read-only entry points, cleanup and recycling")


def check_docs():
    docs = list(ROOT.glob("*.md")) + list((ROOT / "docs").rglob("*.md"))
    for doc in docs:
        for dest in re.findall(r"\]\(([^)]+)\)", doc.read_text(encoding="utf-8")):
            if "://" not in dest and not dest.startswith("#"):
                check((doc.parent / dest.split("#")[0]).is_file(), f"{doc.name} -> {dest}")
    release = read("docs/releases/v2.1.0.md")
    marker = "验收草稿｜按全部通过拟写，待维护者实测确认"
    check("## English" in release and release.count(marker) == 1 and
          release.index(marker) < release.index("Windows 11 本地构建和 GUI 验收通过") and
          release.count("[按实际结果填写]") == 2, "validation draft boundary")
    print(f"OK local file links in {len(docs)} Markdown files and validation draft marker")


if __name__ == "__main__":
    check_versions()
    check_ui(check_inputs())
    check_boundaries()
    check_docs()
