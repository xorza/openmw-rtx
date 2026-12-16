"""`omw [flavour] remote <host> <verb> [args]` on a Windows host: the tree's own clone there takes this commit, builds
it there with MSVC, and runs the verb in the logged-on user's session, the one place a run on Windows has a surface a
swapchain takes (`docs/research/2026-11-01-windows-tests-over-ssh.md`). The files the line names are brought back.

**Started by an interactive scheduled task**, since a process SSH starts has no desktop; the task's script writes the
run's output and its exit status to files this side waits on, a bounded while, as the task has no console to read.

**The task states its priority**, since the scheduler's default is a background task's: a process in the below-normal
class at low I/O priority and memory priority 2, where every frame time, working set and paging figure taken is of
work the system holds back (`task_definition`).

The run's folder, its script, task, log and status beside the files the line names, is kept as `remoterun` says."""

import base64
import subprocess
import time
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path, PureWindowsPath
from xml.sax.saxutils import escape

from omw import remoterun
from omw.remoteended import Fetched, RemoteEnded, fetched, remove_files
from omw.remoterun import RunFolder
from omw.system import ROOT, Refusal, output, run, status

SSH = ("-o", "BatchMode=yes")

# Where the trees' clones stand on the host, from the user's profile: **a clone a tree of this desk, under its folder's
# name**, so two trees' commits each build in a folder of their own and an A/B of them builds neither again.
CLONES = PureWindowsPath("Projects")

# The interactive task every run is started by, made for each and deleted once it ends.
TASK = "omw-remote"

# The task's priority, of the scheduler's 0 to 10: the highest that is an interactive program's own, the normal
# priority class at normal I/O and memory priority, as the desktop's shell runs. Its default 7 is a background task's
# (https://learn.microsoft.com/en-us/windows/win32/taskschd/taskschedulerschema-priority-settingstype-element).
TASK_PRIORITY = 4

# How long a run may take before this side stops waiting: the longest tour flown there took about an hour.
RUN_LIMIT_S = 4 * 60 * 60

# How often the host is asked whether the run ended.
POLL_S = 20


def is_windows(probe: str) -> bool:
    """Whether a host answered `echo %OS%` as cmd does on Windows, where a POSIX shell echoes it back."""
    return probe.strip() == "Windows_NT"


def cmd_quote(word: str) -> str:
    """`word` as one argument of a cmd line: quoted where it holds a space, a quote or a cmd operator, its quotes
    doubled as the C runtime reads them."""
    if word and not any(c in word for c in ' \t"&|<>^%'):
        return word
    return '"' + word.replace('"', '""').replace("%", "%%") + '"'


@dataclass(frozen=True)
class WindowsRun:
    """A run's folder on the host, with the files the task reads and writes beside the ones the line names."""
    files: RunFolder[PureWindowsPath]

    @property
    def folder(self) -> PureWindowsPath:
        return self.files.folder

    @property
    def script(self) -> PureWindowsPath:
        return self.folder / "run.cmd"

    @property
    def task(self) -> PureWindowsPath:
        return self.folder / "task.xml"

    @property
    def log(self) -> PureWindowsPath:
        return self.folder / "log.txt"

    @property
    def done(self) -> PureWindowsPath:
        return self.folder / "done.txt"


def windows_script(build: PureWindowsPath, run_: WindowsRun, verb: str, args: list[str],
                   env: list[tuple[str, str]]) -> str:
    """The batch file the task runs: the environment the line names, then the harness's `verb` in `build`, its
    output into the run's log and its status into the file this side waits on, last, so its presence is the end."""
    lines = ["@echo off", f"cd /d {cmd_quote(str(build))}"]
    lines += [f'set "{name}={value}"' for name, value in env]
    command = " ".join(cmd_quote(word) for word in ["openmw-rtxtool.exe", verb, *args])
    lines.append(f"{command} > {cmd_quote(str(run_.log))} 2>&1")
    lines.append(f"echo %ERRORLEVEL% > {cmd_quote(str(run_.done))}")
    return "\r\n".join(lines) + "\r\n"


def task_definition(script: PureWindowsPath) -> str:
    """The task that runs `script`, as `schtasks /create /xml` reads it: in the session of whoever is logged on, at
    `TASK_PRIORITY`, started by `schtasks /run` alone, so it names no time to fire at. **No XML declaration**:
    `schtasks` refuses one that names the encoding these bytes are in."""
    return f"""<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <Principals>
    <Principal id="Author">
      <LogonType>InteractiveToken</LogonType>
    </Principal>
  </Principals>
  <Settings>
    <Priority>{TASK_PRIORITY}</Priority>
  </Settings>
  <Actions Context="Author">
    <Exec>
      <Command>{escape(str(script))}</Command>
    </Exec>
  </Actions>
</Task>
"""


def sweep_line(runs: PureWindowsPath) -> str:
    """The line that removes each run's folder in `runs` made more than `remoterun.STALE_S` ago, by the name a run's
    folder takes and nothing else that stands there. A file a live process holds stays, and its folder with it, for
    the next sweep; **silent where it cannot remove**, as a sweep is no part of the run it starts."""
    literal = str(runs).replace("'", "''")
    # `\A` and `\z` where a caret would be cmd's escape.
    named = rf"\A[0-9a-f]{{{remoterun.NAME_DIGITS}}}\z"
    return (f"powershell -NoProfile -Command \"Get-ChildItem -Directory -LiteralPath '{literal}' "
            f"-ErrorAction SilentlyContinue | Where-Object {{ $_.Name -match '{named}' "
            f"-and $_.CreationTime -lt (Get-Date).AddSeconds(-{remoterun.STALE_S}) }} "
            "| Remove-Item -Recurse -Force -ErrorAction SilentlyContinue\"")


def scp_path(host: str, path: PureWindowsPath) -> str:
    """`path` on `host` as scp names it: forward slashes, which Windows' OpenSSH reads, the drive kept."""
    return f"{host}:{path.as_posix()}"


class WindowsHost:
    """A Windows host reached over SSH, every command run by its cmd."""

    def __init__(self, ssh: str, scp: str, host: str):
        self.ssh, self.scp, self.host = ssh, scp, host
        self.profile = PureWindowsPath(self.cmd("echo %USERPROFILE%").strip())

    def cmd(self, line: str) -> str:
        return output([self.ssh, *SSH, self.host, line])

    def call(self, line: str) -> int:
        return subprocess.run([self.ssh, *SSH, self.host, line], check=False).returncode

    def asked_for(self, path: PureWindowsPath) -> int:
        """0 where `path` stands on the host, 1 where it does not, and ssh's own status where it could not ask."""
        return self.call(f"if exist {cmd_quote(str(path))} (exit 0) else (exit 1)")

    def exists(self, path: PureWindowsPath) -> bool:
        return self.asked_for(path) == 0

    def put(self, local: Path, remote: PureWindowsPath) -> None:
        run([self.scp, "-q", *SSH, "-r", str(local), scp_path(self.host, remote)])

    def fetch(self, remote: PureWindowsPath, local: Path) -> Fetched:
        """`remote` into the folder `local`, asked of the host first whether the run wrote it."""
        return fetched(self.asked_for(remote), lambda: subprocess.run(
            [self.scp, "-q", *SSH, "-r", scp_path(self.host, remote), str(local)], check=False).returncode)

    def write(self, remote: PureWindowsPath, text: str) -> None:
        """`text` into `remote`, through PowerShell, which decodes it whole where cmd's echo splits lines and quotes."""
        encoded = base64.b64encode(text.encode()).decode()
        self.cmd(f"powershell -NoProfile -Command \"[IO.File]::WriteAllBytes('{remote}', "
                 f"[Convert]::FromBase64String('{encoded}'))\"")


def bring_commit(host: WindowsHost, tree: PureWindowsPath, git: Callable[[list[str]], str]) -> str:
    """This commit into the host's clone, checked out detached: what its clone lacks comes as a bundle, which needs
    no Git server on either machine, and a commit it holds already comes as nothing, an ancestor of what it stands at
    among them, whose bundle would be empty. The fetch forces `refs/omw/remote`, which names only the commit last
    brought and so stands on another line whenever two trees run there. Refuses a clone with changes of its own, which
    the checkout would carry along."""
    commit = git(["rev-parse", "HEAD"]).strip()
    if host.cmd(f"cd /d {cmd_quote(str(tree))} && git status --porcelain").strip():
        raise Refusal(f"remote: {host.host}'s clone at {tree} has changes of its own; commit or drop them there")
    theirs = host.cmd(f"cd /d {cmd_quote(str(tree))} && git rev-parse HEAD").strip()
    # The object alone, as cmd reads a caret as its escape and `^{commit}` would reach git without it.
    held = host.call(f"cd /d {cmd_quote(str(tree))} && git cat-file -e {commit}") == 0
    if theirs != commit and not held:
        known = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{theirs}^{{commit}}"],
                               check=False, stderr=subprocess.DEVNULL).returncode == 0
        bundle = ROOT / "out" / "omw-remote.bundle"
        span = [f"{theirs}..HEAD"] if known else ["HEAD"]
        run(["git", "-C", str(ROOT), "bundle", "create", str(bundle), *span])
        remote_bundle = host.profile.joinpath(*remoterun.RUNS, "omw-remote.bundle")
        host.cmd(f"if not exist {cmd_quote(str(remote_bundle.parent))} mkdir {cmd_quote(str(remote_bundle.parent))}")
        host.put(bundle, remote_bundle)
        bundle.unlink()
        host.cmd(f"cd /d {cmd_quote(str(tree))} && git fetch -q {cmd_quote(str(remote_bundle))} +HEAD:refs/omw/remote")
        host.cmd(f"del /q {cmd_quote(str(remote_bundle))}")
    if theirs != commit:
        host.cmd(f"cd /d {cmd_quote(str(tree))} && git checkout -q --detach {commit}")
    return commit


def remote_windows(ssh: str, scp: str, host_name: str, flavour: str, verb: str, args: list[str],
                   env: list[tuple[str, str]], outputs: list[Path], inputs: list[Path],
                   git: Callable[[list[str]], str]) -> RemoteEnded:
    """The run on a Windows host: `args` as `remote_line` made them, their paths mapped into the run's folder there."""
    host = WindowsHost(ssh, scp, host_name)
    tree = host.profile / CLONES / ROOT.name
    if not host.exists(tree / ".git"):
        raise Refusal(f"remote: {host_name} has no clone at {tree} for this tree: make one there, a `git clone` of "
                      f"another tree's clone with its out\\deps")
    commit = bring_commit(host, tree, git)
    print(f"remote: {host_name} builds {commit[:10]}", flush=True)
    if host.call(f"cd /d {cmd_quote(str(tree))} && omw.cmd {flavour} build openmw-rtxtool") != 0:
        raise Refusal(f"remote: the build on {host_name} failed, as it says above")

    runs = host.profile.joinpath(*remoterun.RUNS)
    host.call(sweep_line(runs))
    files = RunFolder(runs / remoterun.new_name(), (*outputs, *inputs))
    run_ = WindowsRun(files)
    # Once each, as cmd's mkdir refuses a folder that stands; it makes the folders above.
    host.cmd("mkdir " + " ".join(cmd_quote(str(folder)) for folder in files.folders()))
    for path in inputs:
        host.put(path, files.mapped(path))

    line = files.args(args)
    host.write(run_.script, windows_script(tree / "out" / flavour, run_, verb, line, env))
    host.write(run_.task, task_definition(run_.script))
    host.cmd(f"schtasks /create /tn {TASK} /xml {cmd_quote(str(run_.task))} /f")
    remove_files(outputs)
    host.cmd(f"schtasks /run /tn {TASK}")
    print(f"remote: {verb} runs in {host_name}'s session, its output in {run_.log}", flush=True)

    try:
        waited = 0
        while not host.exists(run_.done):
            if waited >= RUN_LIMIT_S:
                raise Refusal(f"remote: {host_name}'s run did not end in {RUN_LIMIT_S} s; its output is {run_.log}")
            time.sleep(POLL_S)
            waited += POLL_S
    finally:
        # Deleted however the wait ends: the next run makes its own, and one left standing starts this run's script
        # again for whoever runs it by hand.
        host.cmd(f"schtasks /delete /tn {TASK} /f")

    code = int(host.cmd(f"type {cmd_quote(str(run_.done))}").strip() or "1")
    print(host.cmd(f"type {cmd_quote(str(run_.log))}"), end="", flush=True)
    ended = RemoteEnded(status(code), tuple((path, host.fetch(files.mapped(path), path.parent)) for path in outputs))
    remoterun.clear(ended, f"{run_.folder} on {host_name}",
                    lambda: host.call(f"rmdir /s /q {cmd_quote(str(run_.folder))}"))
    return ended
