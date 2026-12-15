ENTRY(_start)

SECTIONS
{
    . = 0xffffffff80000000;
    __kernel_start = .;

    .text ALIGN(CONSTANT(COMMONPAGESIZE)) :
    {
        *(.text.boot)
        *(.text .text.*)
    }

    .rodata ALIGN(CONSTANT(COMMONPAGESIZE)) :
    {
        *(.rodata .rodata.*)
    }

    .serial_probes ALIGN(8) :
    {
        __serial_probe_start = .;
        KEEP(*(.serial_probes))
        . = ALIGN(8);
        __serial_probe_end = .;
    }

    .vfs_fs_init : ALIGN(8) {
        __start_vfs_fs_init = .;
        KEEP(*(.vfs_fs_init))
        __stop_vfs_fs_init = .;
    }

    .ex_table : ALIGN(8) {
        __start_ex_table = .;
        *(.ex_table)
        __stop_ex_table = .;
    }

    .data ALIGN(CONSTANT(COMMONPAGESIZE)) :
    {
        *(.data .data.*)
    }

    .limine_requests ALIGN(8) :
    {
        KEEP(*(.limine_requests))
    }

    .driver_subsystems ALIGN(48) :
    {
        __driver_subsystems_start = .;
        KEEP(*(.driver_subsystems))
        __driver_subsystems_end = .;
    }

    .bss ALIGN(CONSTANT(COMMONPAGESIZE)) :
    {
        __bss_start = .;
        *(COMMON)
        *(.bss .bss.*)
        __bss_end = .;
    }

    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.eh_frame)
        *(.note.GNU-stack)
        *(.note.gnu.property)
    }
}