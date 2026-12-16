/* Seed ROM for fuzz_rom_amd64 (mayhem/fuzz_rom_amd64/testsuite/longmode.bin): a 64 KiB BIOS
 * image that leaves real mode, enters long mode (PAE paging, EFER.LME, a 64-bit code
 * segment), runs 64-bit integer/stack/string/SSE code there, then far-returns to a 32-bit
 * compatibility-mode segment, so the fuzzer starts from inputs that reach amd64.c itself
 * (and amd64_comp32.inc), not only the legacy i386 core the reset vector runs on.
 * It prints "R", "L", "C" on port 0x402 as it reaches each mode ("X" from its fault handler).
 * Rebuild:
 *   as --64 -o /tmp/lm.o mayhem/longmode_seed.S
 *   ld -m elf_x86_64 -Ttext=0 --oformat binary -o mayhem/fuzz_rom_amd64/testsuite/longmode.bin /tmp/lm.o
 * The ROM is loaded at linear 0xf0000, so linear addresses are written 0xf0000 + label. */
	.text
	.code16
start:
	cli
	xorw %ax, %ax
	movw %ax, %ds
	movw %ax, %es
	movw %ax, %ss
	movw $0x7000, %sp
	movw $0x402, %dx
	movb $'R', %al
	outb %al, %dx
	/* identity-map the first 2 MiB: PML4 @0x1000, PDPT @0x2000, PD @0x3000 (2 MiB page) */
	movw $0x1000, %di
	movw $0x1800, %cx
	xorl %eax, %eax
	rep stosw
	movl $0x2003, 0x1000
	movl $0x3003, 0x2000
	movl $0x0083, 0x3000
	lgdtl %cs:gdtr
	movl %cr4, %eax
	orl $0x620, %eax          /* PAE, OSFXSR, OSXMMEXCPT */
	movl %eax, %cr4
	movl $0x1000, %eax
	movl %eax, %cr3
	movl $0xc0000080, %ecx    /* EFER.LME */
	rdmsr
	orl $0x100, %eax
	wrmsr
	movl %cr0, %eax
	andl $0xfffffffb, %eax    /* clear EM so SSE runs */
	orl $0x80000003, %eax     /* PG, MP, PE */
	movl %eax, %cr0
	ljmpl $0x08, $(0xf0000 + lm64)

	.code64
lm64:
	movw $0x10, %ax
	movw %ax, %ds
	movw %ax, %es
	movw %ax, %ss
	movq $0x7000, %rsp
	movw $0x402, %dx
	movb $'L', %al
	outb %al, %dx
	/* a 64-bit IDT @0x5000: 32 interrupt gates to `fault`, so a guest fault does not abort */
	movl $(0xf0000 + fault), %eax
	movq %rax, %rbx
	andl $0xffff, %ebx
	orq $0x00080000, %rbx
	movabsq $0x00008e0000000000, %rdx
	orq %rdx, %rbx
	movq %rax, %rdx
	shrq $16, %rdx
	shlq $48, %rdx
	orq %rdx, %rbx
	movq $0x5000, %rdi
	movq $32, %rcx
2:	movq %rbx, (%rdi)
	movq $0, 8(%rdi)
	addq $16, %rdi
	loop 2b
	lidt idtr(%rip)
	movabsq $0x0123456789abcdef, %rax
	movq $0x10, %rcx
1:	rolq $7, %rax
	imulq %rcx, %rax
	pushq %rax
	addq (%rsp), %rax
	popq %rbx
	xorq %rbx, %rax
	loop 1b
	movq %rax, %r8
	movq %r8, %xmm0
	paddq %xmm0, %xmm0
	movq %xmm0, %r9
	movq $0x4000, %rdi
	movq $8, %rcx
	rep stosq
	cpuid
	pushq $0x18                /* far return to CS 0x18: compatibility mode */
	movl $(0xf0000 + comp32), %eax
	pushq %rax
	lretq

fault:
	movw $0x402, %dx
	movb $'X', %al
	outb %al, %dx
3:	hlt
	jmp 3b

	.code32
comp32:
	movw $0x10, %ax
	movw %ax, %ds
	movw $0x402, %dx
	movb $'C', %al
	outb %al, %dx
	movl $0x55aa, %eax
	shll $3, %eax
	pushl %eax
	popl %ebx
	hlt
	jmp comp32

	.p2align 3
gdt:
	.quad 0
	.quad 0x00209a0000000000   /* 0x08: 64-bit code */
	.quad 0x00cf92000000ffff   /* 0x10: flat data */
	.quad 0x00cf9a000000ffff   /* 0x18: 32-bit code (compatibility mode) */
gdt_end:
gdtr:
	.word gdt_end - gdt - 1
	.long 0xf0000 + gdt
idtr:
	.word 32 * 16 - 1
	.quad 0x5000

	.code16
	.org 0xfff0
	ljmpw $0xf000, $start
	.org 0x10000
