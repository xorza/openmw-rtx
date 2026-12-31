"""`omw [flavour] kernels [--against=<file>]`: one digest per shader and tuple of its constants, the exact answer to
"does this change move a frame" asked of the shaders, not of a run the driver compiles. Each module is specialized to
every tuple (`domains`), optimized, stripped and digested by `openmw-rtx-build digest`, which names ids by what they
are (`RtxVulkan::digestProgram`); with `--against`, the tuples that moved are named and the status says whether any did.

**The spec-constant operations are folded before `-O`**, which holds no pass that folds `!HAS_MAPS`. Float
arithmetic marked `NoContraction` stays unfolded, which can only make a tuple move that did not.

`omw kernels --liveness=<dir>` reads a driver's own code and builds nothing: `liveness.py`."""

import itertools
import re
import struct
import subprocess
import sys
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import TypeVar

from driver import liveness
from driver.build import Build
from driver.system import EXE, ROOT, Refusal, Switches, jobs, read_text

_MAGIC = 0x07230203
_OP_NAME = 5
_OP_DECORATE = 71
_OP_TYPE_INT = 21
_OP_SPEC_CONSTANT_TRUE = 48
_OP_SPEC_CONSTANT_FALSE = 49
_OP_SPEC_CONSTANT = 50
_DECORATION_SPEC_ID = 1


@dataclass(frozen=True)
class SpecConstant:
    """A specialization constant, and every value a tuple takes it at: both, for a boolean."""
    spec_id: int
    name: str
    values: tuple[int, ...]
    boolean: bool = False


def header_count(header: str, name: str) -> int:
    """The `const uint <name> = <n>;` a shared header states, as the build reads it."""
    found = re.search(rf"\bconst\s+uint\s+{name}\s*=\s*(\d+)u?\s*;", header)
    if found is None:
        raise Refusal(f"no `const uint {name}` in the header that sizes it")
    return int(found.group(1))


def domains() -> dict[str, tuple[int, ...]]:
    """**Each unsigned constant's values, by its `OpName`, read from the header that sizes it**: the shadow
    filter's level, and the set of fields it filters, a bit a field and never none."""
    shadow = read_text(ROOT / "components" / "rtxvulkan" / "shaders" / "shared" / "shadow.h")
    return {
        "SHADOW_LEVEL": tuple(range(header_count(shadow, "SHADOW_FILTER_LEVELS"))),
        "SHADOW_FIELDS": tuple(range(1, 1 << header_count(shadow, "SHADOW_FIELD_COUNT"))),
    }


def _string(words: tuple[int, ...]) -> str:
    raw = b"".join(struct.pack("<I", word) for word in words)
    return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")


def spec_constants(module: bytes, known: dict[str, tuple[int, ...]]) -> list[SpecConstant]:
    """The specialization constants of a SPIR-V module, by `SpecId`, named by `OpName` or `constant<id>`: a boolean
    takes both values, an unsigned integer those `known` holds for it. **One with no domain is refused**, or a tuple
    would go undigested in silence."""
    if len(module) < 20 or len(module) % 4:
        raise Refusal("not a SPIR-V module: its length is no whole number of words past the header")
    order = "<" if struct.unpack_from("<I", module)[0] == _MAGIC else ">"
    words = struct.unpack(f"{order}{len(module) // 4}I", module)
    if words[0] != _MAGIC:
        raise Refusal("not a SPIR-V module: the magic number is wrong")

    names: dict[int, str] = {}
    spec_ids: dict[int, int] = {}
    bools: set[int] = set()
    unsigned_types: set[int] = set()
    numbers: dict[int, int] = {}
    at = 5
    while at < len(words):
        count, opcode = words[at] >> 16, words[at] & 0xFFFF
        if count == 0 or at + count > len(words):
            raise Refusal(f"a SPIR-V instruction at word {at} runs past the module")
        operands = words[at + 1:at + count]
        if opcode == _OP_NAME:
            names[operands[0]] = _string(operands[1:])
        elif opcode == _OP_DECORATE and operands[1] == _DECORATION_SPEC_ID:
            spec_ids[operands[0]] = operands[2]
        elif opcode in (_OP_SPEC_CONSTANT_TRUE, _OP_SPEC_CONSTANT_FALSE):
            bools.add(operands[1])
        elif opcode == _OP_TYPE_INT and operands[1] == 32 and operands[2] == 0:
            unsigned_types.add(operands[0])
        elif opcode == _OP_SPEC_CONSTANT:
            numbers[operands[1]] = operands[0]
        at += count

    found = []
    for target, spec_id in spec_ids.items():
        name = names.get(target) or f"constant{spec_id}"
        if target in bools:
            found.append(SpecConstant(spec_id, name, (0, 1), boolean=True))
        elif target in numbers and numbers[target] in unsigned_types and name in known:
            found.append(SpecConstant(spec_id, name, known[name]))
        elif target in numbers:
            kind = "an unsigned" if numbers[target] in unsigned_types else "a"
            raise Refusal(f"{kind} specialization constant {name} has no domain to digest it over; give it one "
                          "in `kernels.domains`")
    return sorted(found, key=lambda constant: constant.spec_id)


@dataclass(frozen=True)
class Setting:
    """One setting of a module's constants: what `spirv-opt` is handed, and how the listing names it."""
    constants: str
    label: str


def _value(constant: SpecConstant, value: int) -> str:
    if constant.boolean:
        return "true" if value else "false"
    return str(value)


def settings(constants: list[SpecConstant]) -> list[Setting]:
    """Every tuple, the first constant the fastest to change: the lowest bit, among booleans."""
    every: list[Setting] = []
    for reversed_values in itertools.product(*(constant.values for constant in reversed(constants))):
        values = reversed_values[::-1]
        every.append(Setting(
            " ".join(f"{c.spec_id}:{_value(c, value)}" for c, value in zip(constants, values, strict=True)),
            ",".join(f"{c.name}={value}" for c, value in zip(constants, values, strict=True)),
        ))
    return every


def moved(before: dict[str, str], now: dict[str, str]) -> list[str]:
    """The tuples whose digest differs, and the ones only one side has, `(none)` on the other: a
    line each, the tuple, the digest before and the digest now."""
    lines = []
    for key in sorted(before.keys() | now.keys()):
        old, new = before.get(key, "(none)"), now.get(key, "(none)")
        if old != new:
            lines.append(f"{key} {old} {new}")
    return lines


def keyed(lines: list[str], source: str) -> dict[str, str]:
    """A listing's lines by module and tuple. **A line that is not `<module> <tuple> <digest>` is refused**, as the
    file `--against` names is whatever was redirected into it."""
    found = {}
    for number, line in enumerate(lines, 1):
        fields = line.split()
        if len(fields) != 3:
            raise Refusal(f"{source}:{number} is no `<module> <tuple> <digest>` line of a listing: {line!r}")
        module, label, digest = fields
        found[f"{module}/{label}"] = digest
    return found


def _produced(command: list, failure: str, given: bytes | None = None) -> bytes:
    """What a tool of the listing printed, handed `given`, or a refusal that says `failure` and what
    the tool said."""
    ran = subprocess.run(command, input=given, capture_output=True, check=False)
    if ran.returncode != 0:
        raise Refusal(f"{failure}: {ran.stderr.decode(errors='replace')}")
    return ran.stdout


T = TypeVar("T")
R = TypeVar("R")


def map_cancelling(function: Callable[[T], R], items: list[T], workers: int) -> list[R]:
    """`function` of every item, in order, on `workers` threads. **The first failure cancels what has not
    started**, which would only say it again after minutes."""
    pool = ThreadPoolExecutor(max_workers=workers)
    try:
        return list(pool.map(function, items))
    finally:
        pool.shutdown(cancel_futures=True)


def kernels(build: Build, args: list[str]) -> int:
    switches = Switches("kernels", "one digest per shader and tuple of its constants")
    switches.add_argument("--against", type=Path, help="a listing this wrote before: name the tuples that moved")
    switches.add_argument("--liveness", type=Path, metavar="DIR",
                          help="the listings a run's --pipeline-code=DIR wrote under Mesa's AMD driver: each "
                               "kernel's peak of vector registers and what rides its loops untouched, and no digest")
    switches.add_argument("--kernel", help="with --liveness, one kernel whole: where its peak stands, and each loop")
    asked = switches.parse_args(args)
    if asked.liveness is not None:
        return liveness.report(asked.liveness, asked.kernel)
    if asked.kernel is not None:
        raise Refusal("kernels: --kernel names one of the listings --liveness reads")
    against: Path | None = asked.against

    # The build's own lines on stderr, because the listing is what a caller keeps.
    build.build(["openmw-rtx-vulkan-shaders", "openmw-rtx-build"], stdout=sys.stderr)

    optimizer = build.cached("OPENMW_SPIRV_OPT")
    if not Path(optimizer).is_file():
        raise Refusal(f"there is no spirv-opt at {optimizer}, where the {build.flavour} build names it")
    # The optimizer the build strips its modules with, so the two cannot be different releases.
    disassembler = Path(optimizer).with_name("spirv-dis" + Path(optimizer).suffix)
    if not disassembler.is_file():
        raise Refusal(f"there is no spirv-dis beside {optimizer}")
    program_digest = [build.dir / "apps" / "rtxbuild" / f"openmw-rtx-build{EXE}", "digest"]

    shaders = build.folder("RTX_SPIRV_DIR")
    sources = build.folder("RTX_SPIRV_SOURCE_DIR")
    known = domains()
    work: list[tuple[Path, Setting]] = []
    for module in sorted(shaders.glob("*.spv")):
        # The names off the same module with its source, which keeps the ids the driver's module has.
        named = sources / module.name
        constants = spec_constants((named if named.is_file() else module).read_bytes(), known)
        work.extend((module, setting) for setting in settings(constants))

    def digest(item: tuple[Path, Setting]) -> str:
        module, setting = item
        label = setting.label or "-"
        at = f"{module.name} at {label}"
        specialize = ["--set-spec-const-default-value", setting.constants] if setting.constants else []
        # Through a pipe and not a file: the specialized module is read once, by the disassembler.
        specialized = _produced([optimizer, "--target-env=vulkan1.4", "--scalar-block-layout", *specialize,
                                 "--freeze-spec-const", "--fold-spec-const-op-composite", "-O",
                                 "--eliminate-dead-const", "--strip-debug", "--strip-nonsemantic", module, "-o", "-"],
                                f"spirv-opt refused {at}")
        disassembly = _produced([disassembler, "--raw-id", "--no-header", "-"], f"spirv-dis refused {at}", specialized)
        hashed = _produced(program_digest, f"{at} could not be digested", disassembly)
        return f"{module.name.removesuffix('.spv')} {label} {hashed.decode().strip()}"

    listed = sorted(map_cancelling(digest, work, jobs()))

    if against is None:
        print("\n".join(listed))
        return 0

    if not against.is_file():
        raise Refusal(f"there is no listing at {against}")
    changed = moved(keyed(read_text(against).splitlines(), str(against)), keyed(listed, "the listing"))
    if not changed:
        print(f"kernels: all {len(listed)} the same as {against}")
        return 0
    print(f"kernels: {len(changed)} of {len(listed)} moved against {against} (tuple, before, now):")
    print("\n".join(changed))
    return 1
