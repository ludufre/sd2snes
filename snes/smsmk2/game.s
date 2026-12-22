; SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
;
; game.s -- modo jogo do player (incluido em smsmk2_snes.s).  A imagem do jogo pelo tradutor do nucleo
;   (verilog/sd2snes_smsmk2/sms_trad.v), sem efeitos no meio do quadro:
;   - Modo 1, so BG1 + OBJ.  BG1: tiles 4bpp em $0000 (os mesmos 512 do OBJ), mapa 32x64 em $2000 (palavras): as 28
;     linhas do SMS e, logo abaixo, as mesmas 28 de novo (volta vertical em 224).  Sprites com prioridade 2.
;   - 192 linhas no meio das 224 (16 de borda em cima e embaixo): HDMA no TM (borda so com o fundo) e na cor 0 da CGRAM
;     (cor da borda = CRAM 16 + registrador 7 nas bordas; cor 0 do SMS na imagem).  Coluna esquerda (bit 5 do
;     registrador 0): janela de cor 0-7, cor cortada para preto + cor fixa = cor da borda.
;   - Durante a imagem: le pela janela os registradores (8000h), a CRAM do SNES (9000h), os sujos (A800h, juntados em
;     J_PEND) e a OAM do SNES (A000h, por DMA para a WRAM); monta a lista de copias (tiles 4000h, mapa 9800h) ate o
;     orcamento do vblank; o resto fica para o quadro seguinte.
;   - No vblank (NMI): OAM, CGRAM 0-31 e 128-143, rolagem, janela, tabelas do HDMA e as copias, por DMA direto da janela
;     ($2027, fonte fixa) para a VRAM.
;   - Start = Pause (NMI do SMS, bit 1 do controle); L+R+Select+X volta ao menu.

J_REGS  = $0200             ; registradores 0-10 do VDP
J_CG    = $0210             ; CRAM do SNES (32 cores, 64 bytes)
J_PEND  = $0260             ; blocos de 64 bytes da VRAM do SMS ainda por copiar (256 bits)
J_JOBS  = $0800             ; copias do proximo vblank: indice da janela, endereco da VRAM (palavras), bytes
J_OAM   = $0300             ; OAM do SNES (544 bytes)
J_TM    = $0600             ; HDMA do TM (5 entradas)
J_CGT   = $0620             ; HDMA da cor 0 (modo 3: $2121 $2121 $2122 $2122)
J_PMAP  = $06C0             ; blocos da tabela de nomes ja copiados como tiles, ainda por copiar como mapa (256 bits)
; Custo em unidades de 8 clocks mestre, incluindo preparacao por DMA.
J_ORC = 4320
J_SETUP = 48
J_MAXJ = J_ORC / (64 + J_SETUP)
J_BYTES = $0720
.assert J_JOBS+8*J_MAXJ <= $1000, error, "fila"
.assert J_MAXJ < 256, error, "contador"
MODOJ   = $40               ; $8080 no modo jogo (o NMI escolhe por ele)
NJOB    = $42
R2ANT   = $44
HOFS    = $46
VOFS    = $48
CGWS    = $4A
CGAD    = $4B
TMWV    = $4C
COLR    = $4D
COLG    = $4E
COLB    = $4F
ORC     = $50               ; bytes que ainda cabem (16)
JPRONTO = $52
BLKN    = $54               ; bloco em exame (16)
RUNC    = $56               ; classe da corrida: 0 nenhuma, 1 tiles, 2 mapa
RUNA    = $58               ; primeiro bloco (16)
RUNN    = $5A               ; blocos (16)
NTB     = $5C               ; primeiro bloco da tabela de nomes (16)
SATB    = $5E               ; primeiro bloco da tabela de sprites (16)
PARA    = $60
TMI     = $61               ; TM na imagem
BORD    = $62               ; cor da borda (16)
COR0    = $64               ; cor 0 na imagem (16)
JT      = $66               ; rascunho (16)
JT2     = $68
FIMB    = $6A               ; fim da segunda passada (16)

.a8
.i16
JogoIni:
    sep #$20
    rep #$10
    ; v24 (4d): a espera do NMI roda da WRAM ($1C00), para o SNES nao disputar a ROM (PSRAM) com a Z80 o quadro todo
    ldx #0
@cw: lda EsperaRom,x
    sta ESPERA_WRAM,x
    inx
    cpx #(EsperaRomFim - EsperaRom)
    bne @cw
    lda #$8F
    sta $2100
    stz $4200
    stz $420C
    rep #$20
    lda #$8080
    sta MODOJ
    sep #$20
    ; video: modo 1; BG1 mapa $2000 32x64, tiles 0; OBJ 8x8 com tiles em 0
    lda #$01
    sta $2105
    lda #$22
    sta $2107
    sta $2109
    lda #3
    sta $210C
    stz $210B
    stz $2101
    lda #$15
    sta $212C
    stz $212D
    lda #$22                ; janela 1: cor e OBJ
    sta $2125
    stz $2123
    stz $2124
    stz $2126
    lda #7
    sta $2127
    stz $212E
    stz $212F
    lda #$30
    sta $2130
    stz $2131
    stz $2133
    lda #$80
    sta $2115
    ; VRAM toda em 0 (tira a fonte do painel)
    stz $2116
    stz $2117
    lda #$09
    sta $4300
    lda #$18
    sta $4301
    ldx #Zero
    stx $4302
    stz $4304
    ldx #0
    stx $4305
    lda #$01
    sta $420B
    ; BG3 512 tiles solidos 2bpp (indice 3), mesmo mapa de BG1
    ldx #$3000
    stx $2116
    ldx #Solido
    stx $4302
    ldx #8192
    stx $4305
    lda #1
    sta $420B
    ; OAM: todos escondidos (Y = 240)
    ldx #0
@o: stz J_OAM,x
    lda #$F0
    sta J_OAM + 1,x
    stz J_OAM + 2,x
    stz J_OAM + 3,x
    inx
    inx
    inx
    inx
    cpx #512
    bne @o
@oa: stz J_OAM,x
    inx
    cpx #544
    bne @oa
    jsr JOamDma
    ; tabelas do HDMA (as cores e o TM da imagem sao escritos no NMI)
    ldx #0
@t: lda TabTM,x
    sta J_TM,x
    inx
    cpx #(TabTMEnd-TabTM)
    bne @t
    ldx #0
@g: lda TabCG,x
    sta J_CGT,x
    inx
    cpx #56
    bne @g
    lda #$00                ; canal 6: TM ($212C), modo 0
    sta $4360
    lda #$2C
    sta $4361
    ldx #J_TM
    stx $4362
    stz $4364
    lda #$03                ; canal 7: cor 0, modo 3 ($2121 $2121 $2122 $2122)
    sta $4370
    lda #$21
    sta $4371
    ldx #J_CGT
    stx $4372
    stz $4374
    ; tudo pendente: a primeira imagem copia a VRAM inteira
    ldx #0
    lda #$FF
@p: sta J_PEND,x
    stz J_PMAP,x
    inx
    cpx #32
    bne @p
    lda #$FF
    sta R2ANT
    lda #$10
    sta $6C
    lda #2
    sta $4350
    sta $4340
    lda #$0D
    sta $4351
    lda #$11
    sta $4341
    stz $4342
    stz $4344
    stz $4352
    stz $4354
    stz JPRONTO
    stz $70
    stz $71
    stz $0702
    stz $0703
    ; Video18: contadores acumulados em WRAM e espelho USB
    ldx #0
    stx $0704
    stx $0706
    stx $0708
    stx $070A
    stx $2BCA
    stx $2BCC
    stx $2BCE
    stx $2BD0
    ; 070C captura, 070D anterior, 070E valido, 0710 repetidos,
    ; 0712 saltados, 0714 entregas. Espelho CMD D2..D9.
    stx $070C
    stx $070E
    stx $0710
    stx $0712
    stx $0714
    stx $2BD2
    stx $2BD4
    stx $2BD6
    stx $2BD8
    ; Video23: quadros com pendencia, pecas pendentes e ultimo evento
    stx $0716
    stx $0718
    stx $071E
    stx $2BDA
    stx $2BDC
    stx $2BDE
    stx $2BE0
    stx $2BE2
    stz NJOB
    ; Z80 solta
    lda #$FF
    sta DCW
    sta DDW
    sta WIN + 1
    sta WIN + 2
    lda #$01
    sta WIN
    lda #$C0
    sta $420C               ; HDMA 6 e 7
    lda #$81
    sta $4200
    lda #$0F
    sta $2100

.a8
.i16
JogoLaco:
    stz NMIF
    jsr ESPERA_WRAM         ; v24 (4d): lda NMIF / beq / rts, na WRAM
    jsr Controles           ; DC/DD e L+R+Select+X (do painel)
    lda JOY1 + 1            ; Start = Pause do SMS
    and #$10
    beq @np
    lda #$03
    bra @ct
@np: lda #$01
@ct: sta WIN
    jsr EsperaVisivel
    bcc :+
    ldx $0704
    inx
    stx $0704
    stx $2BCA
    jmp JogoLaco
:
    lda WIN + 1
    sta $070C
    ; BA00: solicita SAT congelada. Sem confirmacao, reter quadro e pendencias.
    stz WIN + 5
    lda #$BA
    sta WIN + 6
    ldx #96
@sat:
    lda WIN + 7
    bne @ok
    dex
    bne @sat
    ldx $0706
    inx
    stx $0706
    stx $2BCC
    jmp JogoLaco
@ok:
    ; v24 (4d): T da Z80 parados esperando a memoria no ultimo quadro do SMS (nucleo: $BB00/$BB01) -> CMD $2BE4/$2BE5
    stz WIN + 5
    lda #$BB
    sta WIN + 6
    lda WIN + 7
    sta $2BE4
    lda WIN + 7
    sta $2BE5
    jsr JLe
    jsr Raster
    jsr JPrepara
    jsr JTarefas
    jsr MedeOBJ
    ; 31*8 <= 248: carry so pode ocorrer na ultima soma (256).
    cld
    sep #$10
    clc
    lda #0
    .repeat 32,K
    ldx J_PEND+K
    adc Bits19,x
    .endrepeat
    rep #$10
    sta $2BC8
    sta $71
    lda #0
    adc #0
    sta $2BC9
    ora $71
    beq :+
    lda #1
:   sta $71
    lda #1
    sta JPRONTO
    jmp JogoLaco

; ---- leitura do quadro pela janela (durante a imagem: nada vai ao PPU)
.a8
.i16
; Evitar capturar apagamento e SAT em atualizacao. Limite de seguranca.
EsperaVisivel:
    ldx #850
@poll:
    lda #11
    sta WIN + 5
    lda #$80
    sta WIN + 6
    lda WIN + 7
    cmp #176
    bcc @ok
    dex
    bne @poll
    sec
    rts
@ok: clc
    rts
; v24 (4d): copiado para a WRAM no JogoIni.  lda NMIF ; beq -4 ; rts
ESPERA_WRAM = $1C00
EsperaRom:
    .byte $A5, NMIF, $F0, $FC, $60
EsperaRomFim:
JLe:
    stz WIN + 5             ; registradores, 8000h
    lda #$80
    sta WIN + 6
    ldx #0
@r: lda WIN + 7
    sta J_REGS,x
    inx
    cpx #11
    bne @r
    stz WIN + 5             ; CRAM do SNES, 9000h
    lda #$90
    sta WIN + 6
    ldx #0
@c: lda WIN + 7
    sta J_CG,x
    inx
    cpx #64
    bne @c
    stz WIN + 5             ; sujos, A800h (o nucleo zera o que devolve)
    lda #$A8
    sta WIN + 6
    ldx #0
@s: lda WIN + 7
    sta $06E0,x
    ora J_PEND,x
    sta J_PEND,x
    inx
    cpx #32
    bne @s
    stz WIN + 5             ; OAM do SNES, A000h: DMA da janela (fonte fixa) para a WRAM
    lda #$A0
    sta WIN + 6
    ldx #J_OAM
    stx $2181
    stz $2183
    lda #$08
    sta $4300
    lda #$80
    sta $4301
    ldx #$2027
    stx $4302
    stz $4304
    ldx #544
    stx $4305
    lda #$01
    sta $420B
    rts

; HDMA 5, tabela inativa $1000 ou $1200. DMA 0 herdado de JLe.
Raster:
    lda #$C0
    sta $6D
    lda #$FF
    sta WIN + 5
    lda #$B9
    sta WIN + 6
    lda WIN + 7
    cmp #$A5
    beq @read
    stz $0702
    stz $0703
    rts
@read:
    stz WIN + 5
    lda #$B8
    sta WIN + 6
    lda $6C
    eor #2
    sta $6C
    sta $6F
    stz $6E
    ldx $6E
    lda #16
    sta $0000,x
    stz $0001,x
    stz $0002,x
    lda #$E0
    sta $0003,x
    sta $00C4,x
    stz $0185,x
    lda #4
    sta $6E
    ldx $6E
    stx $2181
    ldx #192
    stx $4305
    lda #1
    sta $420B
    lda #$C5
    sta $6E
    ldx $6E
    stx $2181
    ldx #192
    stx $4305
    lda #1
    sta $420B
    lda #$F0
    sta $6D
    lda $0703
    stz $0703
    bne @valid
    lda $0702
    beq @valid
    stz $6E
    ldx $6E
    lda $0004,x
    ora $0006,x
    bne @valid
    lda $0008,x
    ora $000A,x
    beq @valid
    lda $000C,x
    ora $0024,x
    ora $0044,x
    ora $0084,x
    ora $00C5,x
    ora $0105,x
    ora $0145,x
    ora $0165,x
    bne @valid
    lda $6C
    eor #2
    sta $6F
    ldx $6E
    lda $0105,x
    beq @valid
    cmp $0044,x
    bne @valid
    cmp $0145,x
    bne @valid
    lda $6F
    sta $6C
    lda #1
    sta $0703
@valid:
    lda #1
    sta $0702
    rts

; ---- valores do quadro: rolagem, borda, cor 0, coluna esquerda; mapa novo se a base mudou
.a8
.i16
JPrepara:
    lda J_REGS + 2
    and #$0E
    cmp R2ANT
    beq @m
    sta R2ANT
    jsr MarcaMapa
@m: lda J_REGS + 8          ; HOFS = -r8
    eor #$FF
    inc a
    sta HOFS
    stz HOFS + 1
    lda J_REGS + 9          ; VOFS = r9 - 17 (r9 >= 224 volta 224; o SNES mostra a linha VOFS + 1 no alto)
    cmp #224
    bcc @v
    sbc #224
@v: rep #$20
    and #$00FF
    sec
    sbc #17
    and #$01FF
    sta VOFS
    ; cor da borda: CRAM 16 + (r7 & 15); cor 0
    lda J_REGS + 7
    and #$000F
    ora #$0010
    asl a
    tax
    lda J_CG,x
    sta BORD
    lda J_CG
    sta COR0
    sep #$20
    lda #$15
    sta TMI
    lda J_REGS + 1          ; tela desligada: so a borda
    and #$40
    bne @d
    stz TMI
    rep #$20
    lda BORD
    sta COR0
    sep #$20
@d:
    ; v24: todas as linhas como no SMS; borda e coluna esquerda na cor real (CRAM 16 + r7)
    lda BORD                ; cor fixa = borda (canais de 5 bits)
    and #$1F
    sta COLR
    rep #$20
    lda BORD
    lsr a
    lsr a
    lsr a
    lsr a
    lsr a
    sep #$20
    and #$1F
    sta COLG
    lda BORD + 1
    lsr a
    lsr a
    and #$1F
    sta COLB
    lda J_REGS              ; coluna esquerda
    and #$20
    beq @sc
    lda #$90
    sta CGWS
    lda #$35                ; v24: soma a cor fixa tambem no BG3 (cor 0 por paleta); sem isso a coluna fica preta/borda
    sta CGAD
    lda #$10
    sta TMWV
    rts
@sc: lda #$30
    sta CGWS
    stz CGAD
    stz TMWV
    rts

; ---- marca as 28 linhas da tabela de nomes como pendentes
.a8
.i16
MarcaMapa:
    rep #$20
    lda R2ANT
    and #$000E
    asl a                   ; byte de J_PEND = bloco / 8 = (r2 & 0Eh) x 2
    tax
    sep #$20
    lda #$FF
    sta J_PEND,x
    sta J_PEND + 1,x
    sta J_PEND + 2,x
    lda J_PEND + 3,x
    ora #$0F
    sta J_PEND + 3,x
    lda #$FF
    sta J_PMAP,x
    sta J_PMAP+1,x
    sta J_PMAP+2,x
    lda #$0F
    sta J_PMAP+3,x
    rts

; Video12: OBJ 8x8, $2101=0. Dois tiles consecutivos por bloco.
; $0700 = tempo esgotado em OBJ, $0701 = pecas pendentes.
.a8
.i16
BlocoOBJ:
    rep #$20
    lda J_OAM+2,x
    and #$01FF
    lsr a
    sta BLKN
    sep #$20
    rts

PriorizaOBJ:
    ; Comecar a fila na primeira pendencia anterior, sem mudar a OAM.
    ldx $071E
@loop:
    lda J_OAM+1,x
    cmp #$F0
    bne @top
    lda J_OAM+5,x
    cmp #$F0
    beq @next
    rep #$20
    lda J_OAM+6,x
    bra @tile
@top:
    rep #$20
    lda J_OAM+2,x
@tile:
    and #$01FF
    lsr a
    sta BLKN
    sep #$20
    phx
    jsr Classe
    beq @pop
    sta RUNC
    rep #$20
    lda BLKN
    sta RUNA
    lda #1
    sta RUNN
@more:
    inc BLKN
    lda BLKN
    cmp #256
    sep #$20
    bcs @flush
    jsr Classe
    beq @flush
    rep #$20
    inc RUNN
    lda RUNN
    cmp #4
    bcc @more
    sep #$20
@flush:
    jsr Fecha
@pop:
    plx
    lda PARA
    bne @done
@next:
    inx
    inx
    inx
    inx
    inx
    inx
    inx
    inx
    cpx #512
    bcc :+
    ldx #0
:   cpx $071E
    bne @loop
@done:
    lda PARA
    sta $0700
    rts

; Medir se o tempo acabou durante a passada OBJ.
MedeOBJ:
    stz $0701
    ldx #0
    stx $071E
    lda $0700
    beq @done
@loop:
    lda J_OAM+1,x
    cmp #$F0
    bne @top
    lda J_OAM+5,x
    cmp #$F0
    beq @next
    rep #$20
    lda J_OAM+6,x
    bra @tile
@top:
    rep #$20
    lda J_OAM+2,x
@tile:
    and #$01FF
    lsr a
    tay
    lsr a
    lsr a
    lsr a
    phx
    tax
    sep #$20
    lda J_PEND,x
    and Mask23,y
    plx
    cmp #0
    beq @next
    lda $0701
    bne :+
    stx $071E
:   inc $0701
    lda J_OAM+1,x
    cmp #$F0
    beq @bottom
    lda J_OAM+5,x
    cmp #$F0
    beq @save
    inc $0701
@save:
    rep #$20
    lda J_OAM,x
    sta $071A
    lda J_OAM+2,x
    bra @end
@bottom:
    rep #$20
    lda J_OAM+4,x
    sta $071A
    lda J_OAM+6,x
@end:
    sta $071C
    sep #$20
@next:
    .repeat 8
    inx
    .endrepeat
    cpx #512
    bcc @loop
@done:
    rts

; ---- lista de copias: corridas de blocos pendentes da mesma classe, ate o orcamento
.a8
.i16
JTarefas:
    rep #$20
    lda #J_ORC
    sta ORC
    stz J_BYTES
    lda R2ANT
    and #$000E
    asl a
    asl a
    asl a
    asl a
    sta NTB                 ; bloco = (r2 & 0Eh) << 4
    lda J_REGS + 5
    and #$007E
    asl a
    asl a
    sta SATB                ; bloco = (r5 & 7Eh) << 2
    stz BLKN
    stz RUNN
    sep #$20
    stz RUNC
    stz NJOB
    stz PARA
    jsr PriorizaOBJ
    rep #$20
    lda R2ANT
    and #$000E
    asl a
    tax
    lda $06E0,x
    ora J_PMAP,x
    sta J_PMAP,x
    lda $06E2,x
    ora J_PMAP+2,x
    and #$0FFF
    sta J_PMAP+2,x
    ora J_PMAP,x
    sep #$20
    beq @semmapa
    jsr MapaPrimeiro
@semmapa:
    rep #$20
    lda J_PEND
    .repeat 15, K
    ora J_PEND + 2 + 2*K
    .endrepeat
    bne :+
    sep #$20
    rts
:   rep #$20
    stz BLKN
    sep #$20
@b: lda PARA
    beq :+
    jmp @fim
:
    rep #$20
    lda BLKN
    cmp #256
    sep #$20
    bcc :+
    jmp @fim
:
    ; byte inteiro limpo: pula 8 blocos
    lda BLKN
    and #$07
    bne @um
    rep #$20
    lda BLKN
    lsr a
    lsr a
    lsr a
    tax
    sep #$20
    lda J_PEND,x
    bne @um
    lda RUNC
    bne @fechaantes
@limpos:
    inx
    cpx #32
    bcs @acabou
    lda J_PEND,x
    beq @limpos
    rep #$20
    txa
    asl a
    asl a
    asl a
    sta BLKN
    sep #$20
    bra @um
@acabou:
    rts
@fechaantes:
    jsr Fecha
@salta:
    rep #$20
    lda BLKN
    clc
    adc #8
    sta BLKN
    sep #$20
    bra @b
@um: jsr Classe             ; A = classe do bloco BLKN se pendente (0 se nao)
    cmp RUNC
    bne @nova
    cmp #0
    beq @prox
    rep #$20                ; mesma classe: a corrida cresce
    inc RUNN
    lda RUNN
    cmp #(J_ORC / 64)
    sep #$20
    bcs @fim
    bra @prox
@nova: pha
    jsr Fecha
    pla
    sta RUNC
    rep #$20
    lda BLKN
    sta RUNA
    lda #1
    sta RUNN
    sep #$20
@prox: rep #$20
    inc BLKN
    sep #$20
    jmp @b
@fim: jsr Fecha
    rts
MapaPrimeiro:
    lda PARA
    bne @sai
    rep #$20
    lda NTB
    sta BLKN
    clc
    adc #28
    sta FIMB
    sep #$20
@b2: rep #$20
    lda BLKN
    cmp FIMB
    sep #$20
    bcs @f2
    lda PARA
    bne @f2
    jsr Classe2
    cmp RUNC
    bne @n2
    cmp #0
    beq @p2
    rep #$20
    inc RUNN
    sep #$20
    bra @p2
@n2: pha
    jsr Fecha
    pla
    sta RUNC
    rep #$20
    lda BLKN
    sta RUNA
    lda #1
    sta RUNN
    sep #$20
@p2: rep #$20
    inc BLKN
    sep #$20
    bra @b2
@f2: jsr Fecha
@sai: rts

; A = 2 se o bloco BLKN da tabela de nomes ainda falta como mapa, 0 se nao
.a8
.i16
Classe2:
    rep #$20
    lda BLKN
    lsr a
    lsr a
    lsr a
    tax
    lda BLKN
    and #$0007
    tay
    sep #$20
    lda J_PMAP,x
    and BitTab,y
    beq @z
    lda #2
    rts
@z: lda #0
    rts

; A = classe do bloco BLKN na primeira passada: 0 limpo, 1 tiles.  Todo bloco e tile: o SMS le os tiles 1C0h-1FFh
; de dentro da tabela de nomes e da de sprites.  Um bloco da tabela de nomes fica tambem em J_PMAP (segunda passada).
.a8
.i16
Classe:
    rep #$20
    lda BLKN
    tay
    lsr a
    lsr a
    lsr a
    tax
    sep #$20
    lda J_PEND,x
    and Mask23,y
    beq @zero
    bra @tile
@zero: lda #0
    rts
@tile: lda #1
    rts

; fecha a corrida (RUNC, RUNA, RUNN): ate o orcamento; limpa os pendentes copiados
.a8
.i16
Fecha:
    lda RUNC
    bne @tem
    rts
@tem:
    ; mapa em duas copias. Calcular antes de reservar ou limpar.
    cmp #2
    beq @mapcost
    rep #$20
    lda ORC
    bra @cost
@mapcost:
    rep #$20
    lda ORC
    lsr a
@cost:
    sec
    sbc #J_SETUP
    bcs :+
    lda #0
:   lsr a
    lsr a
    lsr a
    lsr a
    lsr a
    lsr a
@t1: cmp RUNN
    bcs @todos
    sta RUNN                ; so parte: o resto fica para o quadro seguinte
    sep #$20
    lda #1
    sta PARA
    rep #$20
@todos:
    lda RUNN
    bne @ok
    sep #$20
    stz RUNC
    rts
@ok:
.a16
    asl a                   ; bytes = blocos x 64
    asl a
    asl a
    asl a
    asl a
    asl a
    sta JT                  ; bytes de uma copia
    lda NJOB
    and #$00FF
    asl a
    asl a
    asl a
    tax                     ; 8 bytes por tarefa
    sep #$20
    lda RUNC
    cmp #2
    beq @mapa
    rep #$20                ; tiles: indice 4000h + 64a; VRAM 32a
    lda RUNA
    asl a
    asl a
    asl a
    asl a
    asl a
    sta J_JOBS + 2,x
    asl a
    ora #$4000
    sta J_JOBS,x
    lda JT
    sta J_JOBS + 4,x
    lda J_BYTES
    clc
    adc JT
    sta J_BYTES
    lda ORC
    sec
    sbc JT
    sbc #J_SETUP
    sta ORC
    sep #$20
    inc NJOB
    bra @limpa
@mapa:
    rep #$20                ; mapa: indice 9800h + 64 (a - NTB); VRAM 2000h + 32 linha e + 32 (linha + 28)
    lda RUNA
    sec
    sbc NTB
    asl a
    asl a
    asl a
    asl a
    asl a
    sta JT2
    asl a
    ora #$9800
    sta J_JOBS,x
    sta J_JOBS + 8,x
    lda JT2
    ora #$2000
    sta J_JOBS + 2,x
    clc
    adc #28 * 32
    sta J_JOBS + 10,x
    lda JT
    sta J_JOBS + 4,x
    sta J_JOBS + 12,x
    lda JT
    asl a
    clc
    adc J_BYTES
    sta J_BYTES
    lda ORC
    sec
    sbc JT
    sbc JT
    sbc #(J_SETUP*2)
    sta ORC
    sep #$20
    inc NJOB
    inc NJOB
@limpa:                     ; limpa os pendentes de RUNA a RUNA + RUNN - 1
    rep #$20
    lda RUNN
    sta JT
@lb: lda RUNA
    lsr a
    lsr a
    lsr a
    tax
    lda RUNA
    and #$0007
    tay
    sep #$20
    lda RUNC
    cmp #2
    beq @lm
    lda BitTab,y
    eor #$FF
    and J_PEND,x
    sta J_PEND,x
    bra @lc
@lm: lda BitTab,y
    eor #$FF
    and J_PMAP,x
    sta J_PMAP,x
@lc: rep #$20
    inc RUNA
    dec JT
    bne @lb
    sep #$20
    stz RUNC
    rts

; ---- NMI do modo jogo
.a8
.i16
JogoNmi:
    rep #$30
    pha
    phx
    phy
    phd
    phb
    pea $0000
    pld
    sep #$20
    lda #$00
    pha
    plb
    lda $4210
    lda #$00
    sta $2BB4
    lda QUAD
    sta $2BB5
    lda QUAD+1
    sta $2BB6
    lda NJOB
    sta $2BB7
    lda $71
    sta $2BB8
    lda JPRONTO
    sta $2BB9
    bne @faz
    ldx $0708
    inx
    stx $0708
    stx $2BCE
    rep #$20
.ifdef DIAG_BORDAS
    lda #$001F
.else
    lda #0
.endif
    sta J_CGT+3
    sep #$20
    jmp @f
@faz:
    rep #$20
    lda J_BYTES
    sta $2BBC
    sep #$20
    lda PARA
    sta $2BBE
    lda $0701
    sta $2BBF
    lda $6C
    sta $4353
    sta $4343
    lda $6D
    sta $420C
    jsr JOamDma
    ; BG3 paletas 2/3 usam CGRAM 11 e 15. BG1 usa 32..63.
    lda #11
    sta $2121
    lda J_CG
    sta $2122
    lda J_CG+1
    sta $2122
    lda #15
    sta $2121
    lda J_CG+32
    sta $2122
    lda J_CG+33
    sta $2122
    lda #32
    sta $2121
    ldx #J_CG
    ldy #64
    jsr JCgDma
    lda #$80
    sta $2121
    ldx #J_CG + 32
    ldy #32
    jsr JCgDma
    lda HOFS
    sta $210D
    lda HOFS + 1
    sta $210D
    lda VOFS
    sta $210E
    lda VOFS + 1
    sta $210E
    lda HOFS
    sta $2111
    lda HOFS + 1
    sta $2111
    lda VOFS
    sta $2112
    lda VOFS + 1
    sta $2112
    lda CGWS
    sta $2130
    lda CGAD
    sta $2131
    lda TMWV
    sta $212E
    lda COLR
    ora #$20
    sta $2132
    lda COLG
    ora #$40
    sta $2132
    lda COLB
    ora #$80
    sta $2132
    lda TMI                 ; tabelas do HDMA: TM da imagem, borda e cor 0
    sta J_TM + 3
    sta J_TM + 5
.ifdef DIAG_BORDAS
    ; Video14: branco = global. Linha SMS 128, offset 197+2*32.
    lda $6D
    cmp #$F0
    beq @linhas
    rep #$20
    lda #$7FFF
    bra @mark
@linhas:
    lda $0703
    beq @raw
    rep #$20
    lda #$7FE0
    bra @mark
@raw:
    rep #$20
    lda $6C
    and #$00FF
    xba
    tax
    lda $0105,x
    and #$00FF
    asl a
    tax
    lda CorScroll,x
    ; bit 1 do byte baixo da base distingue $12 de $10
    ldx $6C
    cpx #$F012
    bne @mark
    ora #$4000
@mark:
.else
    rep #$20
    lda BORD                ; v24: borda de cima na cor real
.endif
    sta J_CGT + 3
    ; COR0 somente nas 192 linhas do jogo
    lda COR0
    sta J_CGT + 8
    sta J_CGT + 13
.ifndef DIAG_BORDAS
    lda BORD                ; v24: borda de baixo (8 entradas de 2 linhas) na cor real
    .repeat 8, K
    sta J_CGT + 18 + 5*K
    .endrepeat
.endif
    sep #$20
    stz $212C               ; linha 0 e borda
    ; copias: indice na janela, endereco na VRAM, DMA da janela (fonte fixa, modo 1) para $2118/$2119
    lda #$09
    sta $4300
    lda #$18
    sta $4301
    ldx #$2027
    stx $4302
    stz $4304
    lda NJOB
    bne :+
    jmp @fj
:   lda #1
    .repeat J_MAXJ, I
    ldy J_JOBS + I*8
    sty WIN + 5
    ldy J_JOBS + I*8 + 2
    sty $2116
    ldy J_JOBS + I*8 + 4
    sty $4305
    sta $420B
    dec NJOB
    bne :+
    jmp @fj
:
    .endrepeat
@fj: stz JPRONTO
    ; Apenas entregas. Delta de bordas VBlank SMS modulo 256.
    lda $070E
    bne @delta19
    inc $070E
    bra @save19
@delta19:
    lda $070C
    sec
    sbc $070D
    bne @advance19
    ldx $0710
    inx
    stx $0710
    stx $2BD4
    bra @save19
@advance19:
    dec a
    beq @save19
    rep #$20
    and #$00FF
    clc
    adc $0712
    sta $0712
    sta $2BD6
    sep #$20
@save19:
    lda $070C
    sta $070D
    sta $2BD2
    lda #$24                ; versao do espelho: v24 (+ $2BE4/$2BE5)
    sta $2BD3
    ldx $0714
    inx
    stx $0714
    stx $2BD8
    ; Somente quadros entregues. Contadores modulo 65536.
    lda $0701
    beq @f
    rep #$20
    and #$00FF
    clc
    adc $0718
    sta $0718
    sta $2BDC
    inc $0716
    lda $0716
    sta $2BDA
    lda QUAD
    sta $2BDE
    lda $071A
    sta $2BE0
    lda $071C
    sta $2BE2
    sep #$20
@f: lda $4212
    sta $2BBA
    bmi :+
    ldx $070A
    inx
    stx $070A
    stx $2BD0
:
    lda QUAD
    sta $2BBB
    lda #$53
    sta $2BB4
    rep #$20
    inc QUAD
    sep #$20
    lda #1
    sta NMIF
    rep #$30
    plb
    pld
    ply
    plx
    pla
    rti

.a8
.i16
JOamDma:
    stz $2102
    stz $2103
    stz $4300
    lda #$04
    sta $4301
    ldx #J_OAM
    stx $4302
    stz $4304
    ldx #544
    stx $4305
    lda #$01
    sta $420B
    rts
.a8
.i16
JCgDma:                     ; X = fonte (WRAM), Y = bytes
    stz $4300
    lda #$22
    sta $4301
    stx $4302
    stz $4304
    sty $4305
    lda #$01
    sta $420B
    rts

; ---- assinatura do nosso teste na ROM (0040h), lida com a Z80 parada: C = 1 se e o teste
.a8
.i16
Assina:
    lda #$40
    sta WIN + 5
    lda #$B0
    sta WIN + 6
    ldx #0
@l: ldy #40                 ; ~200 ciclos: a leitura da PSRAM leva 1-2 us
@d: dey
    bne @d
    lda WIN + 7
    cmp Assin,x
    bne @nao
    inx
    cpx #16
    bne @l
    sec
    rts
@nao: clc
    rts

.a8
.i16
NmiG:
    bit MODOJ
    bpl @p
    jmp JogoNmi
@p: jmp Nmi

Solido: .byte $FF

.segment "RODATA"
CorScroll:
.repeat 256, V
    .if V = 0
        .word $3C1F
    .else
        .word ((V & 15) * 2) + ((V >> 4) * 64) + $1000
    .endif
.endrepeat
.segment "CODE"

.segment "RODATA"
Bits19:
    .byte 0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4
    .byte 1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5
    .byte 1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7
    .byte 1,2,2,3,2,3,3,4,2,3,3,4,3,4,4,5
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7
    .byte 2,3,3,4,3,4,4,5,3,4,4,5,4,5,5,6
    .byte 3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7
    .byte 3,4,4,5,4,5,5,6,4,5,5,6,5,6,6,7
    .byte 4,5,5,6,5,6,6,7,5,6,6,7,6,7,7,8
.segment "CODE"

.segment "RODATA"
Mask23:
    .repeat 256,I
    .byte 1 << (I & 7)
    .endrepeat
.segment "CODE"
