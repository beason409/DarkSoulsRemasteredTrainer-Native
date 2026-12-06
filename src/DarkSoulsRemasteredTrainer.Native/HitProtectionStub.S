.intel_syntax noprefix
.text
.globl DsrHitProtectionStart
.globl DsrHitProtectionAddresses
.globl DsrHitProtectionEnd

DsrHitProtectionStart:
    # EAX is the source type, RSI the source object and RBX the hit record.
    # Only the original character, object and projectile branches represent attacks.
    cmp eax, 3
    ja .Lstock
    test eax, eax
    jz .Lstock
    mov r10, qword ptr [rbx + 0x138]
    test r10, r10
    jz .Lstock
    mov r11, qword ptr [rip + DsrHitProtectionAddresses]
    mov r11, qword ptr [r11]
    test r11, r11
    jz .Lstock
    cmp r10, qword ptr [r11 + 0x68]
    jne .Lstock
    cmp rsi, r10
    je .Lstock
    cmp eax, 3
    jne .Lreject
    # Projectile owners and character targets carry the same native handle type.
    mov r11d, dword ptr [rsi + 0x9c]
    cmp r11d, -1
    je .Lreject
    cmp r11d, dword ptr [r10 + 8]
    jne .Lreject

.Lstock:
    mov edx, eax
    test eax, eax
    jz .Lsource_unknown
    sub edx, 1
    jz .Lsource_character
    jmp qword ptr [rip + DsrHitProtectionAddresses + 24]
.Lsource_unknown:
    jmp qword ptr [rip + DsrHitProtectionAddresses + 8]
.Lsource_character:
    jmp qword ptr [rip + DsrHitProtectionAddresses + 16]
.Lreject:
    jmp qword ptr [rip + DsrHitProtectionAddresses + 32]

.p2align 3
DsrHitProtectionAddresses:
    .quad 0, 0, 0, 0, 0
DsrHitProtectionEnd:

.globl DsrLavaProtectionStart
.globl DsrLavaProtectionAddresses
.globl DsrLavaProtectionEnd

DsrLavaProtectionStart:
    # The tick loop has already loaded a non-null effect row into RAX.
    # RBX is its active node and RDI is the actor's special-effect container.
    test rax, rax
    jz .Llava_without_row
    cmp byte ptr [rax + 0x156], 0x8e
    jne .Lnext_lava_effect
    cmp dword ptr [rbx + 0x30], 4030
    je .Llava_owner
    cmp dword ptr [rbx + 0x30], 4031
    jne .Lstock_lava
.Llava_owner:
    mov r10, qword ptr [rip + DsrLavaProtectionAddresses]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lstock_lava
    mov r10, qword ptr [r10 + 0x68]
    test r10, r10
    jz .Lstock_lava
    cmp qword ptr [rdi + 0x18], r10
    je .Lnext_lava_effect
.Lstock_lava:
    jmp qword ptr [rip + DsrLavaProtectionAddresses + 8]
.Llava_without_row:
    jmp qword ptr [rip + DsrLavaProtectionAddresses + 16]
.Lnext_lava_effect:
    jmp qword ptr [rip + DsrLavaProtectionAddresses + 24]

.p2align 3
DsrLavaProtectionAddresses:
    .quad 0, 0, 0, 0
DsrLavaProtectionEnd:
