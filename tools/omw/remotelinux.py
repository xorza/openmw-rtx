"""`omw [flavour] remote <host> <verb> [args]` on a Linux host, which runs this desk's build: **built where the release
is**, so it asks no newer glibc than AlmaLinux 8's, and run there against the machine's own loader and driver, with the
libraries it lacks beside it, **at the same path**, which the harness reads its folders at. Headless (`SESSION`); a
measured run holds a SteamOS GPU clock at its top. What the line names stands in the run's own folder there, kept as
`remoterun` says."""

import base64
import shlex
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

from omw import remoterun
from omw.build import Build
from omw.package import (
    CONTAINER_DIR,
    Container,
    needs_container,
    prepare_container,
)
from omw.remoteended import Fetched, RemoteEnded, fetched, remove_files
from omw.remotehost import SSH, RemoteLine
from omw.remoterun import RunFolder
from omw.system import Refusal, output, run, status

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


def remote_linux(ssh: str, rsync: str, host: str, build: Build, verb: str, line: RemoteLine,
                 env: list[tuple[str, str]]) -> RemoteEnded:
    """The run on a Linux host, of this desk's build."""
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
    held = verb in MEASURED and not any(word == "--counters" or word.startswith("--counters=") for word in line.args)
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
    return ended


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
    if status == 255:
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
