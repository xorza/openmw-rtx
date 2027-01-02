"""`omw [flavour] remote <host> <verb> [args]` on a Windows host: the tree's own clone there takes this commit, builds
it there with MSVC, and runs the verb in the logged-on user's session, the one place a run on Windows has a surface a
swapchain takes (`.notes/research/2026-11-01-windows-tests-over-ssh.md`). The files the line names are brought back.

**Started by an interactive scheduled task**, since a process SSH starts has no desktop; the task's script writes the
run's output and its exit status to files this side waits on, a bounded while, as the task has no console to read. **It
says that it started**, since a task may never: nobody is logged on, or a setting of the machine's holds it back.

**The task states its priority**, since the scheduler's default is a background task's: a process in the below-normal
class at low I/O priority and memory priority 2, where every frame time, working set and paging figure taken is of
work the system holds back (`task_definition`).

The run's folder, its script, task, log and status beside the files the line names, is kept as `remoterun` says."""

import base64
import subprocess
import tempfile
import time
from dataclasses import dataclass
from functools import cached_property
from pathlib import Path, PureWindowsPath
from xml.sax.saxutils import escape

from driver import remoterun
from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.remoteended import Fetched, RunEnd, fetched, remove_files
from driver.remotehost import HELD, LOCK, SSH, SSH_FAILED, TAKEN, RemoteLine, held, settle
from driver.remoterun import RunFolder
from driver.system import ROOT, Refusal, output, run

# Where the trees' clones stand on the host, from the user's profile: **a clone a tree of this desk, under its folder's
# name**, so two trees' commits each build in a folder of their own and an A/B of them builds neither again.
CLONES = PureWindowsPath("Projects")

# The interactive task a run is started by, named for it with its folder's name after: made for each and deleted once
# it ends.
TASK = "omw-remote-"

# The task's priority, of the scheduler's 0 to 10: the highest that is an interactive program's own, the normal
# priority class at normal I/O and memory priority, as the desktop's shell runs. Its default 7 is a background task's
# (https://learn.microsoft.com/en-us/windows/win32/taskschd/taskschedulerschema-priority-settingstype-element).
TASK_PRIORITY = 4

# How long a run may take before this side stops waiting: the longest tour flown there took about an hour.
RUN_LIMIT_S = 4 * 60 * 60

# How long a task may take to start its script before the run is refused.
START_LIMIT_S = 60

# How often the host is asked whether the run ended.
POLL_S = 20


def is_windows(probe: str) -> bool:
    """Whether a host answered `echo %OS%` as cmd does on Windows, where a POSIX shell echoes it back."""
    return probe.strip() == "Windows_NT"


def line_quote(word: str) -> str:
    """`word` as one argument of a line cmd is handed: quoted where it holds a space, a quote or a cmd operator, its
    quotes doubled as the C runtime reads them. **A percent stands as it is**: such a line has no escape for one, and
    cmd leaves it wherever no variable is named between two."""
    if word and not any(c in word for c in ' \t"&|<>^%'):
        return word
    return '"' + word.replace('"', '""') + '"'


def batch_quote(word: str) -> str:
    """`word` as one argument in a batch file, where a doubled percent is one."""
    return line_quote(word).replace("%", "%%")


def _powershell_literal(text: str) -> str:
    """`text` as PowerShell reads it whole, a quote in it doubled."""
    return "'" + text.replace("'", "''") + "'"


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
    def started(self) -> PureWindowsPath:
        return self.folder / "started"

    @property
    def lock(self) -> PureWindowsPath:
        """The host's, beside the runs' folders."""
        return self.folder.parent / LOCK

    @property
    def task_name(self) -> str:
        return TASK + self.folder.name


def windows_script(build: PureWindowsPath, run_: WindowsRun, line: RemoteLine) -> str:
    """The batch file the task runs: that it started, then, under the host's lock, the environment the line names and
    the harness's verb in `build`, its output into the run's log and its status into the run's `done`.

    **The lock is the open file a handle of the shell's writes to**, which no second shell can open and the harness
    inherits, so it holds the host however its shell went. Where it cannot be opened `:locked` does not run, and the run
    ends refused; cmd leaves no status to tell that by, so `done` is asked for."""
    log, done = batch_quote(str(run_.log)), batch_quote(str(run_.files.done))
    part = batch_quote(f"{run_.files.done}.part")
    command = " ".join(batch_quote(word) for word in ["openmw-rtxtool.exe", line.verb, *run_.files.args(line.args)])
    lines = [
        "@echo off",
        # The redirection first: a digit right before one is the handle it is of.
        f"> {batch_quote(str(run_.started))} echo started",
        f"call :locked 9> {batch_quote(str(run_.lock))}",
        f"if exist {done} exit /b",
        f"> {log} echo {TAKEN}",
        f"> {part} echo {ExitStatus.REFUSED.value}",
        f"move /y {part} {done} > nul",
        "exit /b",
        ":locked",
        f"cd /d {batch_quote(str(build))}",
    ]
    lines += ['set "{}={}"'.format(name, value.replace("%", "%%")) for name, value in line.env]
    lines += [
        f"{command} > {log} 2>&1",
        f"> {part} echo %ERRORLEVEL%",
        f"move /y {part} {done} > nul",
        "exit /b",
    ]
    return "\r\n".join(lines) + "\r\n"


def task_definition(script: PureWindowsPath) -> str:
    """The task that runs `script`, as `schtasks /create /xml` reads it: in the session of whoever is logged on, at
    `TASK_PRIORITY`, started by `schtasks /run` alone, so it names no time to fire at, and on a battery as well, where
    the scheduler's default starts nothing and stops what runs. **No XML declaration**:
    `schtasks` refuses one that names the encoding these bytes are in."""
    return f"""<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <Principals>
    <Principal id="Author">
      <LogonType>InteractiveToken</LogonType>
    </Principal>
  </Principals>
  <Settings>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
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
    folder takes and nothing else that stands there, and the task a run whose desk went away left. A file a live process
    holds stays, and its folder with it, for the next sweep; **silent where it cannot remove**, as a sweep is no part of
    the run it starts."""
    # `\A` and `\z` where a caret would be cmd's escape.
    named = rf"\A[0-9a-f]{{{remoterun.NAME_DIGITS}}}\z"
    return (f"powershell -NoProfile -Command \"Get-ChildItem -Directory -LiteralPath {_powershell_literal(str(runs))} "
            f"-ErrorAction SilentlyContinue | Where-Object {{ $_.Name -match '{named}' "
            f"-and $_.CreationTime -lt (Get-Date).AddSeconds(-{remoterun.STALE_S}) }} "
            f"| ForEach-Object {{ schtasks /delete /tn ('{TASK}' + $_.Name) /f 2>&1 | Out-Null; $_ }} "
            "| Remove-Item -Recurse -Force -ErrorAction SilentlyContinue\"")


def end_line(name: str) -> str:
    """The line that ends the run whose folder is `name`: the shell its task started, by the script that shell's command
    line names, and its children with it. `schtasks /end` stops the shell alone and leaves the harness on the card. The
    name in two halves, so this line's own shell, whose command line it stands in, is not found by it."""
    half = len(name) // 2
    return ("powershell -NoProfile -Command \"Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'cmd.exe' "
            f"-and $_.CommandLine -like ('*{name[:half]}' + '{name[half:]}\\run.cmd*') }} "
            "| ForEach-Object { taskkill /t /f /pid $_.ProcessId }\"")


def scp_path(host: str, path: PureWindowsPath) -> str:
    """`path` on `host` as scp names it: forward slashes, which Windows' OpenSSH reads, the drive kept."""
    return f"{host}:{path.as_posix()}"


class WindowsHost:
    """A Windows host reached over SSH, every command run by its cmd."""

    def __init__(self, ssh: str, scp: str, host: str):
        self.ssh, self.scp, self.host = ssh, scp, host

    @cached_property
    def profile(self) -> PureWindowsPath:
        return PureWindowsPath(self.cmd("echo %USERPROFILE%").strip())

    @property
    def runs(self) -> PureWindowsPath:
        return self.profile.joinpath(*remoterun.RUNS)

    @property
    def tree(self) -> PureWindowsPath:
        return self.profile / CLONES / ROOT.name

    def line(self, line: str) -> list[str]:
        return [self.ssh, *SSH, self.host, line]

    def cmd(self, line: str) -> str:
        return output(self.line(line))

    def call(self, line: str) -> int:
        return subprocess.run(self.line(line), check=False).returncode

    def asked_for(self, path: PureWindowsPath) -> int:
        """0 where `path` stands on the host, 1 where it does not, and ssh's own status where it could not ask."""
        return self.call(f"if exist {line_quote(str(path))} (exit 0) else (exit 1)")

    def put(self, local: Path, remote: PureWindowsPath) -> None:
        run([self.scp, "-q", *SSH, "-r", str(local), scp_path(self.host, remote)])

    def fetch(self, remote: PureWindowsPath, local: Path) -> Fetched:
        """`remote` into the folder `local`, asked of the host first whether the run wrote it."""
        return fetched(self.asked_for(remote), lambda: subprocess.run(
            [self.scp, "-q", *SSH, "-r", scp_path(self.host, remote), str(local)], check=False).returncode)

    def write(self, remote: PureWindowsPath, text: str) -> None:
        """`text` into `remote`, through PowerShell, which decodes it whole where cmd's echo splits lines and quotes."""
        encoded = base64.b64encode(text.encode()).decode()
        self.cmd(f"powershell -NoProfile -Command \"[IO.File]::WriteAllBytes({_powershell_literal(str(remote))}, "
                 f"[Convert]::FromBase64String('{encoded}'))\"")

    def prepare(self, build: Build) -> None:
        if (asked := self.asked_for(self.tree / ".git")) != 0:
            raise Refusal(f"remote: ssh could not ask {self.host}, as it says above" if asked == SSH_FAILED else
                          f"remote: {self.host} has no clone at {self.tree} for this tree: make one there, a "
                          "`git clone` of another tree's clone with its out\\deps")
        runs = line_quote(str(self.runs))
        self.cmd(f"if not exist {runs} mkdir {runs}")
        # `findstr` reads its input to the end and prints none of it.
        holder = self.line(f"(echo {HELD}& findstr x > nul) 9> {line_quote(str(self.runs / LOCK))}")
        with held(holder, self.host):
            commit = bring_commit(self, self.tree)
            print(f"remote: {self.host} builds {commit[:10]}", flush=True)
            if self.call(f"cd /d {line_quote(str(self.tree))} && omw.cmd {build.flavour} build openmw-rtxtool") != 0:
                raise Refusal(f"remote: the build on {self.host} failed, as it says above")

    def run(self, build: Build, line: RemoteLine) -> RunEnd:
        self.call(sweep_line(self.runs))
        files = RunFolder(self.runs / remoterun.new_name(), (*line.outputs, *line.inputs))
        run_ = WindowsRun(files)
        # Once each, as cmd's mkdir refuses a folder that stands; it makes the folders above.
        self.cmd("mkdir " + " ".join(line_quote(str(folder)) for folder in files.folders()))
        for path in line.inputs:
            self.put(path, files.mapped(path))

        self.write(run_.script, windows_script(self.tree / "out" / build.flavour, run_, line))
        self.write(run_.task, task_definition(run_.script))
        self.cmd(f"schtasks /create /tn {run_.task_name} /xml {line_quote(str(run_.task))} /f")
        remove_files(line.outputs)
        try:
            self.cmd(f"schtasks /run /tn {run_.task_name}")
            print(f"remote: {line.verb} runs in {self.host}'s session, its output in {run_.log}", flush=True)
            code = self._awaited(run_)
        except BaseException:
            self.call(end_line(files.folder.name))
            raise
        finally:
            # Deleted however the wait ends: one left standing starts this run's script again for whoever runs it.
            self.call(f"schtasks /delete /tn {run_.task_name} /f")

        if code is not None:
            print(self.cmd(f"type {line_quote(str(run_.log))}"), end="", flush=True)
        return settle(code, line, files, self.host, lambda path: self.fetch(files.mapped(path), path.parent),
                      lambda: self.call(f"rmdir /s /q {line_quote(str(files.folder))}"))

    def _awaited(self, run_: WindowsRun) -> int | None:
        """The harness's status once the run's `done` holds it, or nothing where the host answered no more at the wait's
        end. A host that does not answer is asked again: the run is the task's and not the link's."""
        waited = 0
        while True:
            asked = subprocess.run(self.line(f"type {line_quote(str(run_.files.done))}"), capture_output=True,
                                   text=True, check=False)
            if asked.returncode == 0:
                return int(asked.stdout)
            answered = asked.returncode != SSH_FAILED
            if waited >= RUN_LIMIT_S:
                if not answered:
                    return None
                raise Refusal(f"remote: {self.host}'s run did not end in {RUN_LIMIT_S} s; its output is {run_.log}")
            if answered and waited >= START_LIMIT_S and self.asked_for(run_.started) == 1:
                raise Refusal(f"remote: {self.host} did not start the run in {START_LIMIT_S} s: it needs its user "
                              "logged on, whose desktop it runs on")
            time.sleep(POLL_S)
            waited += POLL_S


def bring_commit(host: WindowsHost, tree: PureWindowsPath) -> str:
    """This commit into the host's clone, checked out detached: what its clone lacks comes as a bundle, which needs
    no Git server on either machine, and a commit it holds already comes as nothing, an ancestor of what it stands at
    among them, whose bundle would be empty. The fetch forces `refs/omw/remote`, which names only the commit last
    brought and so stands on another line whenever two trees run there. Refuses a clone with changes of its own, which
    the checkout would carry along."""
    here = ["git", "-C", str(ROOT)]
    there = f"cd /d {line_quote(str(tree))} && git"
    commit = output([*here, "rev-parse", "HEAD"]).strip()
    if host.cmd(f"{there} status --porcelain").strip():
        raise Refusal(f"remote: {host.host}'s clone at {tree} has changes of its own; commit or drop them there")
    theirs = host.cmd(f"{there} rev-parse HEAD").strip()
    # The object alone, as cmd reads a caret as its escape and `^{commit}` would reach git without it.
    held_there = host.call(f"{there} cat-file -e {commit}") == 0
    if theirs != commit and not held_there:
        known = subprocess.run([*here, "cat-file", "-e", f"{theirs}^{{commit}}"],
                               check=False, stderr=subprocess.DEVNULL).returncode == 0
        brought = host.runs / "omw-remote.bundle"
        with tempfile.TemporaryDirectory() as scratch:
            bundle = Path(scratch) / brought.name
            run([*here, "bundle", "create", str(bundle), f"{theirs}..HEAD" if known else "HEAD"])
            host.put(bundle, brought)
        host.cmd(f"{there} fetch -q {line_quote(str(brought))} +HEAD:refs/omw/remote")
        host.cmd(f"del /q {line_quote(str(brought))}")
    if theirs != commit:
        host.cmd(f"{there} checkout -q --detach {commit}")
    return commit
