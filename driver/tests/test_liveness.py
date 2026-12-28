import unittest

from driver.liveness import analyse, detail, parse, registers, summary
from driver.system import Refusal

# A preheader that makes three values, a loop that reads one of them and carries a fourth round, and an exit that
# reads the two the loop left alone or made. `%2`, two registers wide, rides the loop: live through it, read by none
# of it. `%9` is a scalar, which holds no vector register.
LISTING = """## NIR Shader(s) — The optimized NIR shader(s)

block b0:

## ACO IR — The ACO IR after some optimizations

After Spilling:
ACO shader stage: SW (CS), HW (COMPUTE_SHADER)
BB0
/* logical preds: / linear preds: / kind: top-level, loop-preheader, */
\t v1: %1 = v_first
\t v2: %2 = v_second
\t v1: %3 = v_third
\t s1: %9,  s1: (kill)%10:scc = s_add_u32 %8, 1
\tp_branch BB1
BB1
/* logical preds: BB0, BB1, / linear preds: BB0, BB1, / kind: loop-header, branch, */
\t v1: %4 = p_phi (kill)%3, (kill)%5
\t v1: %5 = v_add_f32 (kill)%4, %1
\t s2: %6 = v_cmp_lt_f32 %5, %1
\tp_cbranch_z %6 BB1, BB2
BB2
/* logical preds: BB1, / linear preds: BB1, / kind: top-level, loop-exit, */
\t v3b: %7 = v_use (kill)%2, (kill)%5
\t v1: (kill)%11 = v_last (kill)%7,  v1: undef

## Assembly — Final Assembly

BB0:
"""


class Registers(unittest.TestCase):
    def test_a_class_holds_its_vector_registers_and_a_scalar_none(self) -> None:
        self.assertEqual(registers("v1"), 1)
        self.assertEqual(registers("v3"), 3)
        self.assertEqual(registers("lv1"), 1)
        self.assertEqual(registers("v3b"), 1)
        self.assertEqual(registers("v6b"), 2)
        self.assertEqual(registers("s2"), 0)
        with self.assertRaises(Refusal):
            registers("x1")


class Parsing(unittest.TestCase):
    def test_blocks_carry_their_predecessors_kinds_and_values(self) -> None:
        blocks, classes = parse(LISTING)
        self.assertEqual([block.index for block in blocks], [0, 1, 2])
        self.assertEqual(blocks[1].logical, (0, 1))
        self.assertEqual(blocks[1].kinds, frozenset({"loop-header", "branch"}))
        self.assertEqual(blocks[0].instructions[3].defs, (9, 10))
        self.assertEqual(blocks[0].instructions[3].uses, (8,))
        self.assertEqual(blocks[1].instructions[0].phi, "logical")
        self.assertEqual(classes[7], "v3b")
        self.assertEqual(blocks[2].instructions[1].uses, (7,), "an undef operand is no value")

    def test_a_listing_with_no_program_of_the_drivers_is_refused(self) -> None:
        with self.assertRaisesRegex(Refusal, "no ACO IR"):
            parse("## NIR Shader(s)\n\nblock b0:\n")
        with self.assertRaisesRegex(Refusal, "no block"):
            parse("## ACO IR — The ACO IR\n\nACO shader stage: SW (CS)\n")


class Liveness(unittest.TestCase):
    def test_the_peak_counts_registers_and_a_rider_is_what_a_loop_never_touches(self) -> None:
        kernel = analyse(LISTING)
        # In the loop `%1`, `%2` (two registers) and the value carried round are live together: four. Nowhere more:
        # the preheader ends on `%1`, `%2` and `%3`, four as well, and the first to reach it is named.
        self.assertEqual(kernel.peak, 4)
        self.assertEqual(kernel.block, 0)
        self.assertEqual(len(kernel.loops), 1)
        loop = kernel.loops[0]
        self.assertEqual((loop.header, loop.last), (1, 1))
        self.assertEqual(loop.riders, (2,), "%1 is read in the loop, %3 feeds its phi, and %2 only rides")
        self.assertEqual(loop.riding, 2)
        self.assertEqual(loop.live, 3, "%1 and %2 into the header, the phi's operand its predecessors'")

    def test_a_kernel_is_a_line_or_whole(self) -> None:
        kernel = analyse(LISTING)
        self.assertEqual(summary("media", kernel),
                         "media                              peak   4 in BB0, 1 loops, the most ridden BB1 with 2 of 3")
        self.assertEqual(detail("media", kernel).splitlines()[1],
                         "  loop BB1..BB1: 3 live into it, 2 riding it: %2")


if __name__ == "__main__":
    unittest.main()
