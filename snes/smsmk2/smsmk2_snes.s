; SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
;
; smsmk2_snes.s -- player do Master System do Mk.II no SNES (painel de teste + game.s; 65816, ca65), escrito do zero.  Ainda sem tradutor de imagem: so liga a
;   Z80 do nucleo, passa os controles e mostra o que o programa de teste publica na VRAM do SMS.
;   - Na partida le o bloco do firmware em $00:FF00 ("SMS1" + tamanho da ROM, posto pelo gancho do Mk.II) e programa a
;     janela do nucleo ($2020-$202F): mascara de bancos ($2023), base da ROM na PSRAM = 300000h ($2024 = $30), run.
;   - A cada quadro: controle 1 e 2 -> portas DCh/DDh ($2021/$2022); le o bloco de 64 bytes da VRAM do SMS em 3F00h pela
;     janela (indice $2025/$2026, dado $2027, que anda sozinho); monta o texto; o NMI copia o texto para a VRAM do SNES
;     por DMA (so no vblank).
;   - A cada segundo: confere a CRAM do SMS (padrao pela paridade que o programa publica), o ritmo de quadros do SMS
;     (58 a 61 por segundo) e o eco dos controles.
;   - L+R+Select+X: volta ao menu; L+R+Start+Select: reinicia o jogo (comandos $81/$80 do firmware em $2A00).
; Tela: OK ou ERRO por teste com o codigo, voltas, total de erros e tempo.
;
; M3 (este painel + game.s): com a Z80 ainda parada, le pela janela os 16 bytes da ROM em 0040h; se
;   for a assinatura do nosso teste ("STORMSMS-TESTE-1"), segue o painel acima; qualquer outra ROM vai para a imagem do
;   jogo (game.s).  A CRAM crua mudou de indice: 8800h.

.p816
.smart +

WIN     = $2020
BUF     = $0800             ; texto: 32 x 28 palavras (mapa do BG1)
BLK     = $0100             ; copia do bloco do SMS (64 bytes)
CRAMS   = $0140             ; copia da CRAM do SMS (32 bytes)
; pagina direta
QUAD    = $00               ; quadros do SNES (16)
NMIF    = $02
TMP     = $04
CNT     = $06
COR     = $08               ; atributo do texto (paleta << 10)
JOY1    = $0A
JOY2    = $0C
DCW     = $0E               ; portas mandadas
DDW     = $0F
ESTAV   = $10               ; quadros desde a ultima mudanca dos controles (16)
ERRC    = $12               ; erros vistos pelo player: CRAM, ritmo, eco (16 cada)
ERRR    = $14
ERRF    = $16
FQ0     = $18               ; quadros do SMS no ultimo segundo (16)
QS      = $1A               ; quadros do SMS no ultimo segundo
SEG     = $1C               ; segundos (16)
SUB     = $1E               ; quadros do SNES no segundo
TOT     = $20
MASK    = $22
PRONTO  = $23
PAR1    = $24
RQ1     = $25               ; 1 = ja tem uma medida de ritmo
VOLT0   = $26               ; voltas no ultimo segundo
PARADO  = $28               ; segundos sem volta nova (16)
CFGOK   = $2A
TRBC    = $30               ; turbo: quadros ate a proxima troca de fase
TRBP    = $31               ; turbo: fase (1 = apertado, 0 = solto)
IGR     = $32               ; combo segurado desde o reset (16)
; ---- TURBO (como no NES): SNES X = turbo do botao 2 (A), SNES Y = turbo do botao 1 (B), nos dois controles.
; A fase troca a cada TURBO_HALF quadros: 2 -> 2 apertado + 2 solto = 15 toques/s a 60 quadros/s.  Mude so esta constante.
TURBO_HALF = 2

.macro POS col, lin
    ldx #((lin) * 32 + (col)) * 2
.endmacro
.macro TXT col, lin, str
    POS col, lin
    ldy #str
    jsr PrintS
.endmacro
.macro PAL n
    lda #((n) << 10)
    sta COR
.endmacro

.segment "CODE"
Reset:
    sei
    clc
    xce
    rep #$10
    sep #$20
    ldx #$1FFF
    txs
    phk
    plb
    pea $0000
    pld
    lda #$8F
    sta $2100
    stz $4200
    stz $420B
    stz $420C
    jsr SmsAudio
    ; zera $0000-$0FFF
    rep #$20
    ldx #0
@z: stz $0000,x
    inx
    inx
    cpx #$1000
    bne @z
    inc IGR
    sep #$20
    ; video: modo 0, BG1 com mapa em $0800 palavras e tiles em $0000
    stz $2101
    stz $2105
    lda #$08
    sta $2107
    stz $210B
    stz $210D
    stz $210D
    lda #$FF
    sta $210E
    sta $210E
    lda #$01
    sta $212C
    stz $212D
    stz $2130
    stz $2131
    stz $2133
    lda #$80
    sta $2115
    ; VRAM toda em 0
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
    ; fonte (64 caracteres x 16 bytes) em $0000
    stz $2116
    stz $2117
    lda #$01
    sta $4300
    ldx #Fonte
    stx $4302
    stz $4304
    ldx #64 * 16
    stx $4305
    lda #$01
    sta $420B
    ; paletas: fundo azul escuro, texto branco / vermelho / verde / amarelo
    stz $2121
    ldx #0
@p: lda Paletas,x
    sta $2122
    inx
    cpx #32
    bne @p
    ; bloco do firmware: "SMS1" e o tamanho da ROM
    rep #$20
    lda $FF00
    cmp #'S' | ('M' << 8)
    bne @semcfg
    lda $FF02
    cmp #'S' | ('1' << 8)
    bne @semcfg
    lda $FF05               ; bits 8-23 do tamanho
    lsr
    lsr
    lsr
    lsr
    lsr
    lsr                     ; bancos de 16 KB
    beq @semcfg
    dec
    sta TMP                 ; mascara = proxima potencia de 2 - 1
    lsr
    ora TMP
    sta TMP
    lsr
    lsr
    ora TMP
    sta TMP
    lsr
    lsr
    lsr
    lsr
    ora TMP
    sep #$20
    sta MASK
    lda #1
    sta CFGOK
    lda MASK
    sta WIN + 3
    lda #$30
    sta WIN + 4
    jsr Assina              ; M3: so o nosso teste fica no painel
    bcs @teste
    jmp JogoIni
@teste:
    lda #$FF
    sta DCW
    sta DDW
    sta WIN + 1
    sta WIN + 2
    lda #$01
    sta WIN                 ; run: a Z80 sai do reset
@semcfg:
    sep #$20
    jsr Fixos
    jsr Monta
    jsr Nmi_dma
    lda #$81
    sta $4200               ; NMI e leitura automatica dos controles
    lda #$0F
    sta $2100

Laco:
    stz NMIF
@w: lda NMIF
    beq @w
    lda CFGOK
    bne @ok
    jmp Laco
@ok:
    jsr Controles
    jsr LeBloco
    rep #$20
    inc ESTAV
    inc SUB
    lda SUB
    cmp #60
    sep #$20
    bcc @fim
    rep #$20
    stz SUB
    inc SEG
    sep #$20
    jsr PorSegundo
@fim:
    jsr Monta
    lda #1
    sta PRONTO
    jmp Laco

; ---- controles: SNES -> portas do SMS (ativo em 0).  DC: cima baixo esq dir B1 B2 (controle 1), cima baixo (2);
;      DD: esq dir B1 B2 (controle 2).  B = botao 1, A = botao 2.
Controles:
@j: lda $4212
    and #$01
    bne @j
    rep #$20
    lda $4218
    sta JOY1
    lda $421A
    sta JOY2
    lda JOY1
    ldx #$0080
    cmp #$3030
    beq @cmb
    inx
    cmp #$2070
    beq @cmb
    stz IGR
    bra @nm
@cmb:
    lda IGR
    bne @segurado
    sep #$20
    lda #$8F
    sta $2100
    stz $4200
    stz $420C
    txa
    sta $2A00
@pr: bra @pr
@segurado:
.a16
    stz JOY1
@nm:
.a16
    ; turbo: so ACRESCENTA o botao na fase apertada (o botao normal tem prioridade); L e R nao entram
    lda JOY1
    and #$0030
    cmp #$0030
    beq @tparado
    lda JOY1
    ora JOY2
    and #$4040              ; X (bit 6) ou Y (bit 14) em algum controle?
    beq @tparado
    sep #$20
    lda $FFF3
    beq @tapl
    dec TRBC
    bne @tfase
    lda #TURBO_HALF
    sta TRBC
    lda TRBP
    eor #$01
    sta TRBP
@tfase:
    lda TRBP
    beq @tfim               ; fase solta
@tapl:
    rep #$20
    lda JOY1                ; X (bit 6) -> A (bit 7), Y (bit 14) -> B (bit 15): um ASL leva os dois
    and #$4040
    asl
    ora JOY1
    sta JOY1
    lda JOY2
    and #$4040
    asl
    ora JOY2
    sta JOY2
    bra @tfim
@tparado:
.a16
    sep #$20
    lda #TURBO_HALF + 1     ; rearma: o proximo aperto comeca na fase apertada, com TURBO_HALF quadros inteiros
    sta TRBC
    lda #$01
    sta TRBP
@tfim:
.a16
    sep #$20
    lda JOY1 + 1            ; B Y Sel St Cima Baixo Esq Dir
    jsr Dir4                ; -> bits 0-3: cima baixo esq dir
    sta TMP
    lda JOY1 + 1
    and #$80                ; B -> bit 4
    lsr
    lsr
    lsr
    ora TMP
    sta TMP
    lda JOY1
    and #$80                ; A -> bit 5
    lsr
    lsr
    ora TMP
    sta TMP
    lda JOY2 + 1
    jsr Dir4
    sta TMP + 1
    and #$03                ; cima/baixo do 2 -> bits 6-7
    asl
    asl
    asl
    asl
    asl
    asl
    ora TMP
    eor #$FF
    cmp DCW
    beq @s1
    sta DCW
    stz ESTAV
    stz ESTAV + 1
@s1:
    lda TMP + 1             ; esq/dir do 2 -> bits 0-1, B1/B2 do 2 -> bits 2-3
    lsr
    lsr
    and #$03
    sta TMP
    lda JOY2 + 1
    and #$80
    lsr
    lsr
    lsr
    lsr
    lsr
    ora TMP
    sta TMP
    lda JOY2
    and #$80
    lsr
    lsr
    lsr
    lsr
    ora TMP
    eor #$3F
    cmp DDW
    beq @s2
    sta DDW
    stz ESTAV
    stz ESTAV + 1
@s2:
    lda DCW
    sta WIN + 1
    lda DDW
    sta WIN + 2
    rts
; A = byte alto do controle -> bits 0-3 = cima baixo esq dir
Dir4:
    and #$0F
    xba
    lda #0
    xba                     ; byte alto de C = 0 antes do TAX (indice de 16 bits)
    tax
    lda TabDir,x
    rts

; ---- bloco de 64 bytes da VRAM do SMS (3F00h) pela janela
LeBloco:
    stz WIN + 5
    lda #$3F
    sta WIN + 6
    ldx #0
@l: lda WIN + 7
    sta BLK,x
    inx
    cpx #64
    bne @l
    rts

; ---- uma vez por segundo: CRAM, ritmo, eco, progresso
PorSegundo:
    ; CRAM: paridade, 32 cores, paridade de novo; so compara se a paridade nao mudou no meio
    lda BLK + $1A
    sta PAR1
    stz WIN + 5
    lda #$88                ; CRAM crua: 8800h (M3)
    sta WIN + 6
    ldx #0
@c: lda WIN + 7
    sta CRAMS,x
    inx
    cpx #32
    bne @c
    jsr LeBloco
    lda BLK + $1A
    cmp PAR1
    bne @rit
    lda PAR1                ; FFh: a CRAM ainda nao foi escrita ou esta sendo reescrita: nao confere
    cmp #$FF
    beq @rit
    lda PAR1                ; deslocamento: 3, ou 3 + 15h na paridade 1
    beq @p0
    lda #$15
@p0: clc
    adc #3
    sta CNT
    ldx #0
@cc: txa                    ; esperado = (7i + 3 + 15h * paridade) & 3Fh
    asl
    asl
    asl
    sta TMP
    txa
    eor #$FF
    sec
    adc TMP
    clc
    adc CNT
    and #$3F
    cmp CRAMS,x
    bne @cerr
    inx
    cpx #32
    bne @cc
    bra @rit
@cerr:
    rep #$20
    inc ERRC
    sep #$20
@rit:
    ; ritmo: quadros do SMS no segundo (o SNES roda a 60,1 Hz e o SMS a 59,9 Hz)
    rep #$20
    lda BLK + $12
    sec
    sbc FQ0
    sta QS
    lda BLK + $12
    sta FQ0
    sep #$20
    lda RQ1
    beq @r1
    rep #$20
    lda QS
    cmp #58
    bcc @rerr
    cmp #62
    bcc @eco
@rerr:
    inc ERRR
    bra @eco
@r1:
.a8
    lda #1
    sta RQ1
@eco:
    ; eco: controles parados ha 10+ quadros e o bloco mostrando outra coisa
    rep #$20
    lda ESTAV
    cmp #10
    sep #$20
    bcc @prog
    lda BLK + $16
    cmp DCW
    bne @ferr
    lda BLK + $17
    and #$3F
    cmp DDW
    beq @prog
@ferr:
.a8
    rep #$20
    inc ERRF
    sep #$20
@prog:
.a8
    rep #$20
    lda BLK + 4
    cmp VOLT0
    beq @par
    sta VOLT0
    stz PARADO
    sep #$20
    rts
@par:
    inc PARADO
    sep #$20
    rts

; ---- texto fixo
Fixos:
    rep #$20
    PAL 3
    TXT 2, 1, S_Tit
    PAL 0
    TXT 2, 3, S_Volt
    TXT 2, 4, S_Erros
    TXT 17, 3, S_Tempo
    TXT 2, 6, S_A
    TXT 2, 7, S_B
    TXT 2, 8, S_C
    TXT 2, 9, S_C2
    TXT 2, 10, S_D
    TXT 2, 11, S_E
    TXT 2, 12, S_E2
    TXT 2, 13, S_F
    TXT 2, 14, S_G
    TXT 2, 16, S_Curso
    TXT 2, 17, S_Soma
    TXT 2, 18, S_Lin
    TXT 2, 19, S_Port
    PAL 3
    TXT 2, 25, S_Menu
    PAL 0
    lda CFGOK
    and #$00FF
    bne @r
    PAL 1
    TXT 2, 22, S_SemCfg
@r: sep #$20
    rts

; ---- texto variavel
Monta:
    rep #$20
    PAL 0
    lda BLK + 4
    POS 9, 3
    jsr Dec5
    jsr Total
    lda TOT
    POS 9, 4
    jsr Dec5
    ; tempo mmm:ss
    lda SEG
    sta TMP
    stz CNT
@m: lda TMP
    cmp #60
    bcc @mf
    sbc #60
    sta TMP
    inc CNT
    bra @m
@mf: lda TMP                ; segundos (o DecN usa TMP)
    pha
    lda CNT
    POS 23, 3
    jsr Dec3
    lda #(':' - $20)
    sta BUF + (3 * 32 + 26) * 2
    pla
    POS 27, 3
    jsr Dec2
    ; testes do programa: n (baixo) e codigo (alto) no bloco, 08 + 2t
    lda BLK + 8
    POS 13, 6
    jsr EstadoZ
    lda BLK + 10
    POS 13, 7
    jsr EstadoZ
    lda BLK + 12
    POS 13, 8
    jsr EstadoZ
    lda BLK + 14
    POS 13, 10
    jsr EstadoZ
    lda BLK + 16
    POS 13, 11
    jsr EstadoZ
    lda ERRC
    POS 13, 9
    jsr EstadoP
    lda ERRR
    POS 13, 12
    jsr EstadoP
    PAL 0
    TXT 25, 12, S_QS
    lda ERRF
    POS 13, 13
    jsr EstadoP
    PAL 0
    lda QS
    POS 29, 12
    jsr Dec2
    lda BLK + $18
    and #$00FF
    POS 18, 14
    jsr Dec2
    ; em curso, bancos, soma, linhas, portas
    lda BLK + $19
    and #$00FF
    sec
    sbc #$40                ; 'a'-'e' -> 'A'-'E' (a fonte nao tem minusculas)
    ora COR
    sta BUF + (16 * 32 + 12) * 2
    lda BLK + $21
    and #$00FF
    POS 21, 16
    jsr Dec2
    lda BLK + $1D
    POS 9, 17
    jsr Hex4
    lda BLK + $1F
    POS 16, 17
    jsr Hex4
    lda BLK + $1B
    POS 19, 18
    jsr Dec5
    lda BLK + $16
    POS 5, 19
    jsr Hex2
    lda BLK + $17
    POS 11, 19
    jsr Hex2
    lda DCW
    POS 20, 19
    jsr Hex2
    lda DDW
    POS 23, 19
    jsr Hex2
    ; avisos
    PAL 1
    lda BLK
    cmp #'S' | ('T' << 8)
    bne @sr
    lda BLK + 2
    cmp #'M' | ('2' << 8)
    bne @sr
    lda PARADO
    cmp #10
    bcs @pd
    PAL 0
    TXT 2, 23, S_Branco
    sep #$20
    rts
@sr:
.a16
    TXT 2, 23, S_SemResp
    sep #$20
    rts
@pd:
.a16
    TXT 2, 23, S_Parado
    sep #$20
    rts

; total = erros do programa + do player
Total:
.a16
    lda BLK + 6
    clc
    adc ERRC
    clc
    adc ERRR
    clc
    adc ERRF
    sta TOT
    rts

; A (16) = n (baixo) e codigo (alto), X = posicao: "OK" verde ou "ERRO cc N ddd" vermelho
EstadoZ:
.a16
    sta TMP
    and #$00FF
    bne @e
    PAL 2
    ldy #S_Ok
    jmp PrintS
@e: PAL 1
    ldy #S_Erro
    jsr PrintS
    lda TMP + 1
    jsr Hex2
    inx
    inx
    lda #('N' - $20)
    ora COR
    sta BUF,x
    inx
    inx
    lda TMP
    and #$00FF
    jmp Dec3
; A (16) = erros vistos pelo player
EstadoP:
.a16
    cmp #0
    bne @e
    PAL 2
    ldy #S_Ok
    jmp PrintS
@e: sta TMP
    PAL 1
    ldy #S_Erro
    jsr PrintS
    lda #('N' - $20)
    ora COR
    sta BUF,x
    inx
    inx
    lda TMP
    jmp Dec5

; ---- impressao (a16 i16): X = posicao no BUF (bytes), COR = atributo
PrintS:                     ; Y = texto terminado em 0
    sep #$20
    lda a:$0000,y
    beq @f
    rep #$20
    and #$00FF
    sec
    sbc #$20
    ora COR
    sta BUF,x
    inx
    inx
    iny
    bra PrintS
@f: rep #$20
    rts
Dec5:
    ldy #0
    bra DecN
Dec3:
    ldy #4
    bra DecN
Dec2:
    ldy #6
DecN:                       ; A = valor; digitos a partir de PotTab,y
    sta TMP
@d: stz CNT
@s: lda TMP
    sec
    sbc PotTab,y
    bcc @f
    sta TMP
    inc CNT
    bra @s
@f: lda CNT
    clc
    adc #('0' - $20)
    ora COR
    sta BUF,x
    inx
    inx
    iny
    iny
    cpy #10
    bne @d
    rts
Hex4:
    pha
    xba
    jsr Hex2
    pla
Hex2:                       ; A (baixo) -> 2 digitos
    pha
    and #$00F0
    lsr
    lsr
    lsr
    lsr
    jsr @n
    pla
    and #$000F
@n: tay
    lda HexTab,y
    and #$00FF
    sec
    sbc #$20
    ora COR
    sta BUF,x
    inx
    inx
    rts

; ---- NMI: texto para a VRAM (so no vblank)
Nmi:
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
    lda PRONTO
    beq @f
    jsr Nmi_dma
    stz PRONTO
@f: rep #$20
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
Nmi_dma:
    rep #$10
    sep #$20
    ldx #$0800
    stx $2116
    lda #$01
    sta $4300
    lda #$18
    sta $4301
    ldx #BUF
    stx $4302
    stz $4304
    ldx #32 * 28 * 2
    stx $4305
    lda #$01
    sta $420B
    rts
Dummy:
    rti

    .include "game.s"

.include "audio.inc"
.segment "RODATA"
Assin:  .byte "STORMSMS-TESTE-1"
BitTab: .byte $01, $02, $04, $08, $10, $20, $40, $80
TabTM:  .byte 16, $00, 127, $11, 65, $11, 2, $00, $8E
    .repeat 14
    .byte 0
    .endrepeat
    .byte 0
TabTMEnd:
    .assert TabTMEnd-TabTM <= $20, error, "TM overlaps CG"

.ifdef DIAG_BORDAS
TabCG:  .byte 16,0,0,0,0, 127,0,0,0,0, 65,0,0,0,0, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 2,0,0,$1F,$02, 0
.else
TabCG:  .byte 16,0,0,0,0, 127,0,0,0,0, 65,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 2,0,0,0,0, 0
.endif
Zero:   .byte 0
PotTab: .word 10000, 1000, 100, 10, 1
HexTab: .byte "0123456789ABCDEF"
; nibble alto do controle (Cima Baixo Esq Dir = bits 3 2 1 0) -> bits 0-3 do SMS (cima baixo esq dir)
TabDir: .byte $00, $08, $04, $0C, $02, $0A, $06, $0E, $01, $09, $05, $0D, $03, $0B, $07, $0F
Paletas:
    .word $2C00, $7FFF, $0000, $0000     ; 0: fundo azul escuro, branco
    .word $0000, $001F, $0000, $0000     ; 1: vermelho
    .word $0000, $03E0, $0000, $0000     ; 2: verde
    .word $0000, $03FF, $0000, $0000     ; 3: amarelo
    .word 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
S_Tit:    .byte "STORMSMS - TESTE M2 DO CONSOLE", 0
S_Volt:   .byte "VOLTAS", 0
S_Erros:  .byte "ERROS", 0
S_Tempo:  .byte "TEMPO", 0
S_A:      .byte "A ROM", 0
S_B:      .byte "B WRAM", 0
S_C:      .byte "C VRAM", 0
S_C2:     .byte "  CRAM", 0
S_D:      .byte "D Z80", 0
S_E:      .byte "E IRQ", 0
S_E2:     .byte "  RITMO", 0
S_QS:     .byte "Q/S", 0
S_F:      .byte "F CONTROLE", 0
S_G:      .byte "G PSG      NOTA", 0
S_Curso:  .byte "EM CURSO:   BANCOS", 0
S_Soma:   .byte "SOMA D      /", 0
S_Lin:    .byte "LINHAS NA JANELA", 0
S_Port:   .byte "DC    DD    MANDA   /", 0
S_Menu:   .byte "L+R+SELECT+X: VOLTA AO MENU", 0
S_SemCfg: .byte "SEM O BLOCO SMS1 DO FIRMWARE", 0
S_SemResp: .byte "NUCLEO NAO RESPONDE    ", 0
S_Parado: .byte "PROGRAMA PARADO        ", 0
S_Branco: .byte "                       ", 0
S_Ok:     .byte "OK          ", 0
S_Erro:   .byte "ERRO ", 0
    .include "font.inc"

.segment "CFG"              ; $FF00: bloco que o firmware escreve ("SMS1" + tamanho); fica em 0 na imagem
    .res 16, 0

.segment "HEADER"           ; $FFC0
    .byte "STORMSMS M3          "   ; 21 bytes
    .byte $20               ; LoROM, lento
    .byte $00               ; so ROM
    .byte $05               ; 32 KB
    .byte $00               ; sem SRAM
    .byte $01               ; NTSC
    .byte $00
    .byte $00               ; versao
    .word $FFFF, $0000      ; complemento / soma: fix_snes_checksum.py
    .res 4, 0

.segment "VECTORS"          ; $FFE4
    .word Dummy, Dummy, Dummy, NmiG, 0, Dummy       ; nativo: COP BRK ABORT NMI - IRQ
    .word 0
    .byte $54, $01
    .word Dummy, 0, Dummy, Dummy, Reset, Dummy      ; emulacao: COP - ABORT NMI RESET IRQ
