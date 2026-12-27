# Restoration reference

The only reference is the value found on the PC just before the session changes
it. `Scan PC` is informative: it shows what is already set and never writes.

## Rules

1. A value that is already optimized is not written and not journaled, so
   stopping Nebula leaves it exactly as it was.
2. Each change is written to `session-journal.json` before it is applied. The
   file is flushed to the disk and the previous version is kept as `.bak`.
3. At the end, Nebula restores a value only if Windows still holds the one
   Nebula wrote. If the user or Windows changed it since, that choice wins and
   the entry counts as settled. It never blocks the next session.
4. A value that did not exist before is removed again.
5. If Windows refuses a restore, only that entry stays in the journal and new
   sessions are blocked until `Retry` succeeds.
6. Pointer settings are never read or written.

| Tweaks | Restoration |
|---|---|
| 0, 23-25, 37-39, 44, 71-73 | Changed on a temporary copy of the active power plan. The original plan is reactivated and the copy deleted. A plan the user selects meanwhile is kept. |
| 1, 57 | Requests to Windows that are released. 57 is only requested when Windows applies it to every process (`GlobalTimerResolutionRequests=1`). |
| 2-10, 12, 15-18, 70, 76, 77 | Exact registry existence, type and bytes. 12 and 76 change one token and keep the others. An existing 77 policy is never replaced. |
| 11, 13, 14, 19-22, 26, 27, 29-36, 54-56, 60-66 | Process settings, identified by PID and creation time. They disappear with the process, so a refusal waits for its end instead of blocking. |
| 28 | Changed before launch only, never during a game, and not stored in Windows. |
| 40-43, 75 | Complete FilterKeys, StickyKeys, ToggleKeys and keyboard repeat values. |
| 45 | DNS list of the adapter. An unplugged adapter keeps its entry for later. |
| 46-53, 74 | Driver values, then one adapter restart. The restart waits until the game is closed and stays in the journal. |
| 58, 59, 67 | The service state caused by Nebula is logged first, then resumed. Startup type is never changed. |
| 68, 69 | Desktop slideshow and window animations. |

## Crash

A small watchdog process inherits a handle on Nebula before anything changes.
When Nebula disappears it restores the journal, and waits for the end of the
game if the network adapter needs a restart. One process restores at a time: a
new window waits up to 60 seconds, then refuses to start. After a power cut,
restoration happens the next time Nebula is opened.

## Saved settings

A `Saved` setting is kept on purpose when the session ends. Nebula remembers the
value from before the first Save. Unsave can keep the Windows value or put the
previous one back, unless it was changed since.
