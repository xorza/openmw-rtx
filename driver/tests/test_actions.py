"""The shell of the agents' workflows and of the composite actions they share, run as the runner runs it. It stays
shell, and not the driver's Python: a step is read from the workflow's own commit, where the driver is the working
tree's, which the agent the action cages may have edited."""

import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from collections.abc import Callable
from pathlib import Path

from driver.system import ROOT, on_path, read_text

ACTIONS = ROOT / ".github" / "actions"
UPSTREAM_MERGE = ROOT / ".github" / "workflows" / "upstream.yml"
# What the scripts start: a desk without one of them, Windows' mostly, runs none of this, and CI's checks job all.
NEEDED = ("bash", "git", "jq", "python3")


def script(action: str, step: str | None = None) -> str:
    """The `run` of an action's step, the first one or the one whose `id` is `step`, as the runner hands it to
    bash: the block under `run: |`, its indentation taken off."""
    lines = read_text(ACTIONS / action / "action.yml").splitlines()
    return _block(lines, 0 if step is None else lines.index(f"      id: {step}"))


def job_script(job: str, step: str) -> str:
    """The `run` of the step of `upstream.yml`'s `job` whose `id` is `step`, as `script` gives an action's."""
    lines = read_text(UPSTREAM_MERGE).splitlines()
    return _block(lines, lines.index(f"              id: {step}", lines.index(f"    {job}:")))


def _block(lines: list[str], start: int) -> str:
    at = next(index for index in range(start, len(lines)) if lines[index].strip() == "run: |")
    indent = len(lines[at]) - len(lines[at].lstrip()) + 2
    block = []
    for line in lines[at + 1:]:
        if line.strip() and len(line) - len(line.lstrip()) < indent:
            break
        block.append(line[indent:])
    return "\n".join(block)


def ran(text: str, cwd: Path, **env: str) -> subprocess.CompletedProcess:
    """`text` as a composite action's `shell: bash` runs it."""
    return subprocess.run(["bash", "--noprofile", "--norc", "-e", "-o", "pipefail", "-c", text], cwd=cwd,
                          env={**os.environ, **env}, capture_output=True, text=True, check=False)


@unittest.skipUnless(all(on_path(tool) for tool in NEEDED), f"the actions' shell needs {', '.join(NEEDED)}")
class ActionsTest(unittest.TestCase):
    def folder(self) -> Path:
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        return folder

    def test_the_cage_lets_the_agent_edit_the_tree_and_nothing_past_it(self):
        folder = self.folder()
        done = ran(script("agent", "cage"), folder, GITHUB_OUTPUT=str(folder / "output"))
        self.assertEqual(done.returncode, 0, done.stderr)
        cage = dict(line.split("=", 1) for line in read_text(folder / "output").splitlines())
        settings = json.loads(cage["settings"])
        denied = ["Read(//proc/**)", "Read(~/.claude/**)", "Read(~/.claude.json)", "Read(./.git/**)", "Bash",
                  "NotebookEdit", "Skill", "Agent", "Workflow", "Edit(./.git/**)", "Edit(./.github/**)",
                  "Edit(./.claude/**)", "Edit(./.mcp.json)", "WebFetch", "WebSearch"]
        self.assertEqual(settings["permissions"], {"deny": denied})
        self.assertEqual(cage["tools"], "Read(./**),Grep,Glob,Edit(./**)")
        # No tool the cage allows is one it denies by its bare name.
        self.assertFalse({tool.split("(")[0] for tool in cage["tools"].split(",")} & set(denied))
        self.assertIs(settings["disableAllHooks"], True)
        self.assertEqual(settings["sandbox"], {
            "enabled": True, "failIfUnavailable": True, "allowUnsandboxedCommands": False,
            "network": {"allowedDomains": []},
            "credentials": {"envVars": [{"name": name, "mode": "deny"} for name in (
                "GITHUB_TOKEN", "GH_TOKEN", "CLAUDE_CODE_OAUTH_TOKEN", "ACTIONS_RUNTIME_TOKEN",
                "ACTIONS_ID_TOKEN_REQUEST_TOKEN")]},
        })

    def tree(self) -> Path:
        """A repository mid-merge as an agent leaves one: two files committed, one of them edited since, a file the
        merge adds staged, one the agent wrote, one with a conflict's markers, and a driver whose run would show."""
        tree = self.folder()

        def git(*args: str) -> None:
            subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.org", *args], cwd=tree,
                           check=True, capture_output=True)

        git("init", "--quiet", ".")
        (tree / "kept.txt").write_text("kept\n")
        (tree / "edited.cpp").write_text("int a;\n")
        (tree / "omw").write_text("open('ran.log', 'w')\n")
        git("add", "--all")
        git("commit", "--quiet", "--message", "base")
        (tree / ".git" / "info" / "exclude").write_text("/.upstream-merge/\n")
        (tree / "edited.cpp").write_text("int a = 1;\n")
        (tree / "added.cpp").write_text("int b;\n")
        git("add", "added.cpp")
        (tree / "written.cpp").write_text("int c;\n")
        (tree / "marked.cpp").write_text("<<<<<<< ours\nint d;\n=======\nint e;\n>>>>>>> theirs\n")
        lists = tree / ".upstream-merge"
        lists.mkdir()
        (lists / "added.txt").write_text("added.cpp\n")
        (lists / "conflicts.txt").write_text("edited.cpp\n")
        return tree

    def status(self, tree: Path) -> list[str]:
        return subprocess.run(["git", "status", "--porcelain"], cwd=tree, check=True, capture_output=True,
                              text=True).stdout.splitlines()

    def test_a_removal_goes_only_where_a_list_names_it_though_the_file_is_staged_or_edited(self):
        tree = self.tree()
        # One the merge adds, staged, and one the agent edited, each of which git removes only when forced; one no
        # list names; and one outside the tree.
        (tree / ".upstream-merge" / "removed.txt").write_text("added.cpp\n\nedited.cpp\nkept.txt\n../outside\n")
        done = ran(script("agent-edits"), tree, REMOVABLE="conflicts.txt added.txt")
        self.assertEqual(done.returncode, 0, done.stderr)
        # The driver of the tree the agent edited never ran, or its log would be a file added.
        self.assertEqual(self.status(tree), ["D  edited.cpp", "A  marked.cpp", "A  written.cpp"])

    def test_a_list_that_does_not_name_a_removal_keeps_it_and_no_list_keeps_every_one(self):
        for removable, status in (("added.txt", ["M  edited.cpp", "A  marked.cpp", "A  written.cpp"]),
                                  ("", ["A  added.cpp", "M  edited.cpp", "A  marked.cpp", "A  written.cpp"])):
            with self.subTest(removable=removable):
                tree = self.tree()
                # A path named twice, which a search of the list of removals itself would find.
                (tree / ".upstream-merge" / "removed.txt").write_text("edited.cpp\nadded.cpp\nedited.cpp\n")
                done = ran(script("agent-edits"), tree, REMOVABLE=removable)
                self.assertEqual(done.returncode, 0, done.stderr)
                self.assertEqual(self.status(tree), status)

    def branch(self, driver: str) -> tuple[Path, dict[str, str], Callable[..., str]]:
        """A checkout of master beside its remote, as the job that lays a branch out has one, with the branch's bundle
        where the artifact puts it: the branch adds `added.cpp`, edits `edited.cpp`, deletes `gone.cpp` and leaves
        markers in `marked.cpp`, and master moved on since, in `moved.txt`. With it the step's environment, git's
        settings out of the workflow, and git in the checkout. `driver` is the tree's `omw`."""
        folder = self.folder()
        settings = dict(re.findall(r"(?m)^    (GIT_\w+): (.*)$", read_text(UPSTREAM_MERGE)))
        env = {name: value.strip('"') for name, value in settings.items()}
        env |= {"RUNNER_TEMP": str(folder), "BRANCH": "upstream-merge/1", "PUSHED": ""}
        self.assertEqual(env["GIT_CONFIG_COUNT"], str(sum(name.startswith("GIT_CONFIG_KEY_") for name in env)))
        checkout = folder / "checkout"

        def git(*args: str) -> str:
            return subprocess.run(["git", *args], cwd=checkout, env={**os.environ, **env}, check=True,
                                  capture_output=True, text=True).stdout

        def commit(message: str, files: dict[str, str]) -> None:
            for name, text in files.items():
                (checkout / name).write_text(text)
            git("add", "--all")
            git("commit", "--quiet", "--message", message)

        checkout.mkdir()
        git("init", "--quiet", "--initial-branch=master", ".")
        commit("base", {"omw": driver, "kept.cpp": "kept\n", "edited.cpp": "one\n", "gone.cpp": "gone\n",
                        "marked.cpp": "one\n", "moved.txt": "one\n"})
        git("checkout", "--quiet", "-b", env["BRANCH"])
        (checkout / "gone.cpp").unlink()
        commit("the merge", {"added.cpp": "raw\n", "edited.cpp": "raw\n",
                             "marked.cpp": "<<<<<<< ours\nraw\n=======\n>>>>>>> theirs\n"})
        (folder / "laid-out").mkdir()
        git("bundle", "create", "--quiet", str(folder / "laid-out" / "branch.bundle"),
            f"refs/heads/{env['BRANCH']}", "^master")
        env["TIP"] = git("rev-parse", "HEAD").strip()
        git("checkout", "--quiet", "master")
        commit("master moved", {"moved.txt": "two\n"})
        git("clone", "--quiet", "--bare", ".", str(folder / "remote.git"))
        git("reset", "--quiet", "--hard", "HEAD~1")
        git("remote", "add", "origin", str(folder / "remote.git"))
        git("branch", "--quiet", "-D", env["BRANCH"])
        return checkout, env, git

    def resolved(self, agent: Callable[[Path], None]) -> tuple[subprocess.CompletedProcess, Path]:
        """The merge job from what its agent reads to its bundle, over a merge git left in the middle, with `agent` in
        the agent's place. The last step that ran, and the folder of what it hands on."""
        folder = self.folder()
        tree = folder / "tree"
        tree.mkdir()
        settings = dict(re.findall(r"(?m)^    (GIT_\w+): (.*)$", read_text(UPSTREAM_MERGE)))
        env = {name: value.strip('"') for name, value in settings.items()}
        env |= {"RUNNER_TEMP": str(folder), "GITHUB_OUTPUT": str(folder / "output"), "BRANCH": "merge",
                "REMOVABLE": "conflicts.txt added.txt"}

        def git(*args: str, check: bool = True) -> None:
            subprocess.run(["git", *args], cwd=tree, env={**os.environ, **env}, check=check, capture_output=True)

        def commit(files: dict[str, str | None]) -> None:
            for name, text in files.items():
                if text is None:
                    (tree / name).unlink()
                else:
                    (tree / name).write_text(text)
            git("add", "--all")
            git("commit", "--quiet", "--message", "a side")

        lines = "one\n2\n3\n4\n5\n6\nseven\n"
        fork, upstream = lines.replace("one", "fork"), lines.replace("one", "upstream")
        clean = lines.replace("seven", "upstream")
        git("init", "--quiet", "--initial-branch=master", ".")
        commit({"omw": "", **dict.fromkeys(("both", "ours", "kept", "gone", "clean", "undone"), lines)})
        git("checkout", "--quiet", "-b", "upstream")
        commit({"both": upstream, "ours": upstream, "kept": None, "gone": upstream, "clean": clean, "undone": clean,
                "added": "new\n", "taken": "new\n"})
        git("checkout", "--quiet", "master")
        commit({"both": fork, "ours": fork, "kept": fork, "gone": None, "clean": fork, "undone": fork})
        git("update-ref", "refs/remotes/origin/master", "HEAD")
        git("checkout", "--quiet", "-b", "merge")
        git("merge", "--no-commit", "upstream", check=False)
        (tree / ".git" / "info" / "exclude").write_text("/UPSTREAM-MERGE.md\n/.upstream-merge/\n")

        done = ran(job_script("merge", "read"), tree, **env)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(read_text(tree / ".upstream-merge" / "conflicts.txt").split(),
                         ["both", "gone", "kept", "ours"])
        agent(tree)
        done = ran(script("agent-edits"), tree, **env)
        self.assertEqual(done.returncode, 0, done.stderr)
        return ran(job_script("merge", "bundle"), tree, **env), folder

    def test_the_review_is_told_of_every_file_the_agent_decided(self):
        lines = "fork\n2\n3\n4\n5\n6\nseven\n"

        def agent(tree: Path) -> None:
            # Both sides; the fork's own, whole; a file git merged clean put back to the fork's; two deletions, of a
            # conflict and of a file the merge adds. `kept` stays as git left it, the fork's edit over a deletion.
            (tree / "both").write_text(lines.replace("fork", "fork and upstream"))
            (tree / "ours").write_text(lines)
            (tree / "undone").write_text(lines)
            (tree / ".upstream-merge" / "removed.txt").write_text("gone\nadded\n")
            # A list the agent emptied takes nothing from the review's.
            (tree / ".upstream-merge" / "conflicts.txt").write_text("gone\n")
            (tree / "UPSTREAM-MERGE.md").write_text("resolved\n")

        done, folder = self.resolved(agent)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(read_text(folder / "upstream-merge" / "edited.txt").splitlines(),
                         ["added", "both", "gone", "kept", "ours", "undone"])
        self.assertEqual(read_text(folder / "output"), "bundled=true\nstate=finished\n")

    def test_a_merge_the_agent_never_changed_is_not_handed_on_and_one_it_left_half_done_is(self):
        done, folder = self.resolved(lambda tree: None)
        self.assertEqual(done.returncode, 1)
        self.assertIn("::error::the agent changed nothing and wrote no report", done.stdout)
        self.assertFalse((folder / "output").exists())

        def stopped(tree: Path) -> None:
            (tree / "ours").write_text("fork\n")

        done, folder = self.resolved(stopped)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(read_text(folder / "output"), "bundled=true\nstate=unfinished\n")
        self.assertEqual(read_text(folder / "upstream-merge" / "edited.txt").split(), ["both", "gone", "kept", "ours"])

    # A driver that lays a file out by writing `laid out` into it, and refuses nothing.
    FORMATS = ("import pathlib, sys\nassert sys.argv[1] == 'format'\n"
               "for name in sys.argv[2:]: pathlib.Path(name).write_text('laid out\\n')\n")

    def test_every_file_the_branch_changes_is_laid_out_and_the_branch_stands_on_master_as_it_is(self):
        checkout, env, git = self.branch(self.FORMATS)
        done = ran(script("laid-out"), checkout, **env)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertNotIn("::warning::", done.stdout)
        bundle = str(Path(env["RUNNER_TEMP"]) / "laid-out" / "branch.bundle")
        git("checkout", "--quiet", "master")
        git("fetch", "--quiet", bundle, f"refs/heads/{env['BRANCH']}")
        held = {name: git("show", f"FETCH_HEAD:{name}") for name in git(
            "ls-tree", "-r", "--name-only", "FETCH_HEAD").splitlines() if name != "omw"}
        self.assertEqual(held, {
            # What the merge adds and what it edits, though no agent touched either; not the markers, which a format
            # would reflow, and not what the merge left alone.
            "added.cpp": "laid out\n", "edited.cpp": "laid out\n", "kept.cpp": "kept\n",
            "marked.cpp": "<<<<<<< ours\nraw\n=======\n>>>>>>> theirs\n",
            "moved.txt": "two\n"})
        self.assertEqual(git("log", "--first-parent", "--format=%s|%an", "FETCH_HEAD").splitlines(), [
            f"Merge remote-tracking branch 'origin/master' into {env['BRANCH']}|github-actions[bot]",
            "Lay out the upstream merge|github-actions[bot]", "the merge|github-actions[bot]",
            "base|github-actions[bot]"])

    def test_a_pushed_branch_s_bundle_builds_on_the_commit_it_stands_at(self):
        checkout, env, git = self.branch(self.FORMATS)
        git("fetch", "--quiet", str(Path(env["RUNNER_TEMP"]) / "laid-out" / "branch.bundle"),
            f"refs/heads/{env['BRANCH']}")
        git("push", "--quiet", "origin", f"FETCH_HEAD:refs/heads/{env['BRANCH']}")
        done = ran(script("laid-out"), checkout, **{**env, "PUSHED": env["TIP"]})
        self.assertEqual(done.returncode, 0, done.stderr)
        asked = git("bundle", "verify", str(Path(env["RUNNER_TEMP"]) / "laid-out" / "branch.bundle"))
        self.assertIn(env["TIP"], asked.split("requires", 1)[1])

    def test_a_format_that_fails_is_said_and_holds_up_no_branch(self):
        checkout, env, git = self.branch("raise SystemExit(1)\n")
        done = ran(script("laid-out"), checkout, **env)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("::warning::omw format failed", done.stdout)
        self.assertEqual(git("log", "--first-parent", "--format=%s").splitlines()[1:], ["the merge", "base"])

    def stub_curl(self, folder: Path, answers: list[tuple[str, str | None]]) -> dict[str, str]:
        """A `curl` in `folder` that keeps the line of each call in `calls` and answers each in turn with a status
        and a body, or with no body and a failure, as for a server never reached; the environment that finds it."""
        (folder / "bin").mkdir()
        curl = folder / "bin" / "curl"
        curl.write_text("""#!/usr/bin/env bash
echo "$*" >> "$STUB/calls"
at=$(wc -l < "$STUB/calls")
cat "$STUB/status$at"
if [ ! -f "$STUB/body$at" ]; then exit 7; fi
while [ $# -gt 0 ]; do
  if [ "$1" = -o ]; then cp "$STUB/body$at" "$2"; fi
  shift
done
""")
        curl.chmod(0o755)
        for at, (status, body) in enumerate(answers, 1):
            (folder / f"status{at}").write_text(status)
            if body is not None:
                (folder / f"body{at}").write_text(body)
        return {"STUB": str(folder), "PATH": f"{folder / 'bin'}{os.pathsep}{os.environ['PATH']}"}

    def exchange(self, answers: list[tuple[str, str | None]],
                 identity: bool = True) -> tuple[subprocess.CompletedProcess, Path]:
        """`app-token`'s script against a `curl` that answers each call in turn (`stub_curl`); the folder holds its
        `calls` and the step's `output`."""
        folder = self.folder()
        env = {**self.stub_curl(folder, answers), "RUNNER_TEMP": str(folder), "GITHUB_OUTPUT": str(folder / "output"),
               "ACTIONS_ID_TOKEN_REQUEST_URL": "", "ACTIONS_ID_TOKEN_REQUEST_TOKEN": ""}
        if identity:
            env |= {"ACTIONS_ID_TOKEN_REQUEST_URL": "https://id.example/token?v=1",
                    "ACTIONS_ID_TOKEN_REQUEST_TOKEN": "request-secret"}
        done = ran(script("app-token"), folder, **env)
        self.assertFalse((folder / "app-token-answer").exists(), "an answer was left on the disk")
        return done, folder

    def test_the_exchange_hands_the_run_s_identity_to_the_app_s_service_and_masks_both_tokens(self):
        # Under either name the action has read it by, and with any status of success.
        for field, status in (("token", "200"), ("app_token", "200"), ("token", "201")):
            with self.subTest(field=field, status=status):
                done, folder = self.exchange([("200", '{"value": "the-identity"}'),
                                              (status, f'{{"{field}": "the-app"}}')])
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                self.assertEqual(done.stdout.splitlines(), ["::add-mask::the-identity", "::add-mask::the-app"])
                self.assertEqual(read_text(folder / "output"), "token=the-app\n")
                asked, exchanged = read_text(folder / "calls").splitlines()
                self.assertIn("Authorization: bearer request-secret", asked)
                self.assertTrue(asked.endswith("https://id.example/token?v=1&audience=claude-code-github-action"))
                self.assertIn("-X POST -H Authorization: Bearer the-identity", exchanged)
                self.assertTrue(exchanged.endswith("https://api.anthropic.com/api/github/github-app-token-exchange"))

    def test_an_exchange_that_fails_says_which_half_refused_with_what_status_and_in_whose_words(self):
        identity = ("200", '{"value": "the-identity"}')
        told = "compare this step with src/github/token.ts as the action has it now"
        cases = [
            # No identity to ask with: nothing is asked.
            ([], False, 0, "::error::the run has no identity to exchange for the app's token: its job lacks "
                           "id-token: write"),
            ([("403", '{"message": "denied"}\n')], True, 1,
             '::error::GitHub gave the run no identity token to exchange (HTTP 403): {"message": "denied"} '),
            ([identity, ("401", "Invalid\r\naudience")], True, 2,
             "::error::the Claude GitHub App's exchange gave no token (HTTP 401): Invalid  audience. The exchange is "
             f"the pinned claude-code-action's own and no documented interface: {told}"),
            # A service never reached answers nothing: not the identity's answer, left from the call before.
            ([identity, ("000", None)], True, 2,
             "::error::the Claude GitHub App's exchange gave no token (HTTP 000): . The exchange is the pinned "
             f"claude-code-action's own and no documented interface: {told}"),
            # An answer that may hold the token under another name: its fields are named, and no value is printed.
            ([identity, ("200", '{"renamed": "a-secret", "expires": 1}')], True, 2,
             "::error::the Claude GitHub App's exchange gave no token (HTTP 200): an answer that holds none, of the "
             "fields expires, renamed. The exchange is the pinned claude-code-action's own and no documented "
             f"interface: {told}"),
            ([identity, ("200", "<html>")], True, 2,
             "::error::the Claude GitHub App's exchange gave no token (HTTP 200): an answer that holds none, of the "
             "fields of no JSON object. The exchange is the pinned claude-code-action's own and no documented "
             f"interface: {told}"),
        ]
        for answers, has_identity, calls, said in cases:
            with self.subTest(said=said[:60]):
                done, folder = self.exchange(answers, has_identity)
                self.assertEqual(done.returncode, 1)
                self.assertEqual(done.stdout.splitlines()[-1], said)
                self.assertNotIn("a-secret", done.stdout + done.stderr)
                self.assertNotIn("the-identity", done.stdout.splitlines()[-1])
                self.assertFalse((folder / "output").exists(), "a failed exchange gave a token")
                held = folder / "calls"
                self.assertEqual(len(read_text(held).splitlines()) if held.exists() else 0, calls)

    def test_a_token_is_given_back_to_github_and_a_failure_to_does_not_fail_the_step(self):
        for answer in (("204", ""), ("000", None)):
            with self.subTest(status=answer[0]):
                folder = self.folder()
                done = ran(script("app-token-revoke"), folder, **self.stub_curl(folder, [answer]),
                           APP_TOKEN="the-app", GITHUB_API_URL="https://api.example")
                self.assertEqual(done.returncode, 0, done.stderr)
                called = read_text(folder / "calls").splitlines()
                self.assertEqual(len(called), 1)
                self.assertIn("-X DELETE", called[0])
                self.assertIn("Authorization: Bearer the-app", called[0])
                self.assertTrue(called[0].endswith("https://api.example/installation/token"))
