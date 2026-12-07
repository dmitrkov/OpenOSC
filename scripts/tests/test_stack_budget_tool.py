from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import stack_budget as sb

# objdump -d --no-show-raw-insn -C, as arm-none-eabi prints Thumb-2 code.
LISTING = """
firmware.elf:     file format elf32-littlearm

Disassembly of section .text:

08001000 <leaf()>:
 8001000:\tpush\t{r4, lr}
 8001002:\tsub\tsp, #16
 8001004:\tbx\tlr

08001010 <middle(int)>:
 8001010:\tstmdb\tsp!, {r4, r5, r6, r7, r8, lr}
 8001014:\tvpush\t{d8-d9}
 8001018:\tsub.w\tsp, sp, #1024\t@ 0x400
 800101c:\tbl\t8001000 <leaf()>
 8001020:\tb.w\t8001040 <tail()>

08001040 <tail()>:
 8001040:\tpush\t{r3, lr}
 8001042:\tsubw\tsp, sp, #2052\t@ 0x804
 8001046:\tblx\tr3
 8001048:\tbx\tlr

08001060 <main>:
 8001060:\tpush\t{r4, r5, r6, lr}
 8001062:\tsub\tsp, #8
 8001064:\tbl\t8001010 <middle(int)>
 8001068:\tbl\t8001000 <leaf()>
 800106c:\tb.n\t8001064 <main+0x4>

08001080 <first()>:
 8001080:\tpush\t{r4, lr}
 8001082:\tbl\t80010a0 <second()>

080010a0 <second()>:
 80010a0:\tpush\t{r4, r5, r6, lr}
 80010a2:\tbl\t8001080 <first()>

080010c0 <timer()>:
 80010c0:\tpush\t{r4, r5, r6, lr}
 80010c2:\tsub\tsp, #40\t@ 0x28
 80010c4:\tbl\t8001000 <leaf()>

080010e0 <usb()>:
 80010e0:\tpush\t{r4, lr}
 80010e2:\tsub\tsp, #200\t@ 0xc8

08001100 <uart()>:
 8001100:\tpush\t{r4, lr}
 8001102:\tstr.w\tr5, [sp, #-8]!

08001120 <hook()>:
 8001120:\tpush\t{r4, lr}
 8001122:\tsub\tsp, #104\t@ 0x68
"""


class Frames(unittest.TestCase):
    def setUp(self):
        self.graph = sb.Graph(LISTING)

    def test_a_frame_sums_every_instruction_that_lowers_the_stack(self):
        self.assertEqual(self.graph.frames["leaf()"], 8 + 16)
        self.assertEqual(self.graph.frames["middle(int)"], 6 * 4 + 2 * 8 + 1024)  # stmdb, d8-d9, sub.w
        self.assertEqual(self.graph.frames["tail()"], 8 + 2052)
        self.assertEqual(self.graph.frames["uart()"], 8 + 8)  # A pre-indexed store.

    def test_calls_and_tail_calls_are_edges_but_a_branch_inside_the_function_is_not(self):
        self.assertEqual(self.graph.calls["middle(int)"], {"leaf()", "tail()"})
        self.assertEqual(self.graph.calls["main"], {"middle(int)", "leaf()"})

    def test_a_call_through_a_register_is_counted_not_followed(self):
        self.assertEqual(self.graph.indirect["tail()"], 1)
        self.assertEqual(self.graph.indirect["leaf()"], 0)  # bx lr is a return.


class Chains(unittest.TestCase):
    def setUp(self):
        self.graph = sb.Graph(LISTING)

    def test_the_deepest_chain_takes_the_larger_callee(self):
        depth, chain = self.graph.deepest("main")
        self.assertEqual(chain, ["main", "middle(int)", "tail()"])
        self.assertEqual(depth, 24 + 1064 + 2060)

    def test_recursion_is_counted_once_and_reported(self):
        depth, chain = self.graph.deepest("first()")
        self.assertEqual(depth, 8 + 16)
        self.assertEqual(chain, ["first()", "second()"])
        self.assertIn("first()", self.graph.cycles)

    def test_a_listed_indirect_call_becomes_an_edge(self):
        self.assertEqual(self.graph.link(r"^tail\(\)$", r"^hook\(\)$"), (1, 1))
        depth, chain = self.graph.deepest("main")
        self.assertEqual(chain[-1], "hook()")
        self.assertEqual(depth, 24 + 1064 + 2060 + 112)

    def test_a_listed_call_that_matches_nothing_is_reported(self):
        self.assertEqual(self.graph.link(r"^tail\(\)$", r"^gone\(\)$"), (1, 0))


class Recursion(unittest.TestCase):
    def test_a_function_that_calls_itself_is_a_cycle_but_a_loop_to_its_start_is_not(self):
        graph = sb.Graph("08002000 <walk(int)>:\n 8002000:\tpush\t{r4, lr}\n 8002002:\tbl\t8002000 <walk(int)>\n"
                         "\n08002010 <spin()>:\n 8002010:\tpush\t{r4, lr}\n 8002012:\tb.n\t8002010 <spin()>\n")
        self.assertEqual(graph.cycles, {"walk(int)"})

    def test_a_stack_pointer_taken_from_a_register_is_a_frame_of_unknown_size(self):
        graph = sb.Graph("08002000 <array(int)>:\n 8002000:\tpush\t{r7, lr}\n 8002002:\tsub.w\tr3, sp, r2\n"
                         " 8002006:\tmov\tsp, r3\n")
        self.assertEqual(graph.dynamic, {"array(int)"})


class Attached(unittest.TestCase):
    SOURCE = """
        Interrupts::attach(MDMA_IRQn, mdma);
        if (line_==(1U<<15)) Interrupts::attach(EXTI15_10_IRQn,exti15,3); else Interrupts::attach(EXTI0_IRQn,exti0,3);
        if (!Interrupts::attach(BDMA2_Channel1_IRQn, transmitted) ||
            !Interrupts::attach(BDMA2_Channel2_IRQn, [] { if (owner_) owner_->receive(a, b); })) {
        Interrupts::attach(TIM2_IRQn,capture,CapturePriority);
        HAL_NVIC_SetPriority(OTG_HS_IRQn, 4, 0); // Control/data completions precede acquisition bookkeeping.
    """

    def test_every_attached_interrupt_is_read_with_its_priority(self):
        self.assertEqual(sb.attached(self.SOURCE), {
            "MDMA_IRQn": "5", "EXTI15_10_IRQn": "3", "EXTI0_IRQn": "3", "BDMA2_Channel1_IRQn": "5",
            "BDMA2_Channel2_IRQn": "5", "TIM2_IRQn": "CapturePriority", "OTG_HS_IRQn": "4"})

    def test_the_declaration_is_no_attachment(self):
        self.assertEqual(sb.attached("bool Interrupts::attach(IRQn_Type irq, Handler handler, unsigned priority) {"), {})


class Interrupts(unittest.TestCase):
    def setUp(self):
        self.graph = sb.Graph(LISTING)

    def test_one_handler_of_every_priority_may_nest(self):
        # Priority 3: timer 56 + leaf 24; priority 5: the larger of usb 208 and uart 16. Each on its own frame.
        table = [(r"^timer\(\)$", 3), (r"^usb\(\)$", 5), (r"^uart\(\)$", 5)]
        total, levels, missing = sb.interrupts(self.graph, table)
        self.assertEqual(missing, [])
        self.assertEqual(levels, {3: 80 + sb.EXCEPTION_FRAME, 5: 208 + sb.EXCEPTION_FRAME})
        self.assertEqual(total, 80 + 208 + 2 * sb.EXCEPTION_FRAME)

    def test_a_handler_the_image_does_not_hold_is_reported(self):
        total, levels, missing = sb.interrupts(self.graph, [(r"^gone\(\)$", 5)])
        self.assertEqual((total, levels, missing), (0, {}, [r"^gone\(\)$"]))


class Budget(unittest.TestCase):
    def setUp(self):
        self.graph = sb.Graph(LISTING)
        self.table = [(r"^timer\(\)$", 3)]

    def report(self, stack):
        return sb.budget(self.graph, stack=stack, guard=256, root="main", handlers=self.table)

    def test_the_margin_is_what_the_chain_the_interrupts_and_the_guard_leave(self):
        report = self.report(8192)
        self.assertEqual(report.chain, 3148)
        self.assertEqual(report.interrupts, 80 + sb.EXCEPTION_FRAME)
        self.assertEqual(report.margin, 8192 - 256 - 3148 - 80 - sb.EXCEPTION_FRAME)

    def test_the_check_fails_below_the_reserve(self):
        need = 256 + 3148 + 80 + sb.EXCEPTION_FRAME
        self.assertEqual(sb.problems(self.report(need + 4096), reserve=4096), [])
        self.assertTrue(sb.problems(self.report(need + 4095), reserve=4096))

    def test_a_stale_table_fails_the_check(self):
        report = sb.budget(self.graph, stack=65536, guard=256, root="main", handlers=[(r"^gone\(\)$", 5)],
                           indirect=[(r"^tail\(\)$", r"^gone\(\)$")])
        found = sb.problems(report, reserve=4096)
        self.assertEqual(len(found), 2)

    def test_a_frame_of_unknown_size_fails_the_check(self):
        graph = sb.Graph(LISTING + "\n08001200 <variable(int)>:\n 8001200:\tpush\t{r7, lr}\n 8001202:\tsub.w\tsp, sp, r3\n")
        report = sb.budget(graph, stack=65536, guard=256, root="main", handlers=[])
        self.assertEqual(report.dynamic, ["variable(int)"])
        self.assertEqual(len(sb.problems(report, reserve=4096)), 1)

    def test_an_image_without_the_root_fails_the_check(self):
        report = sb.budget(self.graph, stack=65536, guard=256, root="absent", handlers=[])
        self.assertTrue(sb.problems(report, reserve=0))


if __name__ == "__main__":
    unittest.main()
