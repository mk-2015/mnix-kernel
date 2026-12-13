#include <string.h>
#include <acpi.h>
#include <acpi/main.h>
#include <printk.h>

struct acpi_table_cache g_acpi_tables = {0};

static void acpi_cache_typed_table(ACPI_TABLE_HEADER *hdr)
{
    if (!hdr) {
        return;
    }

    if (memcmp(hdr->Signature, ACPI_SIG_HPET, 4) == 0 && !g_acpi_tables.hpet) {
        if (hdr->Length >= sizeof(ACPI_TABLE_HPET)) {
            g_acpi_tables.hpet = (ACPI_TABLE_HPET *)hdr;
        }
    } else if (memcmp(hdr->Signature, ACPI_SIG_FADT, 4) == 0 && !g_acpi_tables.fadt) {
        if (hdr->Length >= sizeof(ACPI_TABLE_FADT)) {
            g_acpi_tables.fadt = (ACPI_TABLE_FADT *)hdr;
        }
    } else if (memcmp(hdr->Signature, ACPI_SIG_MADT, 4) == 0 && !g_acpi_tables.madt) {
        if (hdr->Length >= sizeof(ACPI_TABLE_MADT)) {
            g_acpi_tables.madt = (ACPI_TABLE_MADT *)hdr;
        }
    } else if (memcmp(hdr->Signature, ACPI_SIG_MCFG, 4) == 0 && !g_acpi_tables.mcfg) {
        if (hdr->Length >= sizeof(ACPI_TABLE_MCFG)) {
            g_acpi_tables.mcfg = (ACPI_TABLE_MCFG *)hdr;
        }
    }
}

int acpi_gather_tables(void)
{
    ACPI_STATUS status;

    memset(&g_acpi_tables, 0, sizeof(g_acpi_tables));

    kprintf(INFO, "Initializing ACPICA Subsystem...\n");
    status = AcpiInitializeSubsystem();
    if (ACPI_FAILURE(status)) {
        kprintf(ERROR, "acpi: AcpiInitializeSubsystem failed: 0x%x\n", (unsigned)status);
        return -1;
    }

    kprintf(INFO, "Initializing ACPICA Tables...\n");
    status = AcpiInitializeTables(NULL, 0, TRUE);
    if (ACPI_FAILURE(status)) {
        kprintf(ERROR, "acpi: AcpiInitializeTables failed: 0x%x\n", (unsigned)status);
        return -1;
    }

    for (uint32_t idx = 0; idx < ACPI_MAX_STATIC_TABLES; idx++) {
        ACPI_TABLE_HEADER *hdr = NULL;
        status = AcpiGetTableByIndex(idx, &hdr);
        if (ACPI_FAILURE(status)) {
            break;
        }
        if (!hdr) {
            continue;
        }

        struct acpi_table_entry *ent = &g_acpi_tables.entries[g_acpi_tables.count];
        memcpy(ent->signature, hdr->Signature, 4);
        ent->length = hdr->Length;
        ent->revision = hdr->Revision;
        ent->header = hdr;
        ent->present = true;
        g_acpi_tables.count++;

        acpi_cache_typed_table(hdr);
    }

    return 0;
}

ACPI_TABLE_HEADER *acpi_find_table(const char sig[4], uint32_t instance)
{
    if (!sig) {
        return NULL;
    }

    uint32_t seen = 0;
    for (size_t i = 0; i < g_acpi_tables.count; i++) {
        struct acpi_table_entry *ent = &g_acpi_tables.entries[i];
        if (ent->present && memcmp(ent->signature, sig, 4) == 0) {
            if (seen == instance) {
                return ent->header;
            }
            seen++;
        }
    }
    return NULL;
}