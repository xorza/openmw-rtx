"""`omw [flavour] remote <host> <verb> [args]` on a Linux host, which runs this desk's build: **built where the release
is**, so it asks no newer glibc than AlmaLinux 8's, and run there against the machine's own loader and driver, with the
libraries it lacks beside it, **at the same path**, which the harness reads its folders at. Headless (`SESSION`); a
measured run holds a SteamOS GPU clock at its top. What the line names stands in the run's own folder there, kept as
`remoterun` says."""

import base64
import shlex
import subprocess
import sys
from collections.abc import Iterator
from contextlib import contextmanager
from dataclasses import dataclass
from functools import cached_property
from pathlib import Path, PurePosixPath

from driver import remoterun
from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.package import (
    CONTAINER_DIR,
    Container,
    needs_container,
    prepare_container,
)
from driver.remoteended import Fetched, RunEnd, fetched, remove_files
from driver.remotehost import HELD, LOCK, SSH, SSH_FAILED, TAKEN, RemoteLine, held, settle
from driver.remoterun import RunFolder
from driver.system import Refusal, output, run

# What the run reads from the build: the binary, the configuration and the defaults beside it, and
# the folders of the resources and of the harness, its shader sets among them.
SHIPPED = ("openmw-rtxtool", "openmw.cfg", "defaults.bin", "gamecontrollerdb.txt", "resources", "rtxtool")

# The folder beside the binary the libraries it lacks go to, on the other machine.
LIBRARIES = "remote-lib"

# The verbs whose figures are quoted, which run under a held clock.
MEASURED = ("bench", "noise")

# **The machine's own Wayland session where it has one, and SDL's offscreen driver where it has none**, as `dummy`
# has no Vulkan: the session first, where a hidden window presents as a played game does.
SESSION = ('runtime=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}; '
           'if [ -S "$runtime/wayland-0" ]; then '
           'export XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY=wayland-0 SDL_VIDEO_DRIVER=wayland; '
           'else export SDL_VIDEO_DRIVER=offscreen; fi')

# Where `steamos-manager` keeps the GPU's performance level and its manual clock, which it writes to the card again
# and again, so a level written to sysfs past it does not hold.
GPU_LEVEL = ("com.steampowered.SteamOSManager1 /com/steampowered/SteamOSManager1 "
             "com.steampowered.SteamOSManager1.GpuPerformanceLevel1")


def sonames(ldconfig: str) -> set[str]:
    """The sonames an `ldconfig -p` listing names, its header and its arrows aside."""
    return {line.split()[0] for line in ldconfig.splitlines()[1:] if line.startswith(("\t", " ")) and line.split()}


def linked(ldd: str) -> dict[str, str]:
    """`soname: path` for each library an `ldd` listing resolves, once each; the loader, the vDSO and what did not
    resolve name no file."""
    found: dict[str, str] = {}
    for line in ldd.splitlines():
        name, arrow, rest = line.strip().partition(" => ")
        path = rest.split(" (")[0].strip()
        if arrow and path.startswith("/"):
            found.setdefault(name, path)
    return found


def lacking(libraries: dict[str, str], offered: set[str]) -> dict[str, str]:
    """Of `libraries`, the ones `offered` names no soname of, in name order."""
    return {name: libraries[name] for name in sorted(libraries) if name not in offered}


def holds_clock(line: RemoteLine) -> bool:
    """Whether the line's figures are quoted. **Not a `--counters` run's**: RADV holds the kernel's profiling clock
    under it whatever is set."""
    return line.verb in MEASURED and not any(word == "--counters" or word.startswith("--counters=")
                                             for word in line.args)


def remote_script(build: Path, files: RunFolder[PurePosixPath], line: RemoteLine) -> str:
    """What runs on the other machine, as bash: the harness's verb of the build at `build`, under its libraries and the
    environment the line names, **the host's lock taken before anything is read of it**: a second run would take the
    first's held clock for the machine's own, and put it back as that. The harness inherits the lock, so it holds the
    host however its shell went.

    **Not exec'd**, so the clock a measured run held is put back however the run ends, and its status stands in `done`
    after that."""
    libraries = shlex.quote(str(build / LIBRARIES))
    done = shlex.quote(str(files.done))
    lines = [
        "set -u",
        "release() { :; }",
        f"trap 'code=$?; release; echo $code > {done}.part && mv {done}.part {done}' EXIT",
        "trap 'exit 130' INT TERM HUP",
        f"exec 9> {shlex.quote(str(files.folder.parent / LOCK))}",
        f"flock -n 9 || {{ echo {shlex.quote(TAKEN)} >&2; exit {ExitStatus.REFUSED.value}; }}",
        f"cd {shlex.quote(str(build))}",
        f"export LD_LIBRARY_PATH={libraries} OPENMW_CRASH_DIALOG=0",
        SESSION,
    ]
    lines += [f"export {name}={shlex.quote(value)}" for name, value in line.env]
    if holds_clock(line):
        lines += [
            f'gpu() {{ busctl --user "$1" {GPU_LEVEL} "${{@:2}}"; }}',
            "if level=$(gpu get-property GpuPerformanceLevel 2>/dev/null); then",
            "  level=${level#s }; level=${level//\\\"/}",
            "  clock=$(gpu get-property ManualGpuClock); clock=${clock#u }",
            "  top=$(gpu get-property ManualGpuClockMax); top=${top#u }",
            # The clock a level other than manual neither holds nor takes: steamos-manager refuses it.
            ("  release() { gpu set-property GpuPerformanceLevel s \"$level\"; [ \"$level\" = manual ] "
             "&& gpu set-property ManualGpuClock u \"$clock\"; }"),
            # Said only where both were set: the script goes on past a line that failed, and a clock said held
            # and left free is a figure quoted from another machine.
            "  if gpu set-property GpuPerformanceLevel s manual && gpu set-property ManualGpuClock u \"$top\"; then",
            "    echo \"remote: the GPU clock held at $top MHz through steamos-manager, $level before and after\"",
            "  else",
            "    echo \"remote: the GPU clock was NOT held: steamos-manager refused it, as it says above\" >&2",
            "  fi",
            "fi",
        ]
    lines.append(shlex.join(["./openmw-rtxtool", line.verb, *files.args(line.args)]))
    return "\n".join(lines) + "\n"


class LinuxHost:
    """A Linux host reached over SSH, whose login shell may be fish: a line it reads itself is one bash and fish read
    alike, and any other goes to bash whole (`through_bash`)."""

    def __init__(self, ssh: str, rsync: str, host: str):
        self.ssh, self.rsync, self.host = ssh, rsync, host

    def line(self, script: str) -> list[str]:
        return [self.ssh, *SSH, self.host, script]

    def call(self, script: str) -> int:
        return subprocess.run(self.line(through_bash(script)), check=False).returncode

    def copy(self, *args: str) -> None:
        run([self.rsync, "-a", "-e", shlex.join([self.ssh, *SSH]), *args])

    @cached_property
    def runs(self) -> PurePosixPath:
        # Both shells expand `$HOME` in an echo.
        return PurePosixPath(output(self.line("echo $HOME")).strip()).joinpath(*remoterun.RUNS)

    def prepare(self, build: Build) -> None:
        # Made first, as a run's other folders are: a tree first run there has none, under a folder its user may own.
        parent = shlex.quote(str(build.dir.parent))
        probed = subprocess.run(self.line(f"mkdir -p {parent} 2>/dev/null; test -w {parent}"), check=False)
        if refused := build_refusal(self.host, build.dir.parent, probed.returncode):
            raise Refusal(refused)

        staged = _build(build)
        missing = lacking(linked(staged.ldd), sonames(output(self.line("ldconfig -p"))))
        print(f"remote: {len(missing)} libraries {self.host} lacks go beside the binary", flush=True)

        beside = build.dir / LIBRARIES
        run(self.line(shlex.join(["mkdir", "-p", str(beside), str(self.runs)])))
        holder = self.line(shlex.join(["flock", "-n", str(self.runs / LOCK), "sh", "-c",
                                       f"echo {HELD}; cat > /dev/null"]))
        with _staged_libraries(staged, missing) as libraries, held(holder, self.host):
            # What a folder of the build no longer holds goes there too; its driver caches are the host's own, and one
            # lost is a cold compile.
            self.copy("--delete", "--exclude=*-driver-cache", *(str(staged.folder / name) for name in SHIPPED),
                      f"{self.host}:{build.dir}/")
            self.copy("--delete", f"{libraries}/", f"{self.host}:{beside}/")

    def run(self, build: Build, line: RemoteLine) -> RunEnd:
        self.call(sweep_script(self.runs))
        files = RunFolder(self.runs / remoterun.new_name(), (*line.outputs, *line.inputs))
        run(self.line(through_bash(shlex.join(["mkdir", "-p", *map(str, files.folders())]))))
        for path in line.inputs:
            trailing = "/" if path.is_dir() else ""
            self.copy(f"{path}{trailing}", f"{self.host}:{files.mapped(path)}{trailing}")

        # A terminal where this one has one, so Ctrl-C stops the run there and not only the connection.
        terminal = ["-tt"] if sys.stdin.isatty() else []
        remove_files(line.outputs)
        subprocess.run([self.ssh, *SSH, *terminal, self.host, through_bash(remote_script(build.dir, files, line))],
                       check=False)
        return settle(self._done(files), line, files, self.host, lambda path: self._fetch(files.mapped(path), path),
                      lambda: self.call(shlex.join(["rm", "-rf", str(files.folder)])))

    def _done(self, files: RunFolder[PurePosixPath]) -> int | None:
        """The harness's status, or nothing where the run has not said it ended or the host could not be asked. **Never
        ssh's own**, whose 255 is a dropped link's and may be a run's."""
        asked = subprocess.run(self.line(shlex.join(["cat", str(files.done)])), capture_output=True, text=True,
                               check=False)
        return int(asked.stdout) if asked.returncode == 0 else None

    def _fetch(self, there: PurePosixPath, path: Path) -> Fetched:
        return fetched(self.call(shlex.join(["test", "-e", str(there)])), lambda: subprocess.run(
            [self.rsync, "-a", "-e", shlex.join([self.ssh, *SSH]), f"{self.host}:{there}", f"{path.parent}/"],
            check=False).returncode)


def through_bash(script: str) -> str:
    """`script` as a line any login shell hands to bash whole, fish's among them: its bytes as base64, which no shell
    reads a word of."""
    return f"echo {base64.b64encode(script.encode()).decode()} | base64 -d | bash"


def sweep_script(runs: PurePosixPath) -> str:
    """The bash line that removes each run's folder in `runs` last changed more than `remoterun.STALE_S` ago, by the
    name a run's folder takes and nothing else that stands there: the folder's own time, which only its own entries
    move, and they are made at its start. **Silent where it cannot remove**, as a sweep is no part of the run it
    starts."""
    named = f".*/[0-9a-f]{{{remoterun.NAME_DIGITS}}}"
    return shlex.join(["find", str(runs), "-mindepth", "1", "-maxdepth", "1", "-regextype", "posix-extended",
                       "-type", "d", "-regex", named, "-mmin", f"+{remoterun.STALE_S // 60}",
                       "-exec", "rm", "-rf", "{}", "+"]) + " 2>/dev/null || true"


def build_refusal(host: str, parent: Path, status: int) -> str | None:
    """Why the build cannot go under `parent` on `host`, read off ssh's status from `test -w` there, or nothing where
    it can. **255 is ssh's own failure**, a host it cannot reach among them; `test` answers 0 or 1."""
    if status == 0:
        return None
    if status == SSH_FAILED:
        return f"remote: ssh reached no shell on {host}, as it says above"
    return (f"{host} cannot write {parent}, where the build goes: make it once there with "
            f"`sudo mkdir -p {parent} && sudo chown $USER: {parent}`")


@dataclass(frozen=True)
class Staged:
    """The harness built where a release is: its folder as this desk sees it, the container it was built in or none,
    and what `ldd` says it links."""
    folder: Path
    container: Container | None
    ldd: str

    def inside(self, command: list[str]) -> list[str]:
        """`command` where the build was made, since the paths it names are that system's."""
        return self.container.command(command) if self.container is not None else command


def _build(build: Build) -> Staged:
    if not needs_container():
        build.build_harness()
        return Staged(build.dir, None, output(["ldd", str(build.binary("openmw-rtxtool"))]))
    container = prepare_container(build.flavour)
    run(container.command(["python3", "omw", build.flavour, "build", "openmw-rtxtool"]))
    # The binary at the path the container sees its build at, which is the desk's own build's.
    ldd = output(container.command(["ldd", str(build.binary("openmw-rtxtool"))]))
    return Staged(CONTAINER_DIR / build.flavour, container, ldd)


@contextmanager
def _staged_libraries(staged: Staged, missing: dict[str, str]) -> Iterator[Path]:
    """A folder beside the build holding each of `missing` under its soname, gone after the block: one a run, since two
    hosts lack different ones."""
    target = staged.folder.parent / f"{staged.folder.name}-{LIBRARIES}-{remoterun.new_name()}"
    copies = [f"mkdir -p {shlex.quote(str(target))}"]
    copies += [f"cp -L {shlex.quote(path)} {shlex.quote(str(target / name))}" for name, path in missing.items()]
    try:
        run(staged.inside(["bash", "-c", " && ".join(copies)]))
        yield target
    finally:
        run(staged.inside(["rm", "-rf", str(target)]))
