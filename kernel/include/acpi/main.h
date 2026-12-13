#pragma once

#include <util.h>
#include <common.h>
#include <acpi.h>

#define ACPI_MAX_STATIC_TABLES 64

struct acpi_table_entry {
    char               signature[4];
    uint32_t           length;
    uint8_t            revision;
    uint64_t           phys_addr;   /* If available from header/ACPI or 0 */
    ACPI_TABLE_HEADER *header;
    bool               present;
};

struct acpi_table_cache {
    struct acpi_table_entry entries[ACPI_MAX_STATIC_TABLES];
    size_t                  count;
    ACPI_TABLE_HPET        *hpet;
    ACPI_TABLE_FADT        *fadt;
    ACPI_TABLE_MADT        *madt;
    ACPI_TABLE_MCFG        *mcfg;
};

extern struct acpi_table_cache g_acpi_tables;

int                acpi_gather_tables(void);
ACPI_TABLE_HEADER *acpi_find_table(const char sig[4], uint32_t instance);