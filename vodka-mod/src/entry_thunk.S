# Runs addon_packs_add_packs(manager) before the game's pack-list reader, then the reader itself, untouched.
#
# loader-mod hooked the reader's entry with PengVIn's stage_entry, which calls back with the registers and lets the
# function go on. VISE's hooks replace the function with a detour of the same signature instead, and the reader's full
# signature is not known. So the detour is this thunk: it keeps every argument register as the game passed it, calls
# the mod with the first (rcx, the pack manager), puts them back and jumps on to the original. Nothing about the
# reader's arguments or return value has to be known.
#
# Stack: on entry rsp is 8 past a 16-byte boundary. Four pushes keep that; 0x68 more aligns it for the call, with 32
# bytes of shadow space at the bottom and xmm0-xmm3 kept above it.

    .intel_syntax noprefix
    .text

    .globl addon_packs_read_pack_list_entry
    .def addon_packs_read_pack_list_entry; .scl 2; .type 32; .endef
    .p2align 4
    .seh_proc addon_packs_read_pack_list_entry
addon_packs_read_pack_list_entry:
    push rcx
    .seh_pushreg rcx
    push rdx
    .seh_pushreg rdx
    push r8
    .seh_pushreg r8
    push r9
    .seh_pushreg r9
    sub rsp, 0x68
    .seh_stackalloc 0x68
    .seh_endprologue

    movdqu [rsp + 0x20], xmm0
    movdqu [rsp + 0x30], xmm1
    movdqu [rsp + 0x40], xmm2
    movdqu [rsp + 0x50], xmm3

    call addon_packs_add_packs

    movdqu xmm0, [rsp + 0x20]
    movdqu xmm1, [rsp + 0x30]
    movdqu xmm2, [rsp + 0x40]
    movdqu xmm3, [rsp + 0x50]
    add rsp, 0x68
    pop r9
    pop r8
    pop rdx
    pop rcx
    jmp qword ptr [rip + addon_packs_read_pack_list_original]
    .seh_endproc
