;
; PKTCB.ASM - Packet driver receive callback for RSHELL2
; Assembled with WASM (Open Watcom Assembler)
;
; The packet driver calls this as a FAR call from interrupt context:
;   AX=0, CX=len: allocate buffer, return ES:DI or 0:0 to drop
;   AX=1, CX=len: packet copied into buffer, finalize
;
; Single rx buffer. If rxReady is set, drop incoming packets.
;

.MODEL SMALL
.286

; External C symbols (Watcom C uses underscore prefix for globals)
.DATA
EXTRN _rxBuf     : BYTE
EXTRN _rxLen     : WORD
EXTRN _rxReady   : BYTE

.CODE

; Storage in code segment, accessible via CS: override
_savedDS DW 0

; pktcb_setds_: called once from C to save our DS
PUBLIC pktcb_setds_
pktcb_setds_ PROC NEAR
    mov cs:[_savedDS], ds
    ret
pktcb_setds_ ENDP

; pktcb_upcall_: packet driver callback
PUBLIC pktcb_upcall_
pktcb_upcall_ PROC FAR
    push ds
    push bx

    ; Load our data segment
    mov ds, cs:[_savedDS]

    or ax, ax
    jnz phase1

    ; --- Phase 0: allocate buffer ---
    cmp _rxReady, 0
    jne drop

    ; Return ES:DI pointing to rxBuf
    push ds
    pop es
    lea di, _rxBuf

    pop bx
    pop ds
    retf

drop:
    ; Buffer busy, drop packet
    xor di, di
    mov es, di
    pop bx
    pop ds
    retf

phase1:
    ; --- Phase 1: packet copied ---
    mov _rxLen, cx
    mov _rxReady, 1

    pop bx
    pop ds
    retf

pktcb_upcall_ ENDP

END
