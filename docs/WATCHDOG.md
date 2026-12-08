# Watchdog and resets

This document tells how the firmware ends a run that cannot continue, what it records before the reset, and
how to read that record on the instrument. It applies to both images: Recovery and the application.

## The watchdog

The firmware uses the independent watchdog IWDG1, which runs on the LSI clock. The factory boot starts it.
Each image takes it over as the first step of its start (`Watchdog::start()` in `Board::initialize()`):
prescaler /32 and reload 4095, which is 4.1 s at the nominal 32 kHz.

If the image cannot confirm the new settings, it resets at once. It does not run on unknown settings. It
records an `InitFailure` for this, but only when no record of the last run is there: that record stays.

The watchdog stops while a debugger halts the core. A window watchdog that an earlier image started
cannot be stopped, so the firmware refreshes it on the same terms as IWDG1.

## When the watchdog is fed

`WatchdogPolicy` (`include/openosc/platform/watchdog_policy.hpp`) decides. It knows three events:

| Event | Call | Meaning |
| --- | --- | --- |
| Heartbeat | `Watchdog::heartbeat()` | One pass of the main loop started. |
| Progress | `Watchdog::progress()` | One step of a long operation in a pass is complete: a NOR sector, a step of an update, a format or a FAT check. |
| Service | `Board::service()` | The code waits. This is the only call that feeds the watchdog. |

The rules:

- A service feeds the watchdog only for 3 s after the last heartbeat or progress (`StallMs`).
- Progress counts only for 30 s after the last heartbeat (`OperationMs`). An operation that needs more
  declares it with `Watchdog::expect()`, up to 600 s (`MaximumOperationMs`).
- Only thread mode with interrupts enabled feeds the watchdog. An interrupt that continues to run does not
  prove that the main loop runs.
- The watchdog is reloaded only when the millisecond tick moved since the last reload. A loop that services
  fast cannot keep it fed when the tick stopped.
- One exception: the soft power-off feeds the watchdog with interrupts masked (`Watchdog::terminalFeed()`).
  No other code may use it.

Two kinds of stall follow from these rules:

| Stall | The watchdog is fed for the last time | Reset |
| --- | --- | --- |
| A wait that continues to service but makes no progress | 3 s after the last progress | About 7 s after the last progress |
| A loop that services nothing, or an interrupt that never returns | Before the stall | About 4 s after the stall starts |

## The reset record

Before a reset that the firmware causes or expects, it writes a `ResetRecord`
(`include/openosc/platform/reset_record.hpp`). The record is 40 bytes at `0x2001FF80` in DTCM. No image
places data there: it is above the RAM of both images and below the Recovery request at `0x2001FFC0`.

The record is ten 32-bit words, in this sequence:

| Word | Field | Contents |
| --- | --- | --- |
| 0 | `magic` | `0x57444F47`, the letters `WDOG`. |
| 1 | `cause` | Why the run ended, see [How a run ends](#how-a-run-ends). |
| 2 | `source` | The image that wrote the record: 1 Recovery, 2 application. |
| 3, 4 | `pc`, `lr` | Addresses that locate the failure. Their meaning depends on the cause. |
| 5 | `excReturn` | The `EXC_RETURN` value of a fault. 0 for the other causes. |
| 6, 7 | `cfsr`, `hfsr` | The fault status registers `SCB->CFSR` and `SCB->HFSR` at that moment. |
| 8 | `detail` | One number that depends on the cause. |
| 9 | `check` | A checksum of the other words. |

A record counts only when its magic word and its checksum are correct. The RAM holds random data after a
power-on.

The word after the record holds the stage of the application's main loop (`RunStage`). The loop writes it
at each stage of a pass. When a reset comes with no record, the stage tells where the loop was.

At its start an image copies the record and the reset flags of `RCC_RSR` into `boot_diagnostics`. The
application then clears both, so the next start shows a new cause. Recovery clears neither the flags nor a
record of the application. It removes only its own records: a fault or interrupt record, when it shows its
menu because of it, and a stall record, when its run ends on request.

On a ZT703S the record and the flags stay correct through the reset and the factory boot. `SYSTem:RESet:TEST`
showed this. After a reset the flags always include the software reset next to the cause: the chain from
the factory boot to Recovery makes one.

## How a run ends

| End of the run | `cause` | `pc`, `lr` | `detail` | Reset | Flag in `RCC_RSR` |
| --- | --- | --- | --- | --- | --- |
| A fault (`HardFault_Handler`) | 1 `Fault` | The stacked PC and LR | The address of the failed access when the core latched one. If not: 0, or 1 when the stacked frame was not readable | At once | Software |
| An interrupt with no handler (`Default_Handler`) | 2 `Interrupt` | 0 | The vector number | At once | Software |
| A failed LVGL assertion | 6 `Assert` | `pc`: the code that called the assertion | LVGL heap: free bytes in the high 16 bits, the largest free block in the low 16 bits | At once | Software |
| The watchdog settings are not confirmed at the start | 3 `InitFailure`, only when no record is there | 0 | `0x57440001` | At once | Software |
| A start that failed | 3 `InitFailure` | 0 | The error code: 2 the display of Recovery, 4 the clock of the application, or the error of `Board::initialize()` | By the watchdog | Watchdog |
| A `malloc` in the application or in Recovery: neither has a C heap | 3 `InitFailure` | 0 | `0x48454150`, the letters `HEAP` | By the watchdog | Watchdog |
| The stack reached its guard | 5 `StackOverflow` | 0 | The number of guard words that stayed intact | By the watchdog | Watchdog |
| A stall in a wait that services | 4 `Stall` | `pc`: the code that called the service. `lr`: the code that the millisecond tick interrupted, or 0 | Milliseconds since the last progress | By the watchdog | Watchdog |
| A stall with no service | 4 `Stall` | `pc`: the code that the millisecond tick interrupted. `lr`: the stacked link register of that code | Milliseconds since the last progress | By the watchdog | Watchdog |
| A loop with interrupts masked, a core lockup | No record | | | By the watchdog | Watchdog |
| A brownout or a power-on | No record | | | | Brownout or power-on |

"By the watchdog" means that the firmware writes the record, stops feeding the watchdog and waits in a
loop. It starts the watchdog before the loop, in case the run ends before the image has taken the watchdog
over. The reset comes at most 4.1 s later, and the screen does not change during that time. "At once" is
a system reset request (`SystemReset::now()`). If the request fails, the watchdog resets the image.

The fault handlers call no function and feed no watchdog. They read the stacked frame only when it is
in DTCM, so a damaged stack pointer gives a record with `pc` 0 and not a second fault.

A stall record that is no longer true is removed. This happens when the main loop makes a new pass after
all, and when the run ends on request (power off, restart, a start of the other image). A stall never
replaces a record of the other image. It does not replace a record of its own image either, unless that
record is an older stall: Recovery keeps its `HEAP` record and the record of its failed start while its menu
waits.

A failed start or a `malloc` does not replace a record of the other image either. Recovery keeps the record
of the application for the next start of the application. When Recovery ends this way while it holds that
record, it writes no record of its own, and the watchdog resets it as in the other cases. The same holds
for the application in the short time before it has read the record at its start: a failed start or a
`malloc` there leaves the record of Recovery in place.

A fault, an interrupt with no handler or a `malloc` in Recovery makes Recovery show its menu at the next
start. It does not start the application automatically into the same failure.

Recovery shows no cause on its screen. It removes a fault or interrupt record of its own, so the menu comes
up once and the cause is not shown anywhere. It keeps its `HEAP` record: the menu comes up at each start
until START APPLICATION is chosen there. The application then shows `IWDG init 48454150` and removes the
record. A power-off loses the record, as it loses each record.

Recovery knows of a `malloc` from its own record only: when it wrote none, because it holds a record of the
application, it starts as usual. Hold F2 at power-on to get the menu then.

## The stack guard

The application's stack grows down in DTCM to the end of `.bss`. The lowest 64 words of the stack hold a
pattern (`StackGuard`). The main loop checks them in each pass. A changed word ends the run with a
`StackOverflow` record.

`scripts/test_stack_budget.py` checks the linked ZT703S image in CI: the deepest known call chain must stay
above the guard with a reserve. `SYSTem:STACk?` gives the measured margin on the instrument.

## The C heap

The application allocates from the LVGL pool only, and Recovery does not allocate. `malloc` is linked in both
images, because library code refers to it, but nothing calls it. Their `_sbrk` (`src/platform/heap_guard.cpp`)
ends the run with the `HEAP` record if something does. `scripts/test_no_heap.py` checks in CI that no other
`_sbrk` is linked in either image.

## What the instrument shows

**Settings → About** shows a line that starts with `Reset:` after each start. Its text has two parts.

1. The reset, from the flags. The first of these that applies: `WWDG`, `IWDG`, `SOFT`, `POWER` (a power-on
   or a brownout), `PIN`.
2. The cause, from the record: `fault`, `stall` or `assert` with `pc`, `irq` with the vector, `init` with
   `detail`, `stack` with the guard words that stayed intact. A watchdog reset with no record gives `at` and
   the stage of the main loop. With no flag and no record the text is `none`.

| Text | Meaning |
| --- | --- |
| `IWDG stack 12` | Watchdog reset. The stack reached its guard, 12 guard words stayed intact. |
| `SOFT fault 0804A1B2` | Software reset. A fault at that address. |
| `IWDG init 48454150` | Watchdog reset. A `malloc` in the application or in Recovery. |
| `IWDG stall 08074468` | Watchdog reset. A stall, with the address of the code. |
| `IWDG at render` | Watchdog reset with no record. The main loop was in its render stage. |

After an unexpected end of the last run, the application also shows a notice at its start: `Unexpected reset:`
and the same text. An end is unexpected when the flags show a watchdog reset or when a record is
there. A stall record of Recovery without a watchdog reset does not count.

The notice does not always come. A notice about the disk, the boot profile or the settings comes first
and replaces it. Calibration files that the start archived replace it also. About and `SYSTem:RESet?` still
tell the cause.

## SCPI commands

| Command | Answer |
| --- | --- |
| `SYSTem:RESet?` | `flags,cause,source,pc,lr,cfsr,hfsr,detail,watchdog,stage`. `flags` is `RCC_RSR` at this start. `cause` 0 means no record. `watchdog` is the watchdog status of this run: 1 configured, 2 settings not confirmed, 4 halted, 8 stalled. `stage` is the stage of the last run: 1 start, 2 data, 3 remote, 4 service, 5 files, 6 display, 7 input, 8 shot (a screenshot), 9 decode, 10 store, 11 render, 0 unknown. |
| `SYSTem:RESet:TEST <end>` | Ends the run as a failure does, to test the record on an instrument. `<end>` is `WATChdog` (a failed start, detail `0x54455354`), `FAULt`, `HANG` or `ASSert`. USB sessions only. There is no answer. Send `SYSTem:RESet?` after the next start. |
| `SYSTem:STACk?` | `untouched,painted` in bytes. At the start the free stack above the guard is painted with a pattern. `untouched` is the part that the stack never reached: an upper limit of the margin. |
| `SYSTem:STALl?` | `count,longest_ms` and then the last entries as `at_ms:ms:causes`. An entry is a pass of the main loop of 50 ms or more, or a gap between frames in Auto of 1 s plus two record durations or more. The causes are letters: `S` save, `T` theme, `G` guard, `Q` capture quiet, `P` capture paused, `F` frame gap. |
| `SYSTem:MEMory?` | `valid,total,used,peak,free,largest_free,fragmentation_pct` of the LVGL pool, in bytes. |

Example: after `SYSTem:RESet:TEST HANG` a ZT703S reset in 4.1 s and answered
`0x05400000,4,2,0x08074468,0x08074457,0,0,0x00000BB8,1,3`. The flags are watchdog, software and pin. The
record is a stall (4) of the application (2) after 3000 ms without progress, in the remote stage (3).
