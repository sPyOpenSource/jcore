# SMP detection under UEFI — design spec

**Date:** 2026-12-14
**Branch:** `smp`
**Goal:** Enumerate processors / detect SMP when booting under UEFI, without relying on the legacy Intel MP Floating Pointer Table.

## Context

This kernel boots via GRUB Multiboot2, which supports both BIOS (VBE) and UEFI (GOP). GRUB calls `ExitBootServices` before jumping to the kernel, so the UEFI System Table is not directly accessible to kernel C code. GRUB abstracts the firmware difference through Multiboot2 tags, including ACPI tables (`ACPI_OLD` type 14 → RSDP; `ACPI_NEW` type 15 → XSDT).

Current `smp_detect()` (`src/arch/smp_detect.c`) only scans legacy BIOS memory regions for the `_MP_` floating pointer:
1. First 1K of EBDA (`0x40E << 4`)
2. Top 1K of base RAM (`0x413` memsize)
3. BIOS ROM (`0x0F0000–0x0FFFFF`)

It then parses the MP Config Table and falls back to the ACPI MADT (RSDP scan in EBDA/`0xE0000–0xFFFFF`). Under pure UEFI neither the MP table nor the RSDP lives in those regions, so processor enumeration fails and the kernel runs single-CPU.

## Approach (selected)

Use the GRUB Multiboot2 ACPI tag (`ACPI_OLD`, type 14) to obtain the RSDP physical address, then reuse the existing ACPI MADT parsing (`acpi_find_madt()` / `smp_read_madt_processors()`) to enumerate processors. This works identically under BIOS and UEFI, stays inside the existing GRUB/Multiboot2 boot abstraction, and requires no UEFI System Table access from kernel code.

Rejected alternatives:
- Extending the legacy RSDP memory scan above 1 MB — UEFI does not guarantee RSDP location; fragile.
- Reading the UEFI System Table configuration table (ACPI 2.0 GUID) — requires preserving `gST` through `ExitBootServices`; arch-specific and breaks the GRUB abstraction.

## Architecture

Processor enumeration stays inside `arch/smp_detect.c` (one clear purpose: discover CPUs and APIC IDs). A thin Multiboot2 ACPI-tag reader in `arch/multiboot.c` hands an RSDP physical address to `smp_detect()`. `smp_detect()` already feeds `present_cpu_ID[]`, `num_processors_present`, and `BSP_id`, consumed by `smp_init()` / `io_apic.c` / `zero.c`.

### Data flow

1. `crt0.S` → `multiboot_main()` receives the Multiboot2 info pointer (EBX).
2. During multiboot tag iteration, look for tag type `ACPI_OLD` (14). Its payload begins with the RSDP physical address (8-byte aligned). Record `acpi_rsdp_addr`.
3. Call `smp_detect(acpi_rsdp_addr)` (new parameter; NULL means "try legacy scan as fallback").
4. `smp_detect()`: if RSDP given, use it directly; otherwise run the existing legacy scan. Validate RSDP checksum, read the XSDT/RSDT pointer at `RSDP+16` (ACPI 2.0 uses XSDT at offset 16; 1.0 uses RSDT).
5. Walk the descriptor table to find the MADT ("APIC" signature, checksum-validated). Reuse existing `acpi_find_madt()` walk logic parameterized on the table pointer.
6. `smp_read_madt_processors()`: iterate MADT entries; type 0 (Processor Local APIC) with enabled flag → record APIC ID; track BSP. Populate `present_cpu_ID[]`, `num_processors_present`, `BSP_id`.
7. `zero.c`: if `smp_detect()` returns 1 → `smp_init()`; else single-CPU path (unchanged).

### Components

- `src/Headers/arch/multiboot.h`: add `MULTIBOOT_TAG_TYPE_ACPI_OLD = 14`, `MULTIBOOT_TAG_TYPE_ACPI_NEW = 15`, and an `acpi_old` tag struct.
- `src/arch/multiboot.c`: tag iteration — capture RSDP from ACPI_OLD tag; expose `multiboot_get_rsdp()` (or pass directly to `smp_detect`).
- `src/Headers/arch/smp_detect.h`: change `smp_detect(void)` → `smp_detect(unsigned long rsdp_addr)`; keep `acpi_find_madt()` reusable.
- `src/arch/smp_detect.c`: add `acpi_find_rsdp_from_addr()` (validate checksum), `acpi_find_xsdt()/acpi_find_rsdt()` walk, `acpi_find_madt_from_rsdp()`; thread RSDP into `smp_detect()`. Keep `smp_read_madt_processors()` largely as-is.
- `src/Interface/zero.c`: update call site `smp_detect(rsdp_addr)`.

## Error handling

- RSDP missing / bad checksum → fall back to legacy scan (BIOS) → if still nothing, report "MP Floating Pointer Structure not found" and run single-CPU (existing behavior).
- MADT missing → proceed with whatever MP table was found (or single CPU), matching existing semantics.
- Malformed MADT entries (length < 2) → skip (existing guard).
- All failures are non-fatal: single-CPU boot remains the safe default.

## Testing

- QEMU UEFI (OVMF) with 2+ vCPUs → confirm `num_processors_present > 1` and correct APIC IDs printed.
- QEMU BIOS (SeaBIOS) → confirm no regression (legacy MP table path still works).
- GRUB Multiboot2 ACPI tag present in both cases (GRUB provides ACPI tags on UEFI and BIOS).

## Out of scope

- Parsing the MP Floating Pointer Table under UEFI (not required for goal A; UEFI firmware generally does not provide one).
- AP startup / `smp_init()` changes (unchanged).
- UEFI runtime services or GOP framebuffer changes (unchanged).
