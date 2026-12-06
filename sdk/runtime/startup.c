extern int E32Main(void);
extern int setup_heap(int, void *) __asm__("_ZN8UserHeap15SetupThreadHeapEiR24SStdEpocThreadCreateInfo");
extern void init_process(void) __asm__("_ZN4User11InitProcessEv");
extern void exception_globals(void *) __asm__("_ZN23TCppRTExceptionsGlobalsC1Ev");
extern void exit_thread(int) __asm__("_ZN4User4ExitEi");

__asm__(".text\n"
        ".align 2\n"
        ".global _E32Startup\n"
        "_E32Startup:\n"
        "tst pc, #0\n"
        "cmp r4, #4\n"
        "beq 1f\n"
        "mov r1, sp\n"
        "mov r0, r4\n"
        "b ac_thread_start\n"
        "1: mov r5, sp\n"
        "ldr r2, [r5, #16]\n"
        "tst r2, #32\n"
        "ldrne r3, [r5, #80]\n"
        "orrne r3, r3, #1\n"
        "strne r3, [r5, #80]\n"
        "bic sp, r5, #7\n"
        "mov r0, r5\n"
        "bl _ZN4User15HandleExceptionEPv\n"
        "add sp, r5, #16\n"
        "ldr r2, [sp], #4\n"
        "bic r2, r2, #32\n"
        ".long 0xe12ff002\n"
        ".long 0xe89dffff\n");

void ac_thread_start(unsigned reason, void **info)
{
    unsigned long long globals[24];
    int result = -6;
    if (reason <= 1) {
        result = setup_heap(reason, info);
        if (!result) {
            exception_globals(globals);
            if (reason == 0) {
                init_process();
                result = E32Main();
            } else {
                int (*entry)(void *) = (int (*)(void *))info[2];
                result = entry(info[3]);
            }
        }
    }
    exit_thread(result);
}
