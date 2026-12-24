"""`omw [flavour] remote <host> [--env NAME=VALUE]... <verb> [args]`: openmw-rtxtool's `verb` on another machine over
SSH, with what it writes brought back, under the environment the line names. A Windows host builds this commit in its
own clone (`remotewindows`), and a Linux one runs this desk's build (`remotelinux`)."""

import os
import subprocess
from dataclasses import dataclass
from pathlib import Path

from omw import noise, remotelinux, remotewindows
from omw.build import Build
from omw.remoteended import RemoteEnded
from omw.remotehost import SSH, RemoteLine
from omw.system import ROOT, WINDOWS, Refusal, output, require

# The harness's switches that name what a run writes, and what it reads.
OUTPUTS = ("json", "frame-times", "out", "pipeline-code")
INPUTS = ("against", "keys", "shaders")

# A switch that names what the other machine cannot reach: perf's fifo.
LOCAL = ("perf-control",)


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
    return _answer(remotelinux.remote_linux(ssh, rsync, host, build, verb, line, env))


def _answer(ended: RemoteEnded) -> int:
    if said := ended.said():
        print(said, flush=True)
    return ended.code()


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
