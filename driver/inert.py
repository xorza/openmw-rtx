"""`omw inert <file>`: a text an agent wrote after reading upstream, made safe to post in this repository, as
`upstream.yml` posts a merge's reports, printed. The rules go in the order GitHub's agentic workflows' safe outputs
sanitize: characters, protocols, mentions and commands, markup, length. A link may name any host over HTTPS: a
report cites upstream's commits, issues and the sources it read wherever they are. No build is configured for it."""

import os
import re
import sys
import unicodedata
from collections.abc import Callable
from pathlib import Path
from urllib.parse import urlsplit

from driver.system import Refusal, Switches, read_text

# The most a pull request's body or a comment holds: GitHub refuses one past 65,536 characters.
BODY = 60_000

# Characters a page does not show: the soft hyphen, the Arabic letter mark, the Mongolian vowel separator,
# zero-width ones, bidirectional controls, which reorder what is shown, the invisible operators, the byte order
# mark, and Unicode's tag characters, which spell text no font draws.
_INVISIBLE = re.compile("[­؜᠎​-‏‪-‮⁠-⁤⁦-⁯﻿"
                        "\U000e0000-\U000e007f]")
# Control characters but the tab, the line feed and the carriage return.
_CONTROL = re.compile("[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]")
# A fence's line: its run and, where it opens a block, its info string, which after backticks holds none.
_FENCE = re.compile(r"[ \t]*(?P<run>`{3,}(?=[^`]*$)|~{3,})(?P<info>.*)$")
# What an inline span is read by: an escaped character, or a whole run of backticks.
_INLINE = re.compile(r"\\[!-/:-@\[-`{-~]|`+")
# A line that goes on with the paragraph before it: no blank one, fence, list item, quote, heading or table row.
_CONTINUES = re.compile(r"[ \t]*(?!```|~~~|[-*+>#|]|[0-9]+[.)])[^ \t]")
# The most lines one code span is followed over.
WRAPPED = 8
# A URL GitHub links: a scheme and `//`, or a bare `www.`; and a Markdown link's target, which may name any scheme.
_URL = re.compile(r"(?i)\b(?:[a-z][a-z0-9+.-]*://|www\.)[^\s<>()\[\]`]+")
_TARGET = re.compile(r"\]\(\s*([^)\s]+)")
_SCHEMED = re.compile(r"(?i)[a-z][a-z0-9+.-]*:")
_SAFE_TARGET = re.compile(r"(?i)(https://|mailto:)")
# A page of another repository that GitHub would write a cross-reference into, were it linked.
_REFERENCING = re.compile(r"/([^/]+/[^/]+)/(?:issues|pull|discussions|commit)/", re.IGNORECASE)
# A reference glued to the one before it, which GitHub reads as one word with it and would link once parted from it.
_TAIL = r"(?:[#@][\w-]+)*"
# What GitHub links or notifies by its spelling: another repository's item, an account or a team, and an item of this
# repository by its number, `#12` or `GH-12`, but not an HTML entity's digits.
_REFERENCE = re.compile(rf"(?<![\w/])[A-Za-z0-9][\w.-]*/[\w.-]+#[0-9]+\b{_TAIL}"
                        rf"|(?<![\w@./+-])@[A-Za-z0-9][A-Za-z0-9-]{{0,38}}(?:/[A-Za-z0-9_.-]+)?{_TAIL}"
                        rf"|(?<![\w/&#])(?:#|(?i:GH-))[0-9]+\b{_TAIL}")
_COMMAND = re.compile(r"^([ \t]*)(/[A-Za-z][\w-]*)")
REMOVED = "[URL removed: not HTTPS]"
TRUNCATED = "\n\n[Text cut at its length limit]"


def inert(args: list[str]) -> int:
    switches = Switches("inert", "")
    switches.add_argument("text", type=Path)
    parsed = switches.parse_args(args)
    # As bytes of UTF-8, whatever the locale's encoding: the text goes back into a file GitHub is handed.
    sys.stdout.buffer.write(neutral(read_text(parsed.text), _repository(), BODY).encode())
    return 0


def _repository() -> str:
    """The repository the run stands in, which Actions names in `GITHUB_REPOSITORY`."""
    named = os.environ.get("GITHUB_REPOSITORY", "")
    if "/" not in named:
        raise Refusal("GITHUB_REPOSITORY names no repository: `owner/name`, as Actions sets it")
    return named


def _code(text: str) -> str:
    """`text` as one inline code span, fenced by more backticks than it holds."""
    longest = max((len(run) for run in re.findall(r"`+", text)), default=0)
    fence = "`" * (longest + 1)
    return f"{fence} {text} {fence}"


def _spans(line: str) -> tuple[list[tuple[int, int]], bool]:
    """Where the code spans of a line of prose begin and end, each a whole run of backticks to the next run as long;
    and whether a run stands open, which no later one of the line closes."""
    spans = []
    is_open = False
    at = 0
    while (met := _INLINE.search(line, at)) is not None:
        at = met.end()
        if met[0].startswith("\\"):
            continue
        close = re.compile(rf"(?<!`){met[0]}(?!`)").search(line, at)
        if close is None:
            is_open = True
        else:
            at = close.end()
            spans.append((met.start(), at))
    return spans, is_open


def _line(line: str, change: Callable[[str], str]) -> str:
    """A line of prose with `change` applied outside its code spans. **A run that stands open is escaped**, so GitHub
    pairs it with none on a later line, and every span is one both read alike. A span over a `|` may be two cells of
    a table to GitHub, whose code is then none, so one `change` would alter is prose."""
    # Prose and code by turns, prose first and last.
    pieces = []
    at = 0
    for start, end in _spans(line)[0]:
        span = line[start:end]
        if "|" not in span or change(span) == span:
            pieces += [line[at:start], span]
            at = end
    pieces.append(line[at:])
    pieces[::2] = [change(_INLINE.sub(lambda met: met[0].replace("`", "\\`") if met[0][0] == "`" else met[0], prose))
                   for prose in pieces[::2]]

    out = ""
    for piece in pieces:
        # A span `change` made beside another would join its run.
        out += " " + piece if out.endswith("`") and piece.startswith("`") else piece
    return out


def _outside_code(text: str, change: Callable[[str], str]) -> str:
    """`text` with `change` applied to what stands outside its code, which GitHub shows as written. **Where a reader
    of CommonMark would need to know the block a line stands in, the text is written so that it need not**: a fence
    goes to the line's start, where it is one whatever is open around it, and one never closed is closed; and a code
    span wrapped over lines of a paragraph goes onto one, where GitHub shows it the same."""
    out = []
    fence = ""
    lines = re.split(r"\r\n?|\n", text)
    at = 0
    while at < len(lines):
        line = lines[at]
        at += 1
        met = _FENCE.match(line)
        if fence:
            closes = met is not None and met["run"].startswith(fence) and not met["info"].strip(" \t")
            out.append(met["run"] if met is not None and closes else line)
            if closes:
                fence = ""
        elif met is not None:
            fence = met["run"]
            out.append(fence + met["info"])
        else:
            wrapped = line
            end = at
            while _spans(wrapped)[1] and end < min(len(lines), at + WRAPPED) and _CONTINUES.match(lines[end]):
                wrapped = f"{wrapped.rstrip()} {lines[end].lstrip()}"
                end += 1
            if end > at and not _spans(wrapped)[1]:
                line, at = wrapped, end
            out.append(_line(line, change))
    return "\n".join([*out, fence] if fence else out)


def _url(url: str, repository: str) -> str:
    parts = urlsplit(url if "://" in url else f"https://{url}")
    if parts.scheme.lower() != "https":
        return REMOVED
    referenced = _REFERENCING.match(parts.path) if (parts.hostname or "").lower() == "github.com" else None
    if referenced is not None and referenced[1].lower() != repository.lower():
        return _code(url)
    return url


def _links(text: str, repository: str) -> str:
    text = _TARGET.sub(lambda match: "](" + REMOVED if _SCHEMED.match(match[1]) and not
                       _SAFE_TARGET.match(match[1]) else match[0], text)
    return _URL.sub(lambda match: _url(match[0], repository), text)


def _inert(text: str) -> str:
    text = _REFERENCE.sub(lambda match: _code(match[0]), text)
    text = _COMMAND.sub(lambda match: match[1] + _code(match[2]), text)
    return text.replace("<", "&lt;")


def neutral(text: str, repository: str, limit: int) -> str:
    """`text`, which an agent wrote about upstream's work, made safe to post in `repository`: invisible and control
    characters out, links over HTTPS alone, no mention that notifies anyone, no cross-reference written into another
    repository, **no `#12` that links this repository's item of that number** — the number is upstream's tracker's,
    and GitHub would close this repository's item at the merge where a closing word stands before it — no slash
    command, no markup a page would render as HTML, and at most `limit` characters. The characters go first, so
    nothing a later rule reads is spelled around them, then the links, then the rest over what is still prose, then
    the length."""
    text = _CONTROL.sub("", _INVISIBLE.sub("", unicodedata.normalize("NFC", text)))
    text = _outside_code(text, lambda prose: _links(prose, repository))
    # A link made a code span above is code now, which the rules below leave as it is.
    return cut(_outside_code(text, _inert), limit)


def cut(text: str, limit: int) -> str:
    """`text` in at most `limit` characters, said where it was cut, with every fence closed, so nothing after it
    in the comment is swallowed into its block. **At a line's end**, as half a code span is prose."""
    longest = max((len(met["run"]) for line in text.split("\n") if (met := _FENCE.match(line))), default=3)
    if len(text) > limit:
        room = max(0, limit - len(TRUNCATED) - longest - 1)
        text = text[:text.rfind("\n", 0, room + 1) + 1].rstrip("\n") + TRUNCATED
    return _outside_code(text, lambda prose: prose)
