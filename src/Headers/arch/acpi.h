#ifndef ACPI_H
#define ACPI_H

/* Find a table by its 4 letter signature, or return NULL (smp_detect.c). */
unsigned char *acpi_find_table(const char *sig);

/* Read what acpi_power_off() needs from the ACPI tables. Call this once at
 * boot, while the tables of the firmware are still intact. */
void acpi_init(void);

/* Switch the computer off. If the firmware offers no way to do this, tell the
 * user that the computer can be switched off, and halt. Does not return. */
void acpi_power_off(void);

#endif
