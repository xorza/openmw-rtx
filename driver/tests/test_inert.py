import contextlib
import io
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from driver import inert
from driver.inert import BODY, REMOVED, TRUNCATED, cut, neutral

REPO = "o/r"


class NeutralTest(unittest.TestCase):
    def test_mentions_references_numbers_and_commands_are_inert(self):
        self.assertEqual(neutral("ask @someone now", REPO, 100), "ask ` @someone ` now")
        self.assertEqual(neutral("mail a@b.com", REPO, 100), "mail a@b.com")
        self.assertEqual(neutral("see other/repo#12 and #12", REPO, 100), "see ` other/repo#12 ` and ` #12 `")
        self.assertEqual(neutral("/approve\nnot /here", REPO, 100), "` /approve `\nnot /here")
        self.assertEqual(neutral("<img src=x onerror=y>", REPO, 100), "&lt;img src=x onerror=y>")
        self.assertEqual(neutral("a\x00b​c", REPO, 100), "abc")

    def test_upstream_s_numbers_link_nothing_of_this_repository(self):
        self.assertEqual(neutral("Fixes #12, see GH-3 and `#4`", REPO, 100), "Fixes ` #12 `, see ` GH-3 ` and `#4`")
        fenced = "```\nabc123 Fix #7\n```"
        untouched = f"# 12 trees\n&#35; a#1\n{fenced}"
        self.assertEqual(neutral(untouched, REPO, 100), untouched)
        # A number spelled around an invisible character is one once the character is out.
        self.assertEqual(neutral("Closes #​12", REPO, 100), "Closes ` #12 `")
        # A cross-reference's span stays whole though a number stands in it.
        self.assertEqual(neutral("see a/b.#1 and x/y#2", REPO, 100), "see ` a/b.#1 ` and ` x/y#2 `")

    def test_code_stays_as_written(self):
        self.assertEqual(neutral("`@x <b>` and @y", REPO, 100), "`@x <b>` and ` @y `")
        fenced = "```\n@x <b> /cmd #3\n```"
        self.assertEqual(neutral(fenced, REPO, 100), fenced)

    def test_code_is_what_github_reads_as_code_and_the_rest_is_inert(self):
        cases = [
            # Escaped backticks open no span.
            ("\\`@x\\` hi", "\\` ` @x `\\` hi"),
            ("\\\\`@x` @y", "\\\\`@x` ` @y `"),
            # A span is a run to the next run as long, and one no run of its line closes is no span.
            ("``@x` y`` @z", "``@x` y`` ` @z `"),
            ("`a\n@x", "\\`a\n` @x `"),
            # One wrapped over a paragraph's lines goes onto one line, and what follows it is prose.
            ("`a\n` @x `b`", "`a ` ` @x ` `b`"),
            ("- so `T& a =\n  as<T>();` @x\nb", "- so `T& a = as<T>();` ` @x `\nb"),
            ("`a\nb\n@x` c", "`a b @x` c"),
            # Not past the paragraph, nor into the next item of a list or a fence.
            ("`a\n\n@x`", "\\`a\n\n` @x `\\`"),
            ("- `a\n- @x`", "- \\`a\n- ` @x `\\`"),
            ("`a\n```\n@x`\n```", "\\`a\n```\n@x`\n```"),
            # A shorter run, or one with words after it, closes no fence.
            ("````\n```\n@x\n````\n@y", "````\n```\n@x\n````\n` @y `"),
            ("```\n``` a\n@x\n```\n@y", "```\n``` a\n@x\n```\n` @y `"),
            ("```\n~~~\n@x\n```\n@y", "```\n~~~\n@x\n```\n` @y `"),
            # Four spaces in, a fence is one only inside a list: at the line's start it is one anywhere.
            ("a\n    ```\n@x\n    ```\n@y", "a\n```\n@x\n```\n` @y `"),
            # An info string with a backtick opens nothing.
            ("``` a`b\n@x", "\\`\\`\\` a\\`b\n` @x `"),
            # A fence behind a list's marker is none, and what stands under it is prose.
            ("- ``` c\n  @x", "- \\`\\`\\` c\n  ` @x `"),
            # A table parts a span at its bar; one with nothing live in it stands.
            ("| `a | @x ` |", "| \\`a | ` @x ` \\` |"),
            ("`a|b` @x", "`a|b` ` @x `"),
            # A span beside a span stays its own.
            ("`a`@x", "`a` ` @x `"),
            # What is glued to a reference goes with it.
            ("@a/b#1 and #1#2", "` @a/b#1 ` and ` #1#2 `"),
        ]
        for text, wanted in cases:
            with self.subTest(text=text):
                self.assertEqual(neutral(text, REPO, 200), wanted)
                # Read again, nothing is left to change.
                self.assertEqual(neutral(wanted, REPO, 200), wanted)

    def test_links(self):
        self.assertEqual(neutral("[a](javascript:alert(1))", REPO, 100), f"[a]({REMOVED}))")
        self.assertEqual(neutral("http://example.org/x", REPO, 100), REMOVED)
        # Any host over HTTPS stands: a report cites wherever a source is.
        self.assertEqual(neutral("https://example.org/paper.pdf", REPO, 100), "https://example.org/paper.pdf")
        self.assertEqual(neutral("https://github.com/o/r/issues/3", REPO, 100), "https://github.com/o/r/issues/3")
        self.assertEqual(neutral("https://github.com/x/y/issues/3", REPO, 100), "` https://github.com/x/y/issues/3 `")
        self.assertEqual(neutral("https://github.com/x/y/blob/main/a.cpp", REPO, 100),
                         "https://github.com/x/y/blob/main/a.cpp")

    def test_the_verb_prints_a_report_made_safe_to_post_and_cut_to_a_body(self):
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        report = folder / "report.md"
        fenced = "```\nabc123 Fix #7 by @her\n```"
        written = f"Closes #12 for @him, s​ecret, <b>\n{fenced}\n"
        # A byte that is no UTF-8, as an agent's file may hold, and more than a body takes.
        report.write_bytes(written.encode() + b"\xff" + b"x" * BODY)
        said = io.TextIOWrapper(io.BytesIO(), encoding="utf-8")
        with mock.patch.dict(inert.os.environ, {"GITHUB_REPOSITORY": REPO}), contextlib.redirect_stdout(said):
            self.assertEqual(inert.inert([str(report)]), 0)
        said.flush()
        text = said.buffer.getvalue().decode()
        self.assertTrue(text.startswith(f"Closes ` #12 ` for ` @him `, secret, &lt;b>\n{fenced}\n"), text[:120])
        self.assertTrue(text.endswith(TRUNCATED))
        self.assertLessEqual(len(text), BODY)

    def test_cut_bounds_and_closes(self):
        # A fence opened and never closed would swallow the template's footer into its block.
        self.assertEqual(cut("text\n```\ncode", 100), "text\n```\ncode\n```")
        self.assertEqual(cut("text\n~~~\ncode", 100), "text\n~~~\ncode\n~~~")
        # At the end of the last line that fits, as half a code span is prose: of 100, the notice and room to close a
        # fence of three leave the lines this many characters.
        room = 100 - len(TRUNCATED) - 4
        self.assertEqual(cut("x" * (room - 1) + "\n`@y`" + "z" * 100, 100), "x" * (room - 1) + TRUNCATED)
        self.assertEqual(cut("x" * room + "\n" + "z" * 100, 100), "x" * room + TRUNCATED)
        self.assertEqual(cut("x\n" + "y" * (room - 1) + "\n" + "z" * 100, 100), "x" + TRUNCATED)
        # A fence cut open is closed, by as many as opened it.
        fenced = cut("`````\n" + "x\n" * 100, 100)
        self.assertTrue(fenced.startswith("`````\nx\n"), fenced)
        self.assertTrue(fenced.endswith(TRUNCATED + "\n`````"), fenced)
        self.assertLessEqual(len(fenced), 100)
        self.assertEqual(cut("x" * 100, 100), "x" * 100)
