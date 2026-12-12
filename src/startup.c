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
/* SVC, PendSV and SysTick are not used: the bootloader may have left SysTick running */
static void Ignore_Handler(void) {}
/* an interrupt nobody asked for (left on by the bootloader): switch it off and go on */
static void Stray_IRQHandler(void) {
  uint32_t ipsr;
  __asm volatile ("mrs %0, ipsr" : "=r"(ipsr));
  uint32_t n = (ipsr & 0x1FF) - 16;
  if (n < 96) {
    ((volatile uint32_t *)0xE000E180u)[n >> 5] = 1u << (n & 31);   /* ICER */
    ((volatile uint32_t *)0xE000E280u)[n >> 5] = 1u << (n & 31);   /* ICPR */
  }
}
void OTG_FS_IRQHandler(void) __attribute__((weak, alias("Stray_IRQHandler")));
__attribute__((section(".isr_vector"), used))
const void *const vectors[16 + 81] = {
  &_estack, (void *)Reset_Handler,
  [2 ... 10] = (void *)Default_Handler,                 /* NMI and the faults */
  [11 ... 15] = (void *)Ignore_Handler,                 /* SVC, debug, PendSV, SysTick */
  [16 ... 82] = (void *)Stray_IRQHandler,
  [16 + 67] = (void *)OTG_FS_IRQHandler,
  [84 ... 96] = (void *)Stray_IRQHandler,
};
