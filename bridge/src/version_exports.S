    .text
    .macro version_forward index
    .globl ep_version_\index
    .seh_proc ep_version_\index
ep_version_\index:
    subq $72, %rsp
    .seh_stackalloc 72
    .seh_endprologue
    movq ep_version_targets+(8 * \index)(%rip), %rax
    testq %rax, %rax
    jnz 1f
    # Preserve integer register arguments; stack arguments stay in the caller's frame.
    movq %rcx, 32(%rsp)
    movq %rdx, 40(%rsp)
    movq %r8, 48(%rsp)
    movq %r9, 56(%rsp)
    movl $\index, %ecx
    call ep_resolve_version_export
    movq 32(%rsp), %rcx
    movq 40(%rsp), %rdx
    movq 48(%rsp), %r8
    movq 56(%rsp), %r9
    testq %rax, %rax
    jz 2f
1:
    addq $72, %rsp
    jmp *%rax
2:
    addq $72, %rsp
    ret
    .seh_endproc
    .endm

    .irp index,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
    version_forward \index
    .endr
