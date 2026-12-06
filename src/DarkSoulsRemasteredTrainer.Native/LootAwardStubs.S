.intel_syntax noprefix
.text

.equ ControlEnabled, 0
.equ ControlInFlight, 4
.equ ControlEntryCount, 8
.equ ControlRowCount, 12
.equ ControlEntries, 16
.equ ControlRows, 24
.equ SyntheticRowBase, 0x60000000
.equ RowStride, 0x98
.equ ResolverReturnSlot, 0x330
.equ SyntheticFlagMask, 0xfff80000
.equ SyntheticFlagBase, 0xe0800000
.equ OutputCount, 0x0c
.equ OutputBuckets, 0x10
.equ BucketStride, 0x50
.equ DispatchRequest, 0x20
.equ DispatchControl, 0x28
.equ DispatchOwnsCount, 0x30

.globl DsrLootStubStart
.globl DsrLootLookup
.globl DsrLootLookupFallback
.globl DsrLootLookupFallbackEnd
.globl DsrLootLookupFallbackUnwind
.globl DsrLootDispatch
.globl DsrLootDispatchEnd
.globl DsrLootRegister
.globl DsrLootUnregister
.globl DsrLootDispatchUnwind
.globl DsrLootStubParams
.globl DsrLootStubEnd

DsrLootStubStart:
DsrLootLookup:
    mov r11, qword ptr [rsp]
    cmp r11, qword ptr [rip + .LfirstAlternate]
    je .LfirstAlternateLookup
    cmp r11, qword ptr [rip + .LfirstDefault]
    je .LfirstDefaultLookup
    cmp r11, qword ptr [rip + .LnextAlternate]
    je .LnextLookup
    cmp r11, qword ptr [rip + .LnextDefault]
    je .LnextLookup
    jmp .LoriginalLookup

.LfirstAlternateLookup:
    lea r8, [rsp + 0x54]
    jmp .LfirstLookup
.LfirstDefaultLookup:
    lea r8, [rsp + 0x58]
.LfirstLookup:
    # The resolved frame belongs to this dispatch, including during install or disable.
    lea rax, [rip + .LafterNativeCall]
    cmp qword ptr [rsp + ResolverReturnSlot], rax
    jne .LoriginalLookup
    test edx, edx
    js .LoriginalLookup
    mov r11, qword ptr [rip + .Lcontrol]
    test r11, r11
    je .LoriginalLookup
    cmp dword ptr [r11 + ControlEnabled], 0
    je .LoriginalLookup
    mov r9, qword ptr [r11 + ControlEntries]
    test r9, r9
    je .LoriginalLookup
    mov r10d, dword ptr [r11 + ControlEntryCount]
    xor r11d, r11d

    # Search the sorted source IDs with an exclusive upper bound.
.Lsearch:
    cmp r11d, r10d
    jae .LoriginalLookup
    mov eax, r10d
    sub eax, r11d
    shr eax, 1
    add eax, r11d
    cmp edx, dword ptr [r9 + rax*8]
    jl .LsearchLower
    jg .LsearchHigher
    mov eax, dword ptr [r9 + rax*8 + 4]
    mov r11, qword ptr [rip + .Lcontrol]
    cmp eax, dword ptr [r11 + ControlRowCount]
    jae .LoriginalLookup
    cmp eax, 0x1ffffffe
    ja .LoriginalLookup
    mov r10, qword ptr [r11 + ControlRows]
    test r10, r10
    je .LoriginalLookup
    lea r9d, [rax + SyntheticRowBase]
    imul rax, rax, RowStride
    add r10, rax
    mov eax, dword ptr [r10]
    test eax, eax
    js .LoriginalLookup
    # The caller advances this cursor even when a candidate produces no item.
    mov dword ptr [r8], r9d
    jmp .LwriteRow

.LsearchLower:
    mov r10d, eax
    jmp .Lsearch
.LsearchHigher:
    lea r11d, [rax + 1]
    jmp .Lsearch

.LnextLookup:
    lea rax, [rip + .LafterNativeCall]
    cmp qword ptr [rsp + ResolverReturnSlot], rax
    jne .LoriginalLookup
    # An in-progress synthetic scan must reach its sentinel even during disable.
    cmp edx, SyntheticRowBase
    jl .LoriginalLookup
    mov eax, edx
    sub eax, SyntheticRowBase
    mov r11, qword ptr [rip + .Lcontrol]
    test r11, r11
    je .LnoRow
    cmp eax, dword ptr [r11 + ControlRowCount]
    jae .LnoRow
    mov r10, qword ptr [r11 + ControlRows]
    test r10, r10
    je .LnoRow
    imul rax, rax, RowStride
    add r10, rax
    mov eax, dword ptr [r10]
    test eax, eax
    js .LnoRow

.LwriteRow:
    mov dword ptr [rcx], eax
    lea rax, [r10 + 4]
    mov qword ptr [rcx + 8], rax
    ret

.LnoRow:
    mov dword ptr [rcx], -1
    xor eax, eax
    mov qword ptr [rcx + 8], rax
    ret

DsrLootLookupFallback:
.LoriginalLookup:
    # Displaced instructions at 0x52c980. The continuation owns this frame.
    mov qword ptr [rsp + 8], rbx
    mov qword ptr [rsp + 0x10], rsi
    push rdi
    sub rsp, 0x20
    lea r10, [rip + .Lcontrol]
    jmp qword ptr [r10 + 8]
DsrLootLookupFallbackEnd:

DsrLootDispatch:
    sub rsp, 0x38
    mov dword ptr [rsp + DispatchOwnsCount], 0
.LdispatchPrologueEnd:
    mov qword ptr [rsp + DispatchRequest], rcx
    mov r11, qword ptr [rip + .Lcontrol]
    mov qword ptr [rsp + DispatchControl], r11
    test r11, r11
    je .LselectResolver
    lock inc dword ptr [r11 + ControlInFlight]
    mov dword ptr [rsp + DispatchOwnsCount], 1

.LselectResolver:
    mov r10, qword ptr [rip + .LrouteFlag]
    cmp byte ptr [r10], 0
    je .LuseDefault
    test dl, dl
    je .LuseDefault
    mov rax, qword ptr [rip + .LalternateResolver]
    jmp .LcallResolver
.LuseDefault:
    mov rax, qword ptr [rip + .LdefaultResolver]
.LcallResolver:
    mov rdx, r8
    call rax

.LafterNativeCall:
    # Temporary bucket tags must not reach the game's same-flag drop chaining.
    # Preserve RAX, including while the feature is being disabled.
    mov r11, qword ptr [rsp + DispatchControl]
    test r11, r11
    je .LdispatchReturn
    mov r10, qword ptr [rsp + DispatchRequest]
    mov r8d, dword ptr [r10 + OutputCount]
    test r8d, r8d
    jle .LfinishDispatch
    mov rcx, qword ptr [r10 + OutputBuckets]
    test rcx, rcx
    je .LfinishDispatch

.LrestoreFlag:
    mov r9d, dword ptr [rcx]
    mov r10d, r9d
    and r10d, SyntheticFlagMask
    cmp r10d, SyntheticFlagBase
    jne .LnextFlag
    shr r9d, 16
    and r9d, 7
    lea r10d, [r9 - 1]
    cmp r10d, 4
    ja .LnextFlag
    neg r9d
    mov dword ptr [rcx], r9d
.LnextFlag:
    add rcx, BucketStride
    dec r8d
    jne .LrestoreFlag

.LfinishDispatch:
    lock dec dword ptr [r11 + ControlInFlight]
    mov dword ptr [rsp + DispatchOwnsCount], 0
.LdispatchReturn:
    add rsp, 0x38
    ret
DsrLootDispatchEnd:

DsrLootRegister:
    mov rax, qword ptr [rcx + 8]
    mov r8, qword ptr [rcx]
    add rcx, 24
    mov edx, 2
    jmp rax

DsrLootUnregister:
    mov rax, qword ptr [rcx + 16]
    add rcx, 24
    jmp rax

.LdispatchUnwindHandler:
    # RDX is the dispatch establisher frame, after its stack allocation.
    xor eax, eax
    xchg dword ptr [rdx + DispatchOwnsCount], eax
    cmp eax, 1
    jne .LcontinueSearch
    mov r10, qword ptr [rdx + DispatchControl]
    lock dec dword ptr [r10 + ControlInFlight]
.LcontinueSearch:
    mov eax, 1  # ExceptionContinueSearch
    ret

.p2align 2, 0x90
DsrLootDispatchUnwind:
    # Version 1 with UNW_FLAG_UHANDLER and one UWOP_ALLOC_SMALL.
    .byte 0x11, .LdispatchPrologueEnd - DsrLootDispatch, 1, 0
    .byte 4, 0x62, 0, 0
    .long .LdispatchUnwindHandler - DsrLootStubStart

.p2align 2, 0x90
DsrLootLookupFallbackUnwind:
    # Retail 0x52c980's exact prologue metadata, without an exception handler.
    .byte 0x01, 0x0f, 0x06, 0x00, 0x0f, 0x64, 0x07, 0x00
    .byte 0x0f, 0x34, 0x06, 0x00, 0x0f, 0x32, 0x0b, 0x70

.p2align 3, 0x90
DsrLootStubParams:
.Lcontrol:             .quad 0
.LlookupContinuation:  .quad 0
.LfirstAlternate:      .quad 0
.LfirstDefault:        .quad 0
.LnextAlternate:       .quad 0
.LnextDefault:         .quad 0
.LrouteFlag:           .quad 0
.LalternateResolver:   .quad 0
.LdefaultResolver:     .quad 0
DsrLootStubEnd:
