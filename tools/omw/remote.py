"""`omw [flavour] remote <host> [--env NAME=VALUE]... <verb> [args]`: openmw-rtxtool's `verb` on another machine over
SSH, with what it writes brought back, under the environment the line names. A Windows host builds this commit in its
own clone (`remotewindows`). A Linux one runs this desk's build: **built where the release is**, so it asks no newer
glibc than AlmaLinux 8's, and run there against the machine's own loader and driver, with the libraries it lacks
beside it, **at the same path**, which the harness reads its folders at. Headless (`SESSION`); a measured run holds a
SteamOS GPU clock at its top. What the line names stands in the run's own folder there, kept as `remoterun` says."""

import base64
import os
import shlex
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

from omw import noise, remoterun, remotewindows
from omw.build import Build
from omw.remoteended import Fetched, RemoteEnded, fetched, remove_files
from omw.remoterun import RunFolder
from omw.package import (
    CONTAINER_DIR,
    Container,
    needs_container,
    prepare_container,
)
from omw.system import ROOT, WINDOWS, Refusal, output, require, run, status

# What the run reads from the build: the binary, the configuration and the defaults beside it, and
# the folders of the resources and of the harness, its shader sets among them.
SHIPPED = ("openmw-rtxtool", "openmw.cfg", "defaults.bin", "gamecontrollerdb.txt", "resources", "rtxtool")

# The folder beside the binary the libraries it lacks go to, on the other machine.
LIBRARIES = "remote-lib"

# The harness's switches that name what a run writes, and what it reads.
OUTPUTS = ("json", "frame-times", "out", "pipeline-code")
INPUTS = ("against", "keys", "shaders")

# A switch that names what the other machine cannot reach: perf's fifo.
LOCAL = ("perf-control",)

# The verbs whose figures are quoted, which run under a held clock.
MEASURED = ("bench", "noise")

SSH = ("-o", "BatchMode=yes")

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


@dataclass
class RemoteLine:
    """A harness line for the other machine: its paths made absolute, with the files it writes and reads."""
    args: list[str]
    outputs: list[Path] = field(default_factory=list)
    inputs: list[Path] = field(default_factory=list)


def remote_line(args: list[str], verb: str, here: Path) -> RemoteLine:
    """`args` with every path `OUTPUTS` and `INPUTS` name made absolute against `here`, as `--name=value` or `--name
    value`, and a bench told `--window=false` where it says nothing of a window."""
    line = RemoteLine(args=[])
    at = 0
    while at < len(args):
        word = args[at]
        name, equals, value = word.partition("=")
        switch = name.removeprefix("--")
        if name.startswith("--") and switch in LOCAL:
            raise Refusal(f"remote: {name} names what is this machine's, which the run there cannot reach")
        if name.startswith("--") and switch in (*OUTPUTS, *INPUTS):
            if not equals:
                if at + 1 >= len(args):
                    raise Refusal(f"remote: {name} names no path")
                at += 1
                value = args[at]
            # Absolute and not resolved: a link of this machine's is no path of the other's.
            path = Path(os.path.normpath(here / value)) if value else Path()
            if value:
                (line.outputs if switch in OUTPUTS else line.inputs).append(path)
            line.args.append(f"{name}={path}" if value else f"{name}=")
        else:
            line.args.append(word)
        at += 1

    if verb == "bench" and not any(word == "--window" or word.startswith("--window=") for word in args):
        line.args.append("--window=false")
    return line


@dataclass
class EnvSplit:
    """A remote line's environment, each name with its value, and its words from the verb on."""
    env: list[tuple[str, str]]
    words: list[str]


def split_env(args: list[str]) -> EnvSplit:
    """The `--env NAME=VALUE` words ahead of the verb, and the words from the verb on. A name the shell could not set,
    and a value with no name, are refused."""
    env: list[tuple[str, str]] = []
    at = 0
    while at < len(args) and (args[at] == "--env" or args[at].startswith("--env=")):
        word = args[at].removeprefix("--env=") if args[at].startswith("--env=") else None
        if word is None:
            if at + 1 >= len(args):
                raise Refusal("remote: --env names nothing")
            at += 1
            word = args[at]
        name, equals, value = word.partition("=")
        if not equals or not name.replace("_", "").isalnum() or name[0].isdigit():
            raise Refusal(f"remote: --env takes NAME=VALUE, and {word!r} is none")
        env.append((name, value))
        at += 1
    return EnvSplit(env=env, words=args[at:])


def remote_script(folder: Path, verb: str, args: list[str], measured: bool,
                  env: list[tuple[str, str]] | None = None) -> str:
    """What runs on the other machine, as bash: the harness's `verb` in `folder`, under its libraries and the
    environment the line names. **Not exec'd**, so the clock a measured run held is put back however the run ends."""
    libraries = shlex.quote(str(folder / LIBRARIES))
    lines = [
        "set -u",
        f"cd {shlex.quote(str(folder))}",
        f"export LD_LIBRARY_PATH={libraries} OPENMW_CRASH_DIALOG=0",
        SESSION,
        "trap 'exit 130' INT TERM",
    ]
    lines += [f"export {name}={shlex.quote(value)}" for name, value in env or []]
    if measured:
        lines += [
            f'gpu() {{ busctl --user "$1" {GPU_LEVEL} "${{@:2}}"; }}',
            "if level=$(gpu get-property GpuPerformanceLevel 2>/dev/null); then",
            "  level=${level#s }; level=${level//\\\"/}",
            "  clock=$(gpu get-property ManualGpuClock); clock=${clock#u }",
            "  top=$(gpu get-property ManualGpuClockMax); top=${top#u }",
            # The clock a level other than manual neither holds nor takes: steamos-manager refuses it.
            ("  trap 'gpu set-property GpuPerformanceLevel s \"$level\"; [ \"$level\" = manual ] "
             "&& gpu set-property ManualGpuClock u \"$clock\"' EXIT"),
            # Said only where both were set: the script goes on past a line that failed, and a clock said held
            # and left free is a figure quoted from another machine.
            "  if gpu set-property GpuPerformanceLevel s manual && gpu set-property ManualGpuClock u \"$top\"; then",
            "    echo \"remote: the GPU clock held at $top MHz through steamos-manager, $level before and after\"",
            "  else",
            "    echo \"remote: the GPU clock was NOT held: steamos-manager refused it, as it says above\" >&2",
            "  fi",
            "fi",
        ]
    lines.append(shlex.join(["./openmw-rtxtool", verb, *args]))
    return "\n".join(lines) + "\n"


def remote(build: Build, args: list[str], harness_verbs: tuple[str, ...]) -> int:
    if WINDOWS:
        raise Refusal("remote is the desk's: it stages a Linux build or hands a commit over")
    if len(args) < 2:
        raise Refusal("remote runs a harness verb on a host: `omw [flavour] remote <user@host> [--env NAME=VALUE]... "
                      "<verb> [args]`")
    host = args[0]
    split = split_env(args[1:])
    env, words = split.env, split.words
    if not words:
        raise Refusal("remote: no verb follows the environment")
    verb, rest = words[0], words[1:]
    if host.startswith("-"):
        raise Refusal(f"remote: {host!r} is no host, and ssh would read it as a switch")
    if verb not in harness_verbs:
        raise Refusal(f"remote runs the harness's verbs, and {verb!r} is none: {', '.join(harness_verbs)}")
    if verb == "view":
        raise Refusal("remote has no display to open a window on")
    if verb == "noise" and noise.wants_ab(rest):
        raise Refusal("remote runs the harness's own noise, and an A/B is the driver's: run each side there")

    # Read before anything is built or copied, so a line that cannot run there is refused at once.
    line = remote_line(rest, verb, Path.cwd())
    if absent := [str(path) for path in line.inputs if not path.exists()]:
        raise Refusal(f"remote: nothing here to copy there: {', '.join(absent)}")
    make_parents(line.outputs)
    ssh = require("ssh", "it is what reaches the other machine: ssh")
    probe = subprocess.run([ssh, *SSH, host, "echo %OS%"], capture_output=True, text=True, check=False)
    if probe.returncode == 255:
        raise Refusal(f"remote: ssh reached no shell on {host}: {probe.stderr.strip()}")
    if remotewindows.is_windows(probe.stdout):
        scp = require("scp", "it is what copies the commit there and the files back: scp")
        return _answer(remotewindows.remote_windows(
            ssh, scp, host, build.flavour, verb, line.args, env, line.outputs, line.inputs,
            lambda command: output(["git", "-C", str(ROOT), *command])))
    rsync = require("rsync", "it is what copies the build there and the files back: rsync")

    folder = build.dir
    # Made first, as a run's other folders are: a tree first run there has none, under a folder its user may own.
    parent = shlex.quote(str(folder.parent))
    probed = subprocess.run([ssh, *SSH, host, f"mkdir -p {parent} 2>/dev/null; test -w {parent}"], check=False)
    if refused := build_refusal(host, folder.parent, probed.returncode):
        raise Refusal(refused)

    staged = _build(build)
    offered = sonames(output([ssh, *SSH, host, "ldconfig -p"]))
    missing = lacking(linked(staged.ldd), offered)
    _stage_libraries(staged, missing)
    print(f"remote: {len(missing)} libraries {host} lacks go beside the binary", flush=True)

    run([ssh, *SSH, host, f"mkdir -p {shlex.quote(str(folder / LIBRARIES))}"])
    run([rsync, "-a", *(staged.folder / name for name in SHIPPED), f"{host}:{folder}/"])
    run([rsync, "-a", "--delete", f"{staged.libraries}/", f"{host}:{folder / LIBRARIES}/"])

    # Asked of the host, whose login shell may be fish: both expand `$HOME` in an echo.
    runs = PurePosixPath(output([ssh, *SSH, host, "echo $HOME"]).strip()).joinpath(*remoterun.RUNS)
    subprocess.run([ssh, *SSH, host, through_bash(sweep_script(runs))], check=False)
    files = RunFolder(runs / remoterun.new_name(), (*line.outputs, *line.inputs))
    run([ssh, *SSH, host, through_bash(shlex.join(["mkdir", "-p", *map(str, files.folders())]))])
    for path in line.inputs:
        trailing = "/" if path.is_dir() else ""
        run([rsync, "-a", f"{path}{trailing}", f"{host}:{files.mapped(path)}{trailing}"])

    # Not a `--counters` run: RADV holds the kernel's profiling clock under it whatever is set.
    held = verb in MEASURED and not any(word == "--counters" or word.startswith("--counters=") for word in rest)
    script = remote_script(folder, verb, files.args(line.args), held, env)
    # A terminal where this one has one, so Ctrl-C stops the run there and not only the connection.
    terminal = ["-tt"] if sys.stdin.isatty() else []
    remove_files(line.outputs)
    ran = subprocess.run([ssh, *SSH, *terminal, host, through_bash(script)], check=False)

    def fetch(path: Path) -> Fetched:
        there_at = files.mapped(path)
        there = subprocess.run([ssh, *SSH, host, through_bash(shlex.join(["test", "-e", str(there_at)]))],
                               check=False).returncode
        return fetched(there, lambda: subprocess.run([rsync, "-a", f"{host}:{there_at}", str(path.parent) + "/"],
                                                     check=False).returncode)

    ended = RemoteEnded(status(ran.returncode), tuple((path, fetch(path)) for path in line.outputs))
    remoterun.clear(ended, f"{files.folder} on {host}", lambda: subprocess.run(
        [ssh, *SSH, host, through_bash(shlex.join(["rm", "-rf", str(files.folder)]))], check=False).returncode)
    return _answer(ended)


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


def _answer(ended: RemoteEnded) -> int:
    if said := ended.said():
        print(said, flush=True)
    return ended.code()


def build_refusal(host: str, parent: Path, status: int) -> str | None:
    """Why the build cannot go under `parent` on `host`, read off ssh's status from `test -w` there, or nothing where
    it can. **255 is ssh's own failure**, a host it cannot reach among them; `test` answers 0 or 1."""
    if status == 0:
        return None
    if status == 255:
        return f"remote: ssh reached no shell on {host}, as it says above"
    return (f"{host} cannot write {parent}, where the build goes: make it once there with "
            f"`sudo mkdir -p {parent} && sudo chown $USER: {parent}`")


def make_parents(outputs: list[Path]) -> None:
    """Makes the folder each of `outputs` is brought back into, here, **before the run**: rsync and scp make no folder
    above the one they copy, and a parent missing was a whole flight's files left on the other machine. One that cannot
    be made is refused at once."""
    for path in outputs:
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
        except OSError as error:
            raise Refusal(f"remote: {path.parent}, where {path.name} comes back to, cannot be made here: "
                          f"{error.strerror}") from error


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

    @property
    def libraries(self) -> Path:
        """Where the libraries the other machine lacks are gathered, beside the build."""
        return self.folder.parent / f"{self.folder.name}-{LIBRARIES}"


def _build(build: Build) -> Staged:
    if not needs_container():
        build.build_harness()
        return Staged(build.dir, None, output(["ldd", str(build.binary("openmw-rtxtool"))]))
    container = prepare_container(build.flavour)
    run(container.command(["python3", "omw", build.flavour, "build", "openmw-rtxtool"]))
    # The binary at the path the container sees its build at, which is the desk's own build's.
    ldd = output(container.command(["ldd", str(build.binary("openmw-rtxtool"))]))
    return Staged(CONTAINER_DIR / build.flavour, container, ldd)


def _stage_libraries(staged: Staged, missing: dict[str, str]) -> None:
    """Copies each of `missing` under its soname into `staged.libraries`, emptied first."""
    target = staged.libraries
    copies = [f"rm -rf {shlex.quote(str(target))}", f"mkdir -p {shlex.quote(str(target))}"]
    copies += [f"cp -L {shlex.quote(path)} {shlex.quote(str(target / name))}" for name, path in missing.items()]
    run(staged.inside(["bash", "-c", " && ".join(copies)]))
