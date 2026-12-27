# Competition implementation status

Nebula now exposes 75 stable tweak IDs and a single competition-oriented
workflow. `Applied` means that the requested state was read back successfully;
it is not a claim of a universal FPS or latency gain.

## Implemented

- Evidence metadata, compatibility rules and hardware-bound local validation.
- Safe `Apply All`: diagnostic and unvalidated experimental controls remain
  manual; validated experiments become eligible after five successful A/B
  pairs on the same hardware/driver fingerprint.
- Explicit game HighQoS, Above Normal priority, soft CPU Sets and
  I/O/memory priority with exact process-identity restoration.
- Fixed background CPU, I/O and memory guards with strict protected, visible
  and audible process exclusions; new helpers are discovered every 60 seconds.
- Efficient-core placement for eligible background workers on hybrid CPUs.
- Hidden browser, maintenance and Game Bar process guards.
- SysMain pause before game launch with exact compare-and-swap restoration;
  skipped for auto-attachment to an already running game.
- Reversible desktop slideshow, animation and transparency controls.
- Temporary-plan AHCI, NVMe and disk-idle settings, plus driver-enumerated Wi-Fi
  roaming control before game launch.
- Native on-demand ETW capture for DXGI frame pacing and system DPC/ISR,
  context-switch, hard-fault and disk events. No external telemetry executable
  is launched and ETW is disabled during normal sessions.
- Tray self-throttling with Below Normal priority and EcoQoS.
- Static executable hardening, SHA-256 generation and no normal or migration
  path that reads or writes mouse settings.

## Recovery and boundaries

Registry, power, process, service, display, desktop and network changes are
journaled before application. Restoration checks PID plus creation time or the
current Windows value before replacing it, so a third-party change is not
overwritten. The watchdog and next-launch recovery use the same journal.

Nebula never edits Fortnite files or settings, never uses Realtime priority,
never opens an anti-cheat process and never changes Defender, VBS, BIOS or mouse
configuration. Driver-specific controls are skipped when the driver does not
enumerate an exact supported value.

## Remaining physical validation

Compilation and simulated state tests cannot certify a performance gain on
every PC. Release qualification still requires recoverable hardware testing on
Windows 10 19041 and Windows 11 across homogeneous and hybrid CPUs, SATA/NVMe,
Ethernet/Wi-Fi/VPN and multi-monitor systems. A tweak that regresses p95, p99,
stutters, audio/network stability or loses ETW events must not be locally
validated.
