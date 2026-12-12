/* NanoVNA-F HW3.1 (STM32F205VE: 512 KB flash, 128 KB RAM).
 *   0x08000000   64 KB  the U-disk bootloader (never touched)
 *   0x08010000  192 KB  the application (this image), sectors 4 and 5
 *   0x08040000  128 KB  sector 6: scratch copy while settings are saved
 *   0x08060000  128 KB  sector 7: OpenVNA settings and calibrations (FLASH2_BASE in hw.h)
 */
MEMORY {
  FLASH (rx)  : ORIGIN = 0x08010000, LENGTH = 192K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
/* 16 bytes below the end: the bootloader only starts an image whose stack value passes
   (SP & 0x2FFE0000) == 0x20000000, and the very end of RAM (0x20020000) does not */
_estack = ORIGIN(RAM) + LENGTH(RAM) - 16;
SECTIONS {
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
  _sidata = LOADADDR(.data);
  .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  .bss  : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
}
ASSERT(_estack - _ebss >= 8K, "less than 8 KB left for the stack")
