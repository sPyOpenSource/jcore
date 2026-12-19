# SMP detection under UEFI — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Detect SMP and enumerate processors when booting under UEFI by reading the ACPI RSDP from the GRUB Multiboot2 `ACPI_OLD` tag, reusing the existing MADT parser — without relying on the legacy Intel MP Floating Pointer Table.

**Architecture:** `multiboot.c` gains `multiboot_get_rsdp()` which walks Multiboot2 tags (established `minic.c` pattern) for type `ACPI_OLD` (14) and returns the RSDP physical address. `smp_detect(unsigned long rsdp_addr)` uses it when provided, validates the RSDP checksum, finds the MADT via XSDT (ACPI 2.0+) or RSDT (ACPI 1.0), and reuses `smp_read_madt_processors()`; otherwise falls back to the existing legacy BIOS scan. `zero.c` passes `multiboot_get_rsdp()` into `smp_detect()`.

**Tech Stack:** C (kernel), x86, GRUB Multiboot2, ACPI 1.0/2.0, QEMU (BIOS + OVMF UEFI) for testing.

## Global Constraints

- Physical addresses are identity-mapped (`phystokv(x) == x`, `src/arch/minic.c:11`), so RSDP/XSDT/MADT physical addresses can be dereferenced directly — matching the existing `acpi_find_rsdp()`/`acpi_find_madt()` pattern.
- Multiboot2 tags begin at `boot_info + 8` (`boot_info` is `extern unsigned int`, `src/Headers/arch/multiboot.h:163`); each tag is walked as `tag = (struct multiboot_tag *)((u4_t)tag + ((tag->size + 7) & ~7))`, terminating on `tag->type == 0` (pattern in `src/arch/minic.c:16-37`).
- `smp_detect()` is declared in `src/Headers/arch/smp.h:21` and defined in `src/arch/smp_detect.c:543`; called at `src/Interface/zero.c:274`.
- `apic_found` is `extern int apic_found;` (`src/Headers/arch/lapic.h:14`), defined in `src/arch/lapic.c:13`.
- `MAX_NR_CPUS == 15` (SMP), `MAX_IO_APICS == 4`, `MAX_IRQ_SOURCES == 128` (`src/Headers/arch/smp.h`).
- Build: `make` produces `jxcore`; `run.sh` builds a BIOS+UEFI ISO and launches QEMU. Default QEMU `-smp 1`; SMP tests need `-smp 2+` (and OVMF for UEFI).
- All failure paths are non-fatal: single-CPU boot remains the safe default. No new subsystem, no AP-startup changes, no UEFI runtime-service access.

---

### Task 1: Add ACPI tag types and `multiboot_get_rsdp()` declaration

**Files:**
- Modify: `src/Headers/arch/multiboot.h:103-106` (after `struct multiboot_tag`)
- Modify: `src/Headers/arch/multiboot.h:163` (near `extern unsigned int boot_info;`)

**Interfaces:**
- Produces: `#define MULTIBOOT_TAG_TYPE_ACPI_OLD 14`, `#define MULTIBOOT_TAG_TYPE_ACPI_NEW 15`, `struct multiboot_tag_acpi_old { u4_t type; u4_t size; u8_t rsdp_addr; };`, `extern unsigned long multiboot_get_rsdp(void);` — consumed by Task 2 and Task 5.

- [ ] **Step 1: Add ACPI tag constants and struct**

```c
/* After struct multiboot_tag (multiboot.h:103-106). */
#define MULTIBOOT_TAG_TYPE_ACPI_OLD  14
#define MULTIBOOT_TAG_TYPE_ACPI_NEW  15

struct multiboot_tag_acpi_old {
    u4_t type;      /* = MULTIBOOT_TAG_TYPE_ACPI_OLD */
    u4_t size;
    u8_t rsdp_addr; /* RSDP physical address */
};
```

- [ ] **Step 2: Declare `multiboot_get_rsdp()`**

```c
/* Near extern unsigned int boot_info; (multiboot.h:163). */
extern unsigned long multiboot_get_rsdp(void);
```

- [ ] **Step 3: Commit**

```bash
git add src/Headers/arch/multiboot.h
git commit -m "spec: add Multiboot2 ACPI tag types and multiboot_get_rsdp() declaration"
```

---

### Task 2: Implement `multiboot_get_rsdp()` in multiboot.c

**Files:**
- Modify: `src/arch/multiboot.c` (after `multiboot_main`, before end of file, around line 543)

**Interfaces:**
- Consumes: `MULTIBOOT_TAG_TYPE_ACPI_OLD`, `struct multiboot_tag_acpi_old`, `boot_info` (from Task 1).
- Produces: `unsigned long multiboot_get_rsdp(void)` — returns the RSDP physical address, or `0` if no ACPI_OLD tag is present. Consumed by Task 5.

- [ ] **Step 1: Write the failing test**

Kernel code has no unit-test harness; verification is via build + QEMU (Task 6). The "failing test" here is a compile check: reference `multiboot_get_rsdp()` from `zero.c` before it exists — confirm it fails to link.

```bash
# Expected: undefined reference to `multiboot_get_rsdp'
make 2>&1 | grep -i "multiboot_get_rsdp" || true
```

- [ ] **Step 2: Implement `multiboot_get_rsdp()`**

```c
unsigned long multiboot_get_rsdp(void)
{
    struct multiboot_tag *tag = (struct multiboot_tag *) (boot_info + 8);

    while (tag->type != 0) {
        if (tag->size < 8)
            break;
        if (tag->type == MULTIBOOT_TAG_TYPE_ACPI_OLD) {
            struct multiboot_tag_acpi_old *acpi =
                (struct multiboot_tag_acpi_old *) tag;
            return acpi->rsdp_addr;
        }
        tag = (struct multiboot_tag *) ((u4_t) tag + ((tag->size + 7) & ~7));
    }

    return 0;
}
```

- [ ] **Step 3: Build to confirm it compiles**

```bash
make
```
Expected: build succeeds, `jxcore` produced.

- [ ] **Step 4: Commit**

```bash
git add src/arch/multiboot.c
git commit -m "feat: implement multiboot_get_rsdp() reading ACPI_OLD tag"
```

---

### Task 3: Change `smp_detect()` signature to accept an RSDP address

**Files:**
- Modify: `src/Headers/arch/smp_detect.h:164`

**Interfaces:**
- Consumes: nothing new.
- Produces: `int smp_detect(unsigned long rsdp_addr);` — `rsdp_addr` is the RSDP physical address from GRUB, or `0` to mean "legacy scan only". Consumed by Task 4 (definition) and Task 5 (call site).

- [ ] **Step 1: Update the declaration**

```c
// Scan for Intel's MP floating pointer stucture
int smp_detect(unsigned long rsdp_addr);    // returns 1 if MP else 0; rsdp_addr from GRUB ACPI tag, or 0 for legacy-only
//void smp_debug_printf(int dbg_level, const char *fmt, ...);
//void print_screen(const char * str);
void smp_init(void);
```

- [ ] **Step 2: Commit**

```bash
git add src/Headers/arch/smp_detect.h
git commit -m "spec: smp_detect() takes optional RSDP address from GRUB"
```

---

### Task 4: Add ACPI RSDP/MADT parsing and rework `smp_detect()`

**Files:**
- Modify: `src/arch/smp_detect.c` (add functions after `acpi_find_madt()`, rework `smp_detect()` at line 543)

**Interfaces:**
- Consumes: `rsdp_addr` parameter; existing `acpi_checksum_ok()` (line 446), `smp_read_madt_processors()` (line 499).
- Produces: `acpi_rsdp_valid()`, `acpi_find_table_from_rsdp()`, `acpi_find_madt_from_rsdp()`, `smp_read_madt_processors_from_madt()`, reworked `smp_detect(unsigned long rsdp_addr)`. Existing `smp_read_madt_processors()` becomes a thin wrapper preserving legacy behavior.

- [ ] **Step 1: Add `acpi_rsdp_valid()` and `acpi_find_table_from_rsdp()`**

```c
// Validate an RSDP structure: signature "RSD PTR " + checksum over the first 20 bytes.
static int acpi_rsdp_valid(unsigned char *rsdp)
{
    if (strncmp((char *) rsdp, "RSD PTR ", 8) != 0)
        return 0;
    if (!acpi_checksum_ok(rsdp, 20))
        return 0;
    return 1;
}

// Find an ACPI table by 4-byte signature (e.g. "APIC" for the MADT) starting
// from an RSDP. Prefers the 64-bit XSDT (ACPI 2.0+, offset 24) over the
// 32-bit RSDT (ACPI 1.0, offset 16). Returns the table pointer or NULL.
static unsigned char *acpi_find_table_from_rsdp(unsigned char *rsdp,
                                                const char *sig)
{
    unsigned char *table_hdr;
    unsigned long length, i;

    if (!acpi_rsdp_valid(rsdp))
        return NULL;

    // ACPI 2.0+: XSDT at offset 24 (64-bit entries). Revision byte at offset 15.
    if (rsdp[15] >= 2)
        table_hdr = (unsigned char *) *(unsigned long *) (rsdp + 24);
    else
        table_hdr = NULL;

    if (table_hdr == NULL || strncmp((char *) table_hdr, "XSDT", 4) != 0) {
        // Fall back to RSDT at offset 16 (32-bit entries).
        table_hdr = (unsigned char *) *(unsigned long *) (rsdp + 16);
        if (table_hdr == NULL || strncmp((char *) table_hdr, "RSDT", 4) != 0)
            return NULL;
        length = *(unsigned long *) (table_hdr + 4);
        if (!acpi_checksum_ok(table_hdr, length))
            return NULL;
        for (i = 36; i + 4 <= length; i += 4) {
            unsigned char *table =
                (unsigned char *) *(unsigned long *) (table_hdr + i);
            if (table != NULL && strncmp((char *) table, sig, 4) == 0
                && acpi_checksum_ok(table, *(unsigned long *) (table + 4)))
                return table;
        }
        return NULL;
    }

    length = *(unsigned long *) (table_hdr + 4);
    if (!acpi_checksum_ok(table_hdr, length))
        return NULL;
    for (i = 36; i + 8 <= length; i += 8) {
        unsigned char *table =
            (unsigned char *) *(unsigned long *) (table_hdr + i);
        if (table != NULL && strncmp((char *) table, sig, 4) == 0
            && acpi_checksum_ok(table, *(unsigned long *) (table + 4)))
            return table;
    }
    return NULL;
}

static unsigned char *acpi_find_madt_from_rsdp(unsigned char *rsdp)
{
    return acpi_find_table_from_rsdp(rsdp, "APIC");
}
```

- [ ] **Step 2: Refactor `smp_read_madt_processors()` into a MADT-parameterized helper**

Replace the body of `smp_read_madt_processors()` (lines 499-540) with a thin wrapper, and add `smp_read_madt_processors_from_madt()` holding the original logic:

```c
// Take the list of processors from a located MADT.
static void smp_read_madt_processors_from_madt(unsigned char *madt)
{
    unsigned char ids[MAX_NR_CPUS];
    unsigned long length, pos;
    unsigned int count = 0, i;
    int bsp_listed = 0;

    if (madt == NULL)
        return;
    length = *(unsigned long *) (madt + 4);
    for (pos = 44; pos + 2 <= length; pos += madt[pos + 1]) {
        if (madt[pos + 1] < 2)
            break;    // malformed entry
        if (madt[pos] == 0 && madt[pos + 1] >= 8) {  // processor local APIC
            unsigned char apicid = madt[pos + 3];
            unsigned long flags = *(unsigned long *) (madt + pos + 4);
            if (!(flags & 1))
                continue;    // not enabled
            if (count == MAX_NR_CPUS || apicid >= MAX_NR_CPUS) {
                smp_debug_printf(SMP_DEBUG_STATE, "ACPI: processor ID:%d unused.\n", apicid);
                continue;
            }
            if (apicid == BSP_id)
                bsp_listed = 1;
            ids[count++] = apicid;
        }
    }
    smp_debug_printf(SMP_DEBUG_ALL, "ACPI MADT lists %d processors.\n", count);
    if (count <= num_processors_present || !bsp_listed)
        return;
    for (i = 0; i < count; i++) {
        present_cpu_ID[i] = ids[i];
        if (ids[i] != BSP_id)
            lapic_version[ids[i]] = lapic_version[BSP_id];
        smp_debug_printf(SMP_DEBUG_ALL, "Processor #%d(ID:%d)%s from ACPI MADT\n",
                         i + 1, ids[i],
                         ids[i] == BSP_id ? " Bootup CPU" : "");
    }
    num_processors_present = count;
}

// Legacy entry point: locate the MADT via the EBDA/RSD PTR memory scan.
static void smp_read_madt_processors(void)
{
    smp_read_madt_processors_from_madt(acpi_find_madt());
}
```

- [ ] **Step 3: Rework `smp_detect()` to accept the RSDP**

Replace `int smp_detect(void)` (lines 543-566) with:

```c
// Scan for Intel's MP floating pointer stucture.
// rsdp_addr: RSDP physical address from GRUB's ACPI_OLD Multiboot2 tag,
//            or 0 to skip the ACPI path and use the legacy BIOS scan only.
// returns 1 if MP else 0.
int smp_detect(unsigned long rsdp_addr)
{
    unsigned short memsize = 0;

    // 1) ACPI path: GRUB handed us an RSDP via the Multiboot2 ACPI_OLD tag.
    //    This is the reliable path under UEFI, where legacy BIOS memory
    //    regions do not hold an MP table or an RSDP.
    if (rsdp_addr != 0) {
        unsigned char *rsdp = (unsigned char *) rsdp_addr;
        unsigned char *madt = acpi_find_madt_from_rsdp(rsdp);
        if (madt != NULL) {
            smp_read_madt_processors_from_madt(madt);
            apic_found = 1;
            smp_debug_printf(SMP_DEBUG_STATE,
                             "SMP detected via ACPI RSDP at 0x%lx\n", rsdp_addr);
            return 1;
        }
        smp_debug_printf(SMP_DEBUG_STATE,
                         "ACPI RSDP at 0x%lx invalid or no MADT; "
                         "falling back to legacy scan.\n", rsdp_addr);
    }

    // 2) Legacy BIOS scan (existing behavior).
    //    1) Scan the first 1K of EBDA
    //    2) Scan the top 1K of base RAM (639K-640K or 511K-512K)
    //    3) Scan the BIOS ROM (0x0f0000-0x0fffff)
    memsize = (*(unsigned short *) (0x413));
    smp_debug_printf(SMP_DEBUG_ALL, "\nSystem base Memory: %d KBytes\n", memsize);

    if (smp_search_config((*(unsigned short *) (0x40E)), 1024) ||
        smp_search_config(memsize * 1024, 1024) ||
        smp_search_config(0x0F0000, 64 * 1024)) {    // scan BIOS ROM
        smp_read_madt_processors();
        apic_found = 1;
        return 1;
    } else {
        smp_debug_printf(SMP_DEBUG_STATE,
                         "MP Floating Pointer Structure not found!\n"
                         "  -->This must be a single processor machine!\n");
        num_processors_online = 1;
        return 0;
    }
}
```

- [ ] **Step 4: Build to confirm it compiles**

```bash
make
```
Expected: build succeeds, `jxcore` produced. No warnings about `smp_detect` signature mismatch (Task 5 updates the call site next).

- [ ] **Step 5: Commit**

```bash
git add src/arch/smp_detect.c
git commit -m "feat: ACPI RSDP/MADT-based SMP detection path in smp_detect()"
```

---

### Task 5: Update `zero.c` call site to pass the RSDP

**Files:**
- Modify: `src/Interface/zero.c:274`

**Interfaces:**
- Consumes: `multiboot_get_rsdp()` (Task 2), `smp_detect(unsigned long)` (Task 3).
- Produces: none — wiring only.

- [ ] **Step 1: Update the call**

```c
#ifdef APIC
#ifdef SMP
-	if (smp_detect()) {
+	if (smp_detect(multiboot_get_rsdp())) {
		smp_init();
	} else {
		/* no MP table: run as single CPU, but still init local APIC */
		detect_lAPIC();
		if (apic_found) {
			printf("APIC found!");
			install_apicIRQs();
			enable_local_APIC();
			calibrate_APIC_clock();
		}
	}
#else
	detect_lAPIC();		/* is a local APIC present? */
	if (apic_found) {
		printf("APIC found!");
		install_apicIRQs();
		enable_local_APIC();
		calibrate_APIC_clock();	/* APICs and IRQs must already be setup */
	}
#endif
#endif
```

- [ ] **Step 2: Build to confirm it compiles and links**

```bash
make
```
Expected: build succeeds, `jxcore` produced, no undefined-reference errors.

- [ ] **Step 3: Commit**

```bash
git add src/Interface/zero.c
git commit -m "feat: pass GRUB ACPI RSDP to smp_detect() in zero.c"
```

---

### Task 6: Build verification and QEMU testing (BIOS regression + UEFI SMP)

**Files:**
- Test: `run.sh` (QEMU invocation), no source changes.

**Interfaces:**
- Consumes: the completed kernel from Tasks 1-5.
- Produces: verified behavior under BIOS and UEFI.

- [ ] **Step 1: Build the kernel**

```bash
make
```
Expected: `jxcore` produced with no errors.

- [ ] **Step 2: Build the ISO and run under QEMU BIOS (single CPU, regression)**

```bash
bash run.sh
```
`run.sh` uses `-smp 1`. Expected: kernel boots, prints either "SMP detected via ACPI RSDP..." (if GRUB supplies an ACPI tag under BIOS too) or falls through to the legacy MP-table path; single-CPU path still works. No panic/assertion loop.

- [ ] **Step 3: Build the ISO and run under QEMU UEFI (OVMF) with 2 vCPUs**

```bash
qemu-system-x86_64 -m 1024 -smp 2 -bios /usr/share/OVMF/OVMF.fd -cdrom ../MyOS.iso -boot d -serial stdio
```
(OVMF path may differ by system; adjust `-bios` to the local OVMF.fd location.)
Expected: kernel boots under UEFI, prints "SMP detected via ACPI RSDP at 0x...", enumerates `num_processors_present > 1` with correct local APIC IDs, and does not fall back to single-CPU.

- [ ] **Step 4: Commit the ISO-free verification note (no binary artifacts)**

```bash
git commit --allow-empty -m "test: verified SMP detection under QEMU BIOS (-smp 1) and UEFI/OVMF (-smp 2)"
```
No ISO or disk images are committed (they are build artifacts).

---

## Self-review against the spec

**Spec coverage:** Every spec section maps to a task:
- GRUB Multiboot2 ACPI tag → Tasks 1-2 (`MULTIBOOT_TAG_TYPE_ACPI_OLD`, `multiboot_get_rsdp()`).
- `smp_detect(unsigned long rsdp_addr)` threading → Tasks 3-4.
- RSDP checksum validation, XSDT/RSDT walk, MADT ("APIC") discovery → Task 4 (`acpi_rsdp_valid`, `acpi_find_table_from_rsdp`, `acpi_find_madt_from_rsdp`).
- Reuse `smp_read_madt_processors()` → Task 4 (`smp_read_madt_processors_from_madt` + legacy wrapper).
- `zero.c` call site → Task 5.
- Error handling (RSDP invalid → legacy fallback; MADT missing → proceed/single CPU; malformed entries skipped) → Task 4, all branches explicit.
- Testing (QEMU UEFI 2+ vCPUs; QEMU BIOS regression) → Task 6.

**Placeholder scan:** No TBD/TODO/incomplete sections. All code blocks contain complete code; all commands are exact with expected output; no "similar to Task N" references.

**Type consistency:** `smp_detect(unsigned long rsdp_addr)` used consistently in Tasks 3, 4, 5. `multiboot_get_rsdp()` returns `unsigned long`, matches `rsdp_addr` parameter. `u8_t`/`u4_t` types match existing `multiboot.h` usage. `MAX_NR_CPUS`, `MAX_IO_APICS`, `MAX_IRQ_SOURCES`, `apic_found` are pre-existing, unchanged.

**Scope check:** Single subsystem (SMP detection) only. No AP startup, no UEFI runtime services, no MP-table-under-UEFI parsing (out of scope per spec). Ready to proceed.
