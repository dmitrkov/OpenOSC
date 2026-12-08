# Watchdog and resets

This document tells how the firmware ends a run that cannot continue, what it records before the reset, and
how to read that record on the instrument. It applies to both images: Recovery and the application.

## The watchdog

The firmware uses the independent watchdog IWDG1, which runs on the LSI clock. The factory boot starts it.
Each image takes it over as the first step of its start (`Watchdog::start()` in `Board::initialize()`):
prescaler /32 and reload 4095, which is 4.1 s at the nominal 32 kHz.

If the image cannot confirm the new settings, it records an `InitFailure` and resets at once. It does not
run on unknown settings.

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

| Field | Contents |
| --- | --- |
| `cause` | Why the run ended, see [How a run ends](#how-a-run-ends). |
| `source` | The image that wrote the record: 1 Recovery, 2 application. |
| `pc`, `lr` | Addresses that locate the failure. Their meaning depends on the cause. |
| `cfsr`, `hfsr` | The fault status registers `SCB->CFSR` and `SCB->HFSR` at that moment. |
| `detail` | One number that depends on the cause. |

A record counts only when its magic word (`WDOG`) and its checksum are correct. The RAM holds random data
after a power-on.

The word after the record holds the stage of the application's main loop (`RunStage`). The loop writes it
at each stage of a pass. When a reset comes with no record, the stage tells where the loop was.

At its start an image copies the record and the reset flags of `RCC_RSR` into `boot_diagnostics`. Recovery
only reads them. The application clears both, so the next start shows a new cause.

On a ZT703S the record and the flags stay correct through the reset and the factory boot. `SYSTem:RESet:TEST`
showed this. After a reset the flags always include the software reset next to the cause: the chain from
the factory boot to Recovery makes one.

## How a run ends

| End of the run | `cause` | `pc`, `lr` | `detail` | Reset | Flag in `RCC_RSR` |
| --- | --- | --- | --- | --- | --- |
| A fault (`HardFault_Handler`) | 1 `Fault` | The stacked PC and LR | The address of the failed access when the core latched one. If not: 0, or 1 when the stacked frame was not readable | At once | Software |
| An interrupt with no handler (`Default_Handler`) | 2 `Interrupt` | 0 | The vector number | At once | Software |
| A failed LVGL assertion | 6 `Assert` | `pc`: the code that called the assertion | LVGL heap: free bytes in the high 16 bits, the largest free block in the low 16 bits | At once | Software |
| The watchdog settings are not confirmed at the start | 3 `InitFailure` | 0 | `0x57440001` | At once | Software |
| A start that failed (`Board::initialize()`, the clock) | 3 `InitFailure` | 0 | The error code of the start | By the watchdog | Watchdog |
| A `malloc` in the application, which has no C heap | 3 `InitFailure` | 0 | `0x48454150`, the letters `HEAP` | By the watchdog | Watchdog |
| The stack reached its guard | 5 `StackOverflow` | 0 | The number of guard words that stayed intact | By the watchdog | Watchdog |
| A stall | 4 `Stall` | `pc`: the code that serviced the wait. `lr`: the code that the millisecond tick interrupted. Without a wait, `pc` is the interrupted code. | Milliseconds since the last progress | By the watchdog | Watchdog |
| A loop with interrupts masked, a core lockup | No record | | | By the watchdog | Watchdog |
| A brownout or a power-on | No record | | | | Brownout or power-on |

"By the watchdog" means that the firmware writes the record, stops feeding the watchdog and waits in a
loop. The reset comes at most 4.1 s later, and the screen does not change during that time. "At once" is
a system reset request (`SystemReset::now()`). If the request fails, the watchdog resets the image.

The fault handlers call no function and feed no watchdog. They read the stacked frame only when it is
in DTCM, so a damaged stack pointer gives a record with `pc` 0 and not a second fault.

A stall record that is no longer true is removed. This happens when the main loop makes a new pass after
all, and when the run ends on request (power off, restart, a start of the other image). A stall never
replaces a record of the other image.

A fault in Recovery makes Recovery show its menu at the next start. It does not start the application
automatically into the same fault.

## The stack guard

The application's stack grows down in DTCM to the end of `.bss`. The lowest 64 words of the stack hold a
pattern (`StackGuard`). The main loop checks them in each pass. A changed word ends the run with a
`StackOverflow` record.

`scripts/test_stack_budget.py` checks the linked ZT703S image in CI: the deepest known call chain must stay
above the guard with a reserve. `SYSTem:STACk?` gives the measured margin on the instrument.

## The C heap

The application allocates from the LVGL pool only. `malloc` is linked, because library code refers to it,
but nothing calls it. The application's `_sbrk` (`src/application/heap_guard.cpp`) ends the run with the
`HEAP` record if something does. `scripts/test_no_heap.py` checks in CI that no other `_sbrk` is linked.

## What the instrument shows

After an unexpected end of the last run, the application shows a notice at its start. **Settings → About**
shows the same text in one line. The text has two parts: the reset and the cause.

| Text | Meaning |
| --- | --- |
| `IWDG stack 12` | Watchdog reset. The stack reached its guard, 12 guard words stayed intact. |
| `SOFT fault 0804A1B2` | Software reset. A fault at that address. |
| `IWDG init 48454150` | Watchdog reset. A `malloc` in the application. |
| `IWDG stall 08074468` | Watchdog reset. A stall, with the address of the code. |
| `IWDG at render` | Watchdog reset with no record. The main loop was in its render stage. |
| `POWER` | A power-on or a brownout. |

A power-on, a requested restart and a stall of Recovery that did not end in a watchdog reset are not
unexpected. The instrument shows no notice for them.

## SCPI commands

| Command | Answer |
| --- | --- |
| `SYSTem:RESet?` | `flags,cause,source,pc,lr,cfsr,hfsr,detail,watchdog,stage`. `flags` is `RCC_RSR` at this start. `cause` 0 means no record. `watchdog` is the watchdog status of this run: 1 configured, 2 settings not confirmed, 4 halted, 8 stalled. `stage` is the stage of the last run: 1 start, 2 data, 3 remote, 4 service, 5 files, 6 display, 7 input, 8 shot (a screenshot), 9 decode, 10 store, 11 render, 0 unknown. |
| `SYSTem:RESet:TEST <end>` | Ends the run as a failure does, to test the record on an instrument. `<end>` is `WATChdog` (a failed start, detail `0x54455354`), `FAULt`, `HANG` or `ASSert`. USB sessions only. There is no answer. Send `SYSTem:RESet?` after the next start. |
| `SYSTem:STACk?` | `untouched,painted` in bytes. At the start the free stack above the guard is painted with a pattern. `untouched` is the part that the stack never reached: an upper limit of the margin. |
| `SYSTem:STALl?` | `count,longest_ms` and then the last entries as `at_ms:ms:causes`. An entry is a pass of the main loop of 50 ms or more, or a gap of 1 s or more between frames in Auto. The causes are letters: `S` save, `T` theme, `G` guard, `Q` capture quiet, `P` capture paused, `F` frame gap. |
| `SYSTem:MEMory?` | `valid,total,used,peak,free,largest_free,fragmentation_pct` of the LVGL pool, in bytes. |

Example: after `SYSTem:RESet:TEST HANG` a ZT703S reset in 4.1 s and answered
`0x05400000,4,2,0x08074468,0x08074457,0,0,0x00000BB8,1,3`. The flags are watchdog, software and pin. The
record is a stall (4) of the application (2) after 3000 ms without progress, in the remote stage (3).
