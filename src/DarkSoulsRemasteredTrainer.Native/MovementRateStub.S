.intel_syntax noprefix
.text
.globl DsrMovementRateStart
.globl DsrMovementRateAddresses
.globl DsrMovementRateEnd

DsrMovementRateStart:
    # The call and its jump over the pointer preserve the game's rate comparison flags.
    jp .Lrate_selected
    jne .Lrate_selected
    movss xmm0, dword ptr [rcx + 0x78]
.Lrate_selected:
    mov r11, qword ptr [rip + DsrMovementRateAddresses]
    cmp rcx, qword ptr [r11]
    jne .Lfinish

    # Accelerate repeating ladder actions while preserving the game's mount and dismount timing.
    mov rax, qword ptr [rip + DsrMovementRateAddresses + 8]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lclips
    mov rax, qword ptr [rax + 0x68]
    test rax, rax
    jz .Lclips
    mov r10, qword ptr [rax + 0x68]
    test r10, r10
    jz .Lclips
    cmp qword ptr [r10 + 0x10], rax
    jne .Lclips
    cmp qword ptr [r10 + 0x18], rcx
    jne .Lclips
    mov r11, qword ptr [rax + 0x1c8]
    mov rax, qword ptr [r10 + 0x48]
    test rax, rax
    jz .Lclips
    cmp qword ptr [rax + 0x10], r10
    jne .Lclips
    movzx eax, byte ptr [rax + 0x1e0]
    cmp eax, 0xff
    je .Lclips
    sub eax, 2
    cmp eax, 3
    ja .Lnative_rate

    # Keep the final rung at the native rate before the stock dismount test.
    test r11, r11
    jz .Lnative_rate
    mov r10d, dword ptr [r11 + 4]
    mov r11d, dword ptr [r11 + 8]
    cmp r11d, 0x4000
    ja .Lnative_rate
    cmp r10d, r11d
    ja .Lnative_rate
    # The caller has already saved R8 and R9 in R14 and R12.
    mov r8d, r10d
    cmp eax, 1
    ja .Lcheck_descent
    sub r11d, r10d
    cmp r11d, 1
    jbe .Lnative_rate
    jmp .Lfind_climb_clip
.Lcheck_descent:
    cmp r10d, 1
    jbe .Lnative_rate

.Lfind_climb_clip:
    # The game uses -1.0 as the sentinel for no queued time adjustment.
    cmp dword ptr [rcx + 0x70], 0xbf800000
    jne .Lnative_rate
    lea r11, [rip + .Lrepeat_clip_ids]
    mov r9d, dword ptr [r11 + rax * 8 + 4]
    mov eax, dword ptr [r11 + rax * 8]
    mov r10d, dword ptr [rcx]
    lea r11d, [r10d - 1]
    cmp r11d, 15
    ja .Lnative_rate
    mov r11, qword ptr [rcx + 8]
    test r11, r11
    jz .Lnative_rate
.Lclimb_layer:
    mov edx, dword ptr [r11 + 0x4c]
    dec edx
    cmp edx, 1
    ja .Lnext_climb_layer
    cmp qword ptr [r11 + 0x18], rcx
    jne .Lnext_climb_layer
    mov rdx, qword ptr [r11 + 0x20]
    test rdx, rdx
    jz .Lnext_climb_layer
    cmp qword ptr [rdx + 8], 0
    je .Lnext_climb_layer
    mov edx, dword ptr [rdx]
    cmp edx, eax
    je .Lordinary_climb
    cmp edx, r9d
    jne .Lnext_climb_layer
    test r9d, r9d
    jnz .Lslide
.Lnext_climb_layer:
    add r11, 0x78
    dec r10d
    jnz .Lclimb_layer
    jmp .Lnative_rate

.Lordinary_climb:
    cmp dword ptr [r11 + 0x4c], 1
    jne .Lnext_climb_layer
    xor r8d, r8d
    cmp eax, 7012
    setbe r8b
    movss xmm2, dword ptr [rip + .Lsource_frame_time]
    movss xmm1, dword ptr [rip + .Lordinary_descent_start_time]
    test r8d, r8d
    jz .Lclip_time
    movss xmm1, dword ptr [rip + .Lengine_frame_time]
    jmp .Lclip_time

.Lslide:
    # Give the final two rungs and the landing action their full native timing.
    cmp r8d, 2
    jbe .Lnative_rate
    # The two slide repeats have identical linear motion. Keep the stock blend
    # while any other action, including slide entry or release, is still active.
    mov r9, r11
    mov r10d, dword ptr [rcx]
    mov r11, qword ptr [rcx + 8]
.Lslide_blend:
    cmp dword ptr [r11 + 0x4c], 0
    je .Lnext_slide_blend
    cmp qword ptr [r11 + 0x18], rcx
    jne .Lnative_rate
    mov rdx, qword ptr [r11 + 0x20]
    test rdx, rdx
    jz .Lnative_rate
    cmp dword ptr [rdx], 7001
    je .Lnext_slide_blend
    cmp dword ptr [rdx], 7005
    jne .Lnative_rate
.Lnext_slide_blend:
    add r11, 0x78
    dec r10d
    jnz .Lslide_blend
    mov r11, r9
    xor r8d, r8d
    movss xmm1, dword ptr [rip + .Lengine_frame_time]
    movaps xmm2, xmm1

.Lclip_time:
    # Use the same local time, crop offsets and playback scale as the native root-motion sampler.
    mov r11, qword ptr [r11 + 8]
    test r11, r11
    jz .Lnative_rate
    movss xmm3, dword ptr [r11 + 0x10]
    subss xmm3, dword ptr [r11 + 0x9c]
    ucomiss xmm3, xmm1
    jb .Lnative_rate
    movss xmm1, dword ptr [rip + .Lno_lead_limit]
    test r8d, r8d
    jz .Lread_clip_end
    # Little vertical motion occurs before this point. Accelerate through the
    # lead-in, but do not push that update into the steep part of the animation.
    ucomiss xmm3, dword ptr [rip + .Lascent_lead_time]
    jae .Lascent_ramp
    movss xmm1, dword ptr [rip + .Lascent_lead_time]
    subss xmm1, xmm3
    xor r8d, r8d
    jmp .Lread_clip_end
.Lascent_ramp:
    # Build upward motion before allowing a large step. The controller dampens
    # a sudden climb impulse when its preceding world position barely moved.
    ucomiss xmm3, dword ptr [rip + .Lascent_ramp_time]
    setb r8b
.Lread_clip_end:
    mov rdx, qword ptr [r11 + 0x38]
    and rdx, -2
    jz .Lnative_rate
    mov rdx, qword ptr [rdx + 0x18]
    test rdx, rdx
    jz .Lnative_rate
    movss xmm3, dword ptr [rdx + 0x14]
    subss xmm3, dword ptr [r11 + 0xa0]
    subss xmm3, dword ptr [r11 + 0x10]
    subss xmm3, xmm2
    minss xmm1, xmm3
    movaps xmm3, xmm1
    xorps xmm4, xmm4
    ucomiss xmm6, xmm4
    jbe .Lnative_rate
    movss xmm5, dword ptr [r11 + 0x5c]
    ucomiss xmm5, xmm4
    jbe .Lnative_rate
    mulss xmm5, xmm6
    jmp .Lladder_rate

.Lclips:
    # Some attached actions clear the phase before the next animation takes over.
    mov r10d, dword ptr [rcx]
    lea eax, [r10d - 1]
    cmp eax, 15
    ja .Lfinish
    mov rax, qword ptr [rcx + 8]
    test rax, rax
    jz .Lfinish
.Llayer:
    mov r11d, dword ptr [rax + 0x4c]
    dec r11d
    cmp r11d, 2
    ja .Lnext
    cmp qword ptr [rax + 0x18], rcx
    jne .Lnext
    mov r11, qword ptr [rax + 0x20]
    test r11, r11
    jz .Lnext
    cmp qword ptr [r11 + 8], 0
    je .Lnext
    mov r11d, dword ptr [r11]
    # The retail Homeward Bone use action plays clip 7570.
    cmp r11d, 7570
    je .Lnative_rate
    sub r11d, 7000
    cmp r11d, 48
    ja .Lnext
    bt qword ptr [rip + .Lladder_clips], r11
    jc .Lnative_rate
.Lnext:
    add rax, 0x78
    dec r10d
    jnz .Llayer
    jmp .Lfinish

.Lladder_rate:
    # Shorten the final accelerated step to the transition window, regardless of the chosen rate.
    mov r11, qword ptr [rip + DsrMovementRateAddresses]
    movss xmm4, dword ptr [r11 + 8]
    cmp dword ptr [r11 + 8], 0x3f800000
    jne .Lcap_rate
    movss xmm4, dword ptr [rcx + 0x78]
.Lcap_rate:
    xorps xmm2, xmm2
    ucomiss xmm5, xmm2
    jbe .Lnative_rate
    divss xmm3, xmm5
    ucomiss xmm3, xmm4
    jbe .Lnative_rate
    test r8d, r8d
    jz .Lapply_step
    movss xmm1, dword ptr [rip + .Lsource_frame_time]
    divss xmm1, xmm5
    maxss xmm1, xmm4
    addss xmm4, xmm4
    minss xmm1, xmm4
    minss xmm0, xmm1
.Lapply_step:
    minss xmm0, xmm3
    jmp .Lfinish

.Lnative_rate:
    mov r11, qword ptr [rip + DsrMovementRateAddresses]
    cmp dword ptr [r11 + 8], 0x3f800000
    je .Lnative_fallback
    movss xmm0, dword ptr [r11 + 8]
    jmp .Lfinish
.Lnative_fallback:
    movss xmm0, dword ptr [rcx + 0x78]
.Lfinish:
    mulss xmm6, xmm0
    xor r15b, r15b
    ret

.p2align 3
.Lladder_clips:
    # 7000–7005 slide, 7010–7014 ascent, 7020–7024 descent, and attached actions for both hand positions.
    .quad 0x3f | (0x1f << 10) | (0x1f << 20) | (0x1eb << 30) | (0x1eb << 40)
.Lrepeat_clip_ids:
    .long 7012, 0
    .long 7011, 0
    .long 7022, 7001
    .long 7021, 7005
.Lordinary_descent_start_time:
    .float 0.05
.Lascent_lead_time:
    .float 0.116666667
.Lascent_ramp_time:
    .float 0.183333333
.Lengine_frame_time:
    .float 0.016666667
.Lsource_frame_time:
    .float 0.033333333
.Lno_lead_limit:
    .long 0x7f800000
.p2align 3
DsrMovementRateAddresses:
    .quad 0, 0
DsrMovementRateEnd:
