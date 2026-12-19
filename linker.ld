ENTRY(_start)

SECTIONS
{
	. = 2M;

	.text :
	{
		__text_start = .;
		KEEP(*(.multiboot_header))
		*(.text)
		*(.text.*)
		__text_end = .;
	}

	.rodata : 
    {
        /* 3. Alle read-only data (inclusief strings uit .rodata.str1.1) sluiten hier naadloos op aan */
        *(.rodata)
        *(.rodata.*) 
    }

	.data : {
        *(.data)
    }
    edata = .; /* Markeert het einde van de data / begin van bss */

    .bss : {
        *(.bss)
        /*(COMMON)*/
    }
    end = .;   /* Markeert het einde van de BSS / begin van de heap */
}
