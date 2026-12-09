	.file	"queue2.c"
	.text
	.p2align 4
	.globl	lq_init
	.type	lq_init, @function
lq_init:
.LFB0:
	.cfi_startproc
	endbr64
	movl	$0, 32(%rdi)
	movl	$0, 36(%rdi)
	ret
	.cfi_endproc
.LFE0:
	.size	lq_init, .-lq_init
	.p2align 4
	.globl	lq_size
	.type	lq_size, @function
lq_size:
.LFB1:
	.cfi_startproc
	endbr64
	movl	32(%rdi), %eax
	movl	36(%rdi), %edx
	subl	%edx, %eax
	ret
	.cfi_endproc
.LFE1:
	.size	lq_size, .-lq_size
	.p2align 4
	.globl	lq_push
	.type	lq_push, @function
lq_push:
.LFB2:
	.cfi_startproc
	endbr64
	movl	32(%rdi), %eax
	movl	36(%rdi), %edx
	movl	%eax, %ecx
	subl	%edx, %ecx
	xorl	%edx, %edx
	cmpl	$7, %ecx
	ja	.L4
	movl	%eax, %edx
	addl	$1, %eax
	andl	$7, %edx
	movl	%esi, (%rdi,%rdx,4)
	movl	$1, %edx
	movl	%eax, 32(%rdi)
.L4:
	movl	%edx, %eax
	ret
	.cfi_endproc
.LFE2:
	.size	lq_push, .-lq_push
	.p2align 4
	.globl	lq_pop
	.type	lq_pop, @function
lq_pop:
.LFB3:
	.cfi_startproc
	endbr64
	movl	36(%rdi), %eax
	movl	32(%rdi), %ecx
	xorl	%edx, %edx
	cmpl	%ecx, %eax
	je	.L7
	movl	%eax, %edx
	addl	$1, %eax
	andl	$7, %edx
	movl	(%rdi,%rdx,4), %edx
	movl	%edx, (%rsi)
	movl	$1, %edx
	movl	%eax, 36(%rdi)
.L7:
	movl	%edx, %eax
	ret
	.cfi_endproc
.LFE3:
	.size	lq_pop, .-lq_pop
	.ident	"GCC: (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0"
	.section	.note.GNU-stack,"",@progbits
	.section	.note.gnu.property,"a"
	.align 8
	.long	1f - 0f
	.long	4f - 1f
	.long	5
0:
	.string	"GNU"
1:
	.align 8
	.long	0xc0000002
	.long	3f - 2f
2:
	.long	0x3
3:
	.align 8
4:
