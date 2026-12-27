"""`omw kernels --liveness=<dir> [--kernel=<name>]`: what each kernel holds of a wave's vector registers, and where,
read off ACO's own IR in the listings a run's `--pipeline-code=<dir>` wrote under Mesa's driver: the peak and the
block it stands in, and for each loop what rides it untouched, live through every turn and read by none.

**A value's registers are its class's**, `v2` two and `v3b` three bytes' one; a scalar's are none, since a wave's
scalars are not what bounds its lanes. **A value lives by the logical flow, and a linear one by the linear**
(`lv1`), as ACO allocates them. **A phi's operand is live out of the predecessor it comes from**, in the order the
block names its predecessors, and not into the phi's own block."""

import re
from dataclasses import dataclass, field
from pathlib import Path

from driver.system import Refusal, read_text

_SECTION = "## ACO IR"
_STAGE = "ACO shader stage:"
_BLOCK = re.compile(r"^BB(\d+)$")
_PREDS = re.compile(r"logical preds:(?P<logical>[^/]*)/ linear preds:(?P<linear>[^/]*)/ kind:(?P<kinds>[^*]*)\*/")
_DEF = re.compile(r"\b(l?[sv]\d+b?): (?:\([A-Za-z0-9]+\))*%(\d+)")
_USE = re.compile(r"%(\d+)")
_CLASS = re.compile(r"^(l?)([sv])(\d+)(b?)$")
# How many of a loop's riders a kernel's detail names: enough to find them in the listing, short of a page a loop.
_RIDERS_NAMED = 12


@dataclass(frozen=True)
class Instruction:
    """One line of a block: the values it defines, the ones it reads, and whether it is a phi of the logical flow
    or of the linear, whose reads belong to the predecessors."""
    text: str
    defs: tuple[int, ...]
    uses: tuple[int, ...]
    phi: str = ""


@dataclass
class Block:
    index: int
    logical: tuple[int, ...] = ()
    linear: tuple[int, ...] = ()
    kinds: frozenset[str] = frozenset()
    instructions: list[Instruction] = field(default_factory=list)


@dataclass(frozen=True)
class Loop:
    """A loop by its header, with the blocks it spans, the registers live into it and those that ride it: live
    through it and neither read nor written in any block of it."""
    header: int
    last: int
    live: int
    riding: int
    riders: tuple[int, ...]


@dataclass(frozen=True)
class Kernel:
    """A kernel's peak of vector registers, the block and the line it stands at, and its loops."""
    peak: int
    block: int
    line: str
    loops: tuple[Loop, ...]


def registers(register_class: str) -> int:
    """How many vector registers a value of `register_class` holds, nought for a scalar."""
    found = _CLASS.match(register_class)
    if found is None:
        raise Refusal(f"{register_class!r} is no register class of ACO's")
    _, kind, size, in_bytes = found.groups()
    if kind == "s":
        return 0
    return -(-int(size) // 4) if in_bytes else int(size)


def _blocks_named(names: str) -> tuple[int, ...]:
    return tuple(int(name) for name in re.findall(r"BB(\d+)", names))


def parse(listing: str) -> tuple[list[Block], dict[int, str]]:
    """The blocks of the last program in a listing's ACO section, the one after spilling, and each value's class.
    A listing with no such section is refused: it was written by another driver, or by no `--pipeline-code`."""
    start = listing.find(_SECTION)
    if start < 0:
        raise Refusal("the listing holds no ACO IR: `--pipeline-code` writes one under Mesa's AMD driver alone")
    end = listing.find("\n## ", start + 1)
    section = listing[start:end if end >= 0 else len(listing)]
    section = section[section.rfind(_STAGE):]

    blocks: list[Block] = []
    classes: dict[int, str] = {}
    for line in section.splitlines():
        named = _BLOCK.match(line.strip())
        if named is not None:
            blocks.append(Block(int(named.group(1))))
            continue
        if not blocks:
            continue
        header = _PREDS.search(line)
        if header is not None:
            blocks[-1].logical = _blocks_named(header.group("logical"))
            blocks[-1].linear = _blocks_named(header.group("linear"))
            blocks[-1].kinds = frozenset(kind.strip() for kind in header.group("kinds").split(",") if kind.strip())
            continue
        text = line.strip()
        if not text:
            continue
        left, equals, right = text.partition(" = ")
        defined = _DEF.findall(left) if equals else []
        for register_class, value in defined:
            classes[int(value)] = register_class
        read = right if equals else text
        phi = "logical" if " p_phi " in f" {read} " else "linear" if " p_linear_phi " in f" {read} " else ""
        blocks[-1].instructions.append(Instruction(text, tuple(int(value) for _, value in defined),
                                                   tuple(int(value) for value in _USE.findall(read)), phi))
    if not blocks:
        raise Refusal("the listing's ACO IR holds no block")
    return blocks, classes


def _phi_operands(instruction: Instruction) -> list[int | None]:
    """A phi's operands in its predecessors' order, `None` where one is no value: an `undef`, or a constant."""
    operands = instruction.text.partition(" = ")[2].split(None, 1)[1] if " = " in instruction.text else ""
    found: list[int | None] = []
    for operand in operands.split(","):
        value = _USE.search(operand)
        found.append(int(value.group(1)) if value is not None else None)
    return found


def _live_out(blocks: list[Block], flow: str, of_flow: set[int]) -> dict[int, set[int]]:
    """What is live out of each block along `flow`, of the values `of_flow` allocated by it: the least fixed point
    of the backward equations, a block's reads before its writes and a phi's read charged to its predecessor."""
    reads: dict[int, set[int]] = {}
    writes: dict[int, set[int]] = {}
    from_phis: dict[int, set[int]] = {block.index: set() for block in blocks}
    for block in blocks:
        read: set[int] = set()
        written: set[int] = set()
        preds = block.logical if flow == "logical" else block.linear
        for instruction in block.instructions:
            if instruction.phi:
                if instruction.phi == flow:
                    for pred, value in zip(preds, _phi_operands(instruction), strict=False):
                        if value is not None and value in of_flow and pred in from_phis:
                            from_phis[pred].add(value)
            else:
                read.update(value for value in instruction.uses if value in of_flow and value not in written)
            written.update(value for value in instruction.defs if value in of_flow)
        reads[block.index] = read
        writes[block.index] = written

    successors: dict[int, list[int]] = {block.index: [] for block in blocks}
    for block in blocks:
        for pred in (block.logical if flow == "logical" else block.linear):
            if pred in successors:
                successors[pred].append(block.index)

    live_in: dict[int, set[int]] = {block.index: set(reads[block.index]) for block in blocks}
    live_out: dict[int, set[int]] = {block.index: set(from_phis[block.index]) for block in blocks}
    changed = True
    while changed:
        changed = False
        for block in reversed(blocks):
            out = set(from_phis[block.index])
            for successor in successors[block.index]:
                out |= live_in[successor]
            entering = reads[block.index] | (out - writes[block.index])
            if out != live_out[block.index] or entering != live_in[block.index]:
                live_out[block.index] = out
                live_in[block.index] = entering
                changed = True
    return live_out


def _loop_spans(blocks: list[Block]) -> list[tuple[int, int]]:
    """Each loop as the positions of its header and of its last block, the one before its exit: ACO lays a loop's
    blocks in a run, a loop inside another wholly within it."""
    spans: list[tuple[int, int]] = []
    for at, block in enumerate(blocks):
        if "loop-header" not in block.kinds:
            continue
        depth = 0
        last = len(blocks) - 1
        for after in range(at + 1, len(blocks)):
            kinds = blocks[after].kinds
            if "loop-exit" in kinds:
                if depth == 0:
                    last = after - 1
                    break
                depth -= 1
            if "loop-header" in kinds:
                depth += 1
        spans.append((at, last))
    return spans


def analyse(listing: str) -> Kernel:
    """A listing's kernel: its peak, and what each of its loops carries."""
    blocks, classes = parse(listing)
    sizes = {value: registers(register_class) for value, register_class in classes.items()}
    logical = {value for value, register_class in classes.items() if register_class.startswith("v")}
    linear = {value for value, register_class in classes.items() if register_class.startswith("lv")}
    out_logical = _live_out(blocks, "logical", logical)
    out_linear = _live_out(blocks, "linear", linear)

    def held(values: set[int]) -> int:
        return sum(sizes[value] for value in values)

    peak = 0
    peak_block = blocks[0].index
    peak_line = ""
    entering: dict[int, set[int]] = {}
    for block in blocks:
        live = out_logical[block.index] | out_linear[block.index]
        count = held(live)
        if count > peak:
            peak, peak_block, peak_line = count, block.index, "its end"
        for instruction in reversed(block.instructions):
            live -= set(instruction.defs)
            if not instruction.phi:
                live |= {value for value in instruction.uses if value in sizes and sizes[value] > 0}
            count = held(live)
            if count > peak:
                peak, peak_block, peak_line = count, block.index, instruction.text
        entering[block.index] = live

    loops = []
    for first, last in _loop_spans(blocks):
        inside = blocks[first:last + 1]
        touched: set[int] = set()
        for block in inside:
            for instruction in block.instructions:
                touched.update(instruction.defs)
                touched.update(instruction.uses)
        header = blocks[first]
        through = entering[header.index] & (out_logical[blocks[last].index] | out_linear[blocks[last].index])
        riders = sorted(through - touched)
        loops.append(Loop(header.index, blocks[last].index, held(entering[header.index]), held(set(riders)),
                          tuple(riders)))
    return Kernel(peak, peak_block, peak_line, tuple(loops))


def summary(name: str, kernel: Kernel) -> str:
    """A kernel a line: its peak and where, and the loop that carries the most untouched."""
    line = f"{name:<34} peak {kernel.peak:>3} in BB{kernel.block}"
    if kernel.loops:
        most = max(kernel.loops, key=lambda loop: loop.riding)
        line += f", {len(kernel.loops)} loops, the most ridden BB{most.header} with {most.riding} of {most.live}"
    return line


def detail(name: str, kernel: Kernel) -> str:
    """A kernel whole: where its peak stands, and each loop with what rides it."""
    lines = [f"{name}: peak {kernel.peak} registers in BB{kernel.block}, at {kernel.line}"]
    for loop in kernel.loops:
        named = ", ".join(f"%{value}" for value in loop.riders[:_RIDERS_NAMED])
        more = len(loop.riders) - _RIDERS_NAMED
        lines.append(f"  loop BB{loop.header}..BB{loop.last}: {loop.live} live into it, {loop.riding} riding it"
                     + (f": {named}" if named else "") + (f" and {more} more" if more > 0 else ""))
    return "\n".join(lines)


def report(folder: Path, only: str | None) -> int:
    """Every listing of `folder`, a line a kernel, or `only` whole."""
    listings = sorted(folder.glob("*.txt"))
    if not listings:
        raise Refusal(f"there is no listing in {folder}: `--pipeline-code={folder}` writes them")
    if only is not None:
        chosen = folder / f"{only}.txt"
        if not chosen.is_file():
            raise Refusal(f"there is no listing of {only} in {folder}")
        print(detail(only, analyse(read_text(chosen))))
        return 0
    for listing in listings:
        text = read_text(listing)
        # A pipeline another stage wrote, or a table of the run's own, holds no program of ACO's.
        if _SECTION in text:
            print(summary(listing.stem, analyse(text)))
    return 0
