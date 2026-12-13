/* Syscall stub from the GoldHEN Plugins SDK (GoldHEN/GoldHEN_Plugins_SDK) */
__asm__(".att_syntax prefix\n.globl orbis_syscall\norbis_syscall:\n"
"  movq $0, %rax\n  movq %rcx, %r10\n  syscall\n  jb 1f\n  retq\n"
"1:\n  movq $-1, %rax\n  retq\n");
