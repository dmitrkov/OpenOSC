"""The application's stack budget, read from the disassembly of its ELF (scripts/test_stack_budget.py).

The stack shares DTCM with .data and .bss and grows down towards _ebss, where StackGuard's words lie
(include/openosc/platform/stack_guard.hpp). main() keeps the controller and the storage objects in its
frame, so most of the stack is taken before the main loop starts; what a key, a SCPI command or a
redraw may use below that is the budget this module measures:

    margin = stack - guard - deepest chain from main - nested interrupts

Frames come from every instruction of a function that lowers the stack pointer, and edges from its
direct calls and tail calls. With -flto the compiler leaves no stack-usage files, so the disassembly is
the one source. A call through a register (a virtual function, an LVGL event, a hook) is not in the
graph: the ones that matter are listed in INDIRECT, and the rest is what the reserve is for.
"""
from dataclasses import dataclass, field
import re

# An exception stacks r0-r3, r12, lr, pc, xPSR (8 words) and, once the interrupted code has used the FPU,
# s0-s15, FPSCR and a reserved word (18 more): 104 bytes, and 4 of padding to an 8-byte boundary
# (ARMv7-M Architecture Reference Manual, B1.5.6 and B1.5.7).
EXCEPTION_FRAME = 108

# The ZT703S application (env:firmware). With -flto main is emitted as main.isra.N.
ROOT = r"^main(\.isra\.\d+)?$"

# Bytes the deepest known chain must leave above the guard, for what the graph does not see: LVGL's
# redraw of nested objects (lv_obj_redraw and lv_obj_refr form a cycle, counted for one level of the
# object tree, about 0.6 KiB a level), the USB class callbacks HAL_PCD_IRQHandler reaches through
# pointers, virtual calls. SYSTem:STACk? on the instrument measures what they really take.
RESERVE = 4096

# Calls through a pointer that deepen a chain, as (caller, callee) patterns of demangled names.
INDIRECT = [
    # The main loop's render (LvglDisplay::render, lv_timer_handler: inlined on the way from run())
    # runs the display's refresh timer.
    (r"^openosc::ApplicationController::run\(\)$", r"^lv_display_refr_timer$"),
    # LV_DRAW_DISPATCH_IDLE_HOOK (include/lv_conf.h): while the display waits on DMA2D the controller's
    # callback serves the capture inside LVGL's drawing (ApplicationController::run, RenderIdle::install).
    (r"^openosc::RenderIdle::run\(unsigned long\)$",
     r"^openosc::ApplicationController::run\(\)::\{lambda\(void\*, unsigned long\)#1\}::_FUN"),
]

# The handlers of the ZT703S application and their NVIC priorities (Interrupts::attach, 5 by default;
# OTG_HS: src/usb/pcd_init.cpp; SysTick: TICK_INT_PRIORITY). A lower number preempts a higher one, so
# one handler of every level may be on the stack at once.
INTERRUPTS = [
    (r"^SysTick_Handler$", 0),
    (r"^openosc::scope::TriggerGate::(timer|exti0|exti15)\(\)$", 3),
    (r"^OTG_HS_IRQHandler$", 4),
    (r"^openosc::scope::CaptureDma::(mdma|dma1Stream0|dma1Stream1|dma2Stream0|dma2Stream1)\(\)$", 5),
    (r"^openosc::scope::FrameStore::interrupt\(\)$", 5),
    (r"^openosc::scope::PulseCounters::interrupt\(\)$", 5),
    (r"^openosc::companion::Uart::transmitted\(\)$", 5),
    (r"^openosc::companion::Uart::open\(\)::\{lambda\(\)#1\}::_FUN\(\)$", 5),
    (r"^openosc::dmm::UartDma::(uartInterrupt|dmaInterrupt)\(\)$", 5),
    (r"^openosc::scope::PulseCounters::capture\(\)$", 6),
    (r"^lv_draw_dma2d_interrupt_handler$", 8),
]
# Every interrupt the application's sources give a priority (attached()), as written there: INTERRUPTS
# was made for exactly these, so a new handler or another priority fails the check until both are
# looked at. Two are not in INTERRUPTS because the ZT703S release image does not hold them: USART3
# (the generator module, ZT706S) and TIM7 (OPENOSC_USB_TRACE builds).
ATTACHED = {
    "MDMA_IRQn": "5", "DMA1_Stream0_IRQn": "5", "DMA1_Stream1_IRQn": "5", "DMA2_Stream0_IRQn": "5",
    "DMA2_Stream1_IRQn": "5", "DMA2_Stream2_IRQn": "5", "TIM4_IRQn": "5", "TIM2_IRQn": "CapturePriority",
    "TIM8_TRG_COM_TIM14_IRQn": "3", "EXTI15_10_IRQn": "3", "EXTI0_IRQn": "3", "BDMA2_Channel1_IRQn": "5",
    "BDMA2_Channel2_IRQn": "5", "UART5_IRQn": "5", "DMA1_Stream4_IRQn": "5", "DMA2D_IRQn": "8",
    "OTG_HS_IRQn": "4", "USART3_IRQn": "Priority", "TIM7_IRQn": "2",
}

_HEAD = re.compile(r"^[0-9a-f]+ <(.*)>:$")
_BRANCH = re.compile(r"^(bl|b|b\.w|b\.n|b[a-z]{2}(?:\.[nw])?|cbz|cbnz)\t(?:.*,\s*)?[0-9a-f]+ <(.+?)(\+0x[0-9a-f]+)?>$")
_REGISTER_CALL = re.compile(r"^(?:blx|bx)\t(?!lr\b)(?:r\d+|ip|sl|fp)\b")
_RANGE = re.compile(r"^([a-z]+)(\d+)-[a-z]+(\d+)$")


def _registers(listing):
    count = 0
    for item in listing.split(","):
        match = _RANGE.match(item.strip())
        count += int(match.group(3)) - int(match.group(2)) + 1 if match else 1
    return count


class Graph:
    """Frames, direct calls and the number of calls through a register of every function of a listing
    (objdump -d --no-show-raw-insn -C). Functions that share a demangled name (static ones of two
    sources) are one node: their frames add up, never too little."""

    def __init__(self, listing):
        self.frames, self.calls, self.indirect = {}, {}, {}
        self.dynamic = set()  # Functions that set sp from a register: their frame is a lower bound.
        self.recursive = set()  # Functions that call themselves.
        self._groups = None   # Call cycles folded into one node each: see _fold().
        name = None
        for line in listing.splitlines():
            match = _HEAD.match(line)
            if match:
                name = match.group(1)
                self.frames.setdefault(name, 0)
                self.calls.setdefault(name, set())
                self.indirect.setdefault(name, 0)
                continue
            if name is None or "\t" not in line:
                continue
            code = line[line.index("\t") + 1:].split("@")[0].strip()
            self._instruction(name, code)

    def _instruction(self, name, code):
        operation, _, operands = code.partition("\t")
        operands = operands.strip()
        if operation in ("push", "push.w") or (operation.startswith("stmdb") and operands.startswith("sp!")):
            self.frames[name] += 4 * _registers(operands[operands.index("{") + 1:operands.index("}")])
        elif operation == "vpush":
            inner = operands[operands.index("{") + 1:operands.index("}")]
            self.frames[name] += (8 if inner.lstrip().startswith("d") else 4) * _registers(inner)
        elif operation in ("sub", "sub.w", "subw", "subs") and operands.startswith("sp,"):
            value = re.search(r"#(\d+)", operands)
            if value:
                self.frames[name] += int(value.group(1))
            else:
                self.dynamic.add(name)
        elif operation.startswith("str") and re.search(r"\[sp, #-(\d+)\]!", operands):
            self.frames[name] += int(re.search(r"\[sp, #-(\d+)\]!", operands).group(1))
        elif operation in ("mov", "mov.w") and operands.startswith("sp,"):
            self.dynamic.add(name)  # A variable-length array, alloca: the listing does not tell how much.
        match = _BRANCH.match(code)
        if match:
            if match.group(2) != name:
                self.calls[name].add(match.group(2))
            elif match.group(1) in ("bl", "blx") and not match.group(3):
                self.recursive.add(name)  # A branch to its own start is a loop, a call is a recursion.
        elif _REGISTER_CALL.match(code):
            self.indirect[name] += 1

    def find(self, pattern):
        expression = re.compile(pattern)
        return [name for name in self.frames if expression.search(name)]

    def link(self, caller, callee):
        """A call the listing does not show (through a register): every function matching `caller` calls
        every function matching `callee`. Returns how many of each matched."""
        callers, callees = self.find(caller), self.find(callee)
        for name in callers:
            self.calls[name].update(callee for callee in callees if callee != name)
        self._groups = None
        return len(callers), len(callees)

    @property
    def cycles(self):
        """The functions on a call cycle. Nothing here bounds a recursion: each is counted once."""
        self._fold()
        return {name for members in self._members if len(members) > 1 for name in members} | self.recursive

    def deepest(self, name):
        """The stack the deepest chain from `name` takes, its own frame included, and that chain."""
        self._fold()
        group = self._groups[name]
        chain = [name] + [member for member in self._members[group] if member != name]
        while self._below[group][1] is not None:
            group = self._below[group][1]
            chain += self._members[group]
        return self._below[self._groups[name]][0], chain

    def _fold(self):
        """Folds every call cycle into one node whose frame is the sum of its functions' (one pass through
        each), which leaves a graph without cycles, and finds the deepest chain below every node. Tarjan's
        strongly connected components, without recursion: a node is numbered after all it can reach."""
        if self._groups is not None:
            return
        index, low, on, stack = {}, {}, set(), []
        self._groups, self._members = {}, []
        for start in self.frames:
            if start in index:
                continue
            work = [(start, iter(sorted(self.calls[start])))]
            index[start] = low[start] = len(index)
            stack.append(start); on.add(start)
            while work:
                name, callees = work[-1]
                for callee in callees:
                    if callee not in self.frames:
                        continue
                    if callee not in index:
                        index[callee] = low[callee] = len(index)
                        stack.append(callee); on.add(callee)
                        work.append((callee, iter(sorted(self.calls[callee]))))
                        break
                    if callee in on:
                        low[name] = min(low[name], index[callee])
                else:
                    work.pop()
                    if work:
                        low[work[-1][0]] = min(low[work[-1][0]], low[name])
                    if low[name] == index[name]:
                        members = []
                        while True:
                            member = stack.pop(); on.discard(member)
                            self._groups[member] = len(self._members)
                            members.append(member)
                            if member == name:
                                break
                        self._members.append(sorted(members))
        # Groups are numbered callees first, so one pass in that order sees every callee's answer.
        self._below = []
        for group, members in enumerate(self._members):
            best, through = 0, None
            for callee in sorted({self._groups[c] for m in members for c in self.calls[m] if c in self.frames}):
                if callee != group and self._below[callee][0] > best:
                    best, through = self._below[callee][0], callee
            self._below.append((sum(self.frames[m] for m in members) + best, through))


def _arguments(source, start):
    """The top-level arguments of the call whose opening bracket ends at `start`."""
    depth, item, items = 0, "", []
    for character in source[start:]:
        if character in ")]}" and depth == 0:
            return items + [item.strip()]
        if character == "," and depth == 0:
            items.append(item.strip())
            item = ""
            continue
        depth += (character in "([{") - (character in ")]}")
        item += character
    return []


def attached(source):
    """The interrupts a source gives a priority, as written: Interrupts::attach(irq, handler[, priority])
    (5 when left out, include/openosc/platform/interrupts.hpp) and HAL_NVIC_SetPriority(irq, priority, 0)."""
    found = {}
    for match in re.finditer(r"\bInterrupts::attach\(", source):
        arguments = _arguments(source, match.end())
        if len(arguments) in (2, 3) and re.fullmatch(r"\w+", arguments[0]):
            found[arguments[0]] = arguments[2] if len(arguments) == 3 else "5"
    for match in re.finditer(r"\bHAL_NVIC_SetPriority\(\s*(\w+)\s*,\s*(\w+)", source):
        found[match.group(1)] = match.group(2)
    return found


def interrupts(graph, table):
    """The stack nested interrupts may take: (pattern, priority) rows, one handler of every priority
    level at a time, each on its own exception frame. Returns the total, the bytes of every level and
    the patterns that matched no function."""
    levels, missing = {}, []
    for pattern, priority in table:
        names = graph.find(pattern)
        if not names:
            missing.append(pattern)
            continue
        depth = max(graph.deepest(name)[0] for name in names) + EXCEPTION_FRAME
        levels[priority] = max(levels.get(priority, 0), depth)
    return sum(levels.values()), levels, missing


@dataclass
class Report:
    stack: int
    guard: int
    chain: int = 0
    path: list = field(default_factory=list)
    interrupts: int = 0
    levels: dict = field(default_factory=dict)
    stale: list = field(default_factory=list)  # Table rows that matched nothing in this image.
    dynamic: list = field(default_factory=list)  # Functions whose frame the listing does not tell.
    root: bool = True

    @property
    def margin(self):
        return self.stack - self.guard - self.chain - self.interrupts


def budget(graph, stack, guard, root, handlers, indirect=()):
    """The report of an image: `stack` bytes between _ebss and _estack, `guard` of them StackGuard's,
    the function matching `root` at its top, the interrupt handlers' table and the indirect calls'."""
    report = Report(stack=stack, guard=guard, dynamic=sorted(graph.dynamic))
    for caller, callee in indirect:
        callers, callees = graph.link(caller, callee)
        if not callers or not callees:
            report.stale.append(f"{caller} -> {callee}")
    roots = graph.find(root)
    if not roots:
        report.root = False
        return report
    report.chain, report.path = max(graph.deepest(name) for name in roots)
    report.interrupts, report.levels, missing = interrupts(graph, handlers)
    report.stale += missing
    return report


def problems(report, reserve):
    """Why the image fails the check; nothing when it passes."""
    found = []
    if not report.root:
        return ["the image has no main"]
    for row in report.stale:
        found.append(f"no function matches {row}: the table is out of date")
    for name in report.dynamic:
        found.append(f"{name} lowers the stack by a computed amount: its frame is unknown")
    if report.margin < reserve:
        found.append(f"the deepest chain leaves {report.margin} bytes, less than the reserve of {reserve}")
    return found
