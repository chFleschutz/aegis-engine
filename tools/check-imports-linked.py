#!/usr/bin/env python3
"""Fails when a target imports an engine module whose library it doesn't link.

AGENTS.md's link rule: a target declares every library it imports, even when a linked library
already forwards it PUBLIC. Windows hides a missing transitive link that Linux can expose, so the
rule is checked here instead of left to a reader.

Checks the library targets under aegis/ and the aegis_add_test targets under tests/ (games and
tools/ are out of scope). A target's sources are the files its add_library, target_sources or
aegis_add_test SOURCES name (folders with two targets, like aegis/rhi/, split by those lists); each
`export module aegis.<name>;` among them maps that module to the target. For each checked target,
every `import aegis.<name>;` (or `export import`) in its sources must name the target's own module
or one of a library in its target_link_libraries or LIBS, in any visibility.

    tools/check-imports-linked.py

Exits 1 with one line per gap (target, missing library, importing files). The Format job in
.github/workflows/build.yml runs it.
"""

import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

LINK_KEYWORDS = {"PUBLIC", "PRIVATE", "INTERFACE", "LINK_PUBLIC", "LINK_PRIVATE"}
SOURCE_SUFFIXES = (".cpp", ".cppm")

COMMAND = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(")
TOKEN = re.compile(r'"((?:[^"\\]|\\.)*)"|([^\s()"]+)')
VARIABLE = re.compile(r"\$\{([A-Za-z0-9_]+)\}")
EXPORT_MODULE = re.compile(r"^\s*export\s+module\s+(aegis(?:\.\w+)*)\s*(?::\s*\w+)?\s*;", re.M)
IMPORT = re.compile(r"^\s*(?:export\s+)?import\s+(aegis(?:\.\w+)*)\s*;", re.M)


def strip_comments(text: str) -> str:
    """Drops `#` line comments, keeping quoted strings: a `)` in a comment would end a call early."""
    out = []
    for line in text.splitlines():
        in_quote = False
        escaped = False
        for i, char in enumerate(line):
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                in_quote = not in_quote
            elif char == "#" and not in_quote:
                line = line[:i]
                break
        out.append(line)
    return "\n".join(out)


def commands(text: str):
    """Yields (name, argument tokens) for each command call in a comment-free CMake file."""
    pos = 0
    while (match := COMMAND.search(text, pos)) is not None:
        depth = 1
        end = match.end()
        in_quote = False
        while end < len(text) and depth:
            char = text[end]
            if char == '"' and text[end - 1] != "\\":
                in_quote = not in_quote
            elif not in_quote and char == "(":
                depth += 1
            elif not in_quote and char == ")":
                depth -= 1
            end += 1
        body = text[match.end():end - 1]
        yield match.group(1), [token.group(1) if token.group(2) is None else token.group(2)
                               for token in TOKEN.finditer(body)]
        pos = end


class Target:
    def __init__(self, name: str):
        self.name = name
        self.sources: set[Path] = set()
        self.links: set[str] = set()


def expand(token: str, variables: dict[str, list[str]]) -> list[str]:
    whole = VARIABLE.fullmatch(token)
    if whole and whole.group(1) in variables:
        return variables[whole.group(1)]
    return [token]


def add_sources(target: Target, tokens: list[str], folder: Path, variables: dict[str, list[str]]):
    for token in tokens:
        for value in expand(token, variables):
            if value.endswith(SOURCE_SUFFIXES) and "${" not in value:
                target.sources.add((folder / value).resolve())


def parse(cmake_file: Path, targets: dict[str, Target], libraries: bool):
    """Adds the file's aegis_add_test targets, and its add_library targets when `libraries` is set."""
    folder = cmake_file.parent
    variables: dict[str, list[str]] = {}
    for name, args in commands(strip_comments(cmake_file.read_text(encoding="utf-8"))):
        if not args:
            continue
        if name == "set":
            variables[args[0]] = args[1:]
        elif libraries and name == "add_library" and "ALIAS" not in args and "IMPORTED" not in args:
            target = targets.setdefault(args[0], Target(args[0]))
            add_sources(target, args[1:], folder, variables)
        elif name == "aegis_add_test":
            test_name = f"aegis-tests-{args[0]}"
            target = targets.setdefault(test_name, Target(test_name))
            section = None
            for token in args[1:]:
                if token in ("SOURCES", "LIBS"):
                    section = token
                elif section == "SOURCES":
                    add_sources(target, [token], folder, variables)
                elif section == "LIBS":
                    target.links.update(expand(token, variables))
        elif name == "target_sources" and args[0] in targets:
            add_sources(targets[args[0]], args[1:], folder, variables)
        elif name == "target_link_libraries" and args[0] in targets:
            for token in args[1:]:
                if token not in LINK_KEYWORDS:
                    targets[args[0]].links.update(expand(token, variables))


def main() -> int:
    root = Path(subprocess.run(["git", "rev-parse", "--show-toplevel"],
                               capture_output=True, text=True, check=True).stdout.strip())
    targets: dict[str, Target] = {}
    for cmake_file in sorted((root / "aegis").rglob("CMakeLists.txt")):
        parse(cmake_file, targets, libraries=True)
    for cmake_file in sorted((root / "tests").rglob("CMakeLists.txt")):
        parse(cmake_file, targets, libraries=False)  # aegis-test-main is no engine library

    contents: dict[Path, str] = {}
    module_owner: dict[str, str] = {}
    errors: list[str] = []
    for target in targets.values():
        for source in sorted(target.sources):
            if not source.is_file():
                continue
            contents[source] = source.read_text(encoding="utf-8", errors="replace")
            for module in EXPORT_MODULE.findall(contents[source]):
                owner = module_owner.setdefault(module, target.name)
                if owner != target.name:
                    errors.append(f"error: {module} is exported by both {owner} and {target.name}")

    gaps: dict[tuple[str, str], list[str]] = defaultdict(list)
    for target in sorted(targets.values(), key=lambda t: t.name):
        for source in sorted(target.sources):
            if source not in contents:
                continue
            for module in sorted(set(IMPORT.findall(contents[source]))):
                library = module_owner.get(module)
                if library is None:
                    errors.append(f"error: {source.relative_to(root).as_posix()} imports {module}, "
                                  "which no checked library exports")
                elif library != target.name and library not in target.links:
                    gaps[(target.name, library)].append(source.relative_to(root).as_posix())

    if not module_owner:
        errors.append("error: found no `export module aegis.*` in any target's sources; the parser is broken")

    for message in errors:
        print(message, file=sys.stderr)
    if gaps:
        print("error: these targets import an engine module without linking its library "
              "(AGENTS.md \"Link visibility\": PUBLIC when a .cppm imports it, PRIVATE when only .cpp files do; "
              "a test lists it in LIBS):", file=sys.stderr)
        for (target, library), files in sorted(gaps.items()):
            print(f"  {target}: missing {library} (imported by {', '.join(files)})", file=sys.stderr)
    if errors or gaps:
        return 1
    print(f"All {len(targets)} targets link the engine modules they import.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
