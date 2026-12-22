; SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
.a8
.i16
SmsAudio:
    rep #$20
    ldx #0
@boot:
    lda $2140
    cmp #$BBAA
    beq @upload
    dex
    bne @boot
    sep #$20
    rts
@upload:
    rep #$20
    lda #$0200
    sta $2142
    sep #$20
    lda #1
    sta $2141
    lda #$CC
    ldy #0
@send:
    sta $2140
    ldx #0
@ack:
    cmp $2140
    beq @next
    dex
    bne @ack
    rts
@next:
    cpy #8
    beq @run
    lda @spc,y
    sta $2141
    tya
    iny
    bra @send
@run:
    ldx #$0200
    stx $2142
    stz $2141
    lda #9
    sta $2140
    rts
@spc:
    .byte $8F,$6C,$F2,$8F,$20,$F3,$2F,$FE
