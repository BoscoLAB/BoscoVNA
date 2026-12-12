/* BoscoVNA start-up for the STM32F205 (behind the U-disk bootloader at 0x08000000). GPL v3 or later. */
#include <stdint.h>
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);
__attribute__((used)) void start_c(void) {
  uint32_t *s = &_sidata, *d = &_sdata;
  while (d < &_edata) *d++ = *s++;
  for (d = &_sbss; d < &_ebss;) *d++ = 0;
  main();
  for (;;) {}
}
/* the bootloader may leave its own stack and interrupts: start clean */
__attribute__((naked)) void Reset_Handler(void) {
  __asm volatile ("cpsid i\n movs r0, #0\n msr control, r0\n isb\n ldr r0, =_estack\n msr msp, r0\n b start_c");
}
__attribute__((naked)) void Default_Handler(void) {
  __asm volatile ("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n ldr r1, =_estack\n sub r1, r1, #0x400\n msr msp, r1\n b fault_show");
}
void OTG_FS_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
__attribute__((section(".isr_vector"), used))
const void *const vectors[16 + 81] = {
  &_estack, (void *)Reset_Handler,
  [2 ... 82] = (void *)Default_Handler,
  [16 + 67] = (void *)OTG_FS_IRQHandler,
  [84 ... 96] = (void *)Default_Handler,
};
