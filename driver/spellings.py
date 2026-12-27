"""Spellings the fork's own code refuses, each a fault the compiler passes, checked in the gate.

**A path narrowed with `.string()` or `.generic_string()`**, which on Windows goes through the ANSI code page and
throws for a name outside it: `Files::pathToUnicodeString` spells one as UTF-8.

**A lambda that initializes a member where a header declares it.** MSVC numbers a class's lambdas by the source that
includes the header, so one number names two lambdas in two objects, and the linker keeps one of them: a member is then
made by another's lambda. A named function has one name everywhere."""

import re

from driver.system import ROOT, fork_files, read_text, report

NARROWED = re.compile(r"\.(generic_)?string\(\)")
MEMBER_LAMBDA = re.compile(r"^\s+[\w:<>,*& ]+ m[A-Z]\w*\s*(=|\{|=\s*\{)\s*\[[^\[\]]*\]\s*[({]")


def narrowed(name: str, text: str) -> list[str]:
    """Each line of `text`, the file `name`, that narrows a path, outside a `//` comment."""
    return [f"{name}:{number}: a path narrowed through the code page; spell it with Files::pathToUnicodeString"
            for number, line in enumerate(text.splitlines(), 1)
            if NARROWED.search(line.split("//", 1)[0])]


def member_lambdas(name: str, text: str) -> list[str]:
    """Each line of `text`, the header `name`, that initializes a member by a lambda."""
    return [f"{name}:{number}: a member a header initializes by a lambda, which MSVC may confuse with another; name a "
            "function"
            for number, line in enumerate(text.splitlines(), 1) if MEMBER_LAMBDA.search(line)]


def refused(name: str, text: str) -> list[str]:
    """What `text`, the source `name`, spells that the fork refuses."""
    return narrowed(name, text) + (member_lambdas(name, text) if name.endswith(".hpp") else [])


def check() -> int:
    return report([line for name in sorted(fork_files())
                   if name.endswith((".cpp", ".hpp"))
                   for line in refused(name, read_text(ROOT / name))])
