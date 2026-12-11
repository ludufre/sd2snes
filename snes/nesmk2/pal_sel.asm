; pal_sel.asm -- GERADO por roteiros/gera_player_pc.py (nao editar).  SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
; PALETA NO CORE (0 calculada, 1 TV, 2 RGB): registro 2 do core + tabela da WRAM; L+R+Esquerda+Y ($4230) troca.  Ver o cabecalho do gerador.
; The palette notice in the menu language (PALNAMES block written by the firmware, OsdBuild) is an edit made here, after the generator.
; FONTE: SNESdev wiki (DMA registers; WMADD $2181-$2183 / WMDATA $2180; CGADD/CGDATA).
PSEL    = $4E               ; (pagina direta) paleta: 0 calculada, 1 TV, 2 RGB
OSDK    = $0F96             ; aviso da paleta: 0..3 = limpando o mapa (7 linhas por quadro), 4 = escrever o texto, 5 = na tela
OSDMAP  = $3800             ; VRAM (palavras): mapa do BG3 so' do aviso, 32x32 ($3800-$3BFF: ninguem mais escreve ai)
OSDROW  = 24                ; linha de tiles do texto (linhas 192-199 da tela)
OSDLN   = $3400             ; WRAM $7E:3400-$34BF: as 3 linhas do aviso (32 palavras do mapa cada, paleta 0/1/2), montadas no boot (OsdBuild)
PNM     = $00FEA0

PalPtr: dw PalEmph, PalTV, PalRGB

PcBoot:                     ; boot, logo depois do 'run' (dentro da espera do core pronto): a paleta que o firmware deixou ($00:FF09 = $C0 + paleta) ou RGB
        jsr OsdBuild
        lda.l $00FF09
        and.b #$FC
        cmp.b #$C0
        bne .rgb
        lda.l $00FF09
        and.b #$03
        cmp.b #$03
        bcc PalSet
.rgb:   lda.b #$02              ; sem escolha salva (ou firmware antigo): RGB
PalSet:                     ; A = paleta (0..2): registro 2 do core e a tabela dela na WRAM $7E:3000 (1 KB, DMA canal 0, ROM -> WMDATA)
        sta.b PSEL
        sta.w WIN+2
        ldx.w #$3000
        stx.w $2181
        stz.w $2183             ; banco $7E
        stz.w $4300
        lda.b #$80
        sta.w $4301             ; $2180
        rep #$20
        lda.b PSEL
        and.w #$0003
        asl
        tax
        lda.l PalPtr,x
        sta.w $4302
        lda.w #$0400
        sta.w $4305
        sep #$20
        lda.b #PalEmph>>16
        sta.w $4304
        lda.b #$01
        sta.w $420B
        rts
PalNext:                    ; IRQ (combo): proxima paleta (RGB -> calculada -> TV -> RGB) e o aviso com o nome dela
        lda.b PSEL
        inc
        cmp.b #$03
        bcc .s
        lda.b #$00
.s:     jsr PalSet
        lda.b #$80              ; NOTE bit 7 = aviso da paleta (o aviso PAL usa 1..120); o IRQ ja' testa o NOTE em todo quadro
        sta.b NOTE
        stz.w OSDK
        rts

if !PADTST != 0
PadTst: lda.b IRQC
        cmp.b #$02
        bcs .n
        lda.b #$30
        sta.b JL
        lda.b #$42
        sta.b JH
.n:     rts
endif
; OsdIrq (IRQ, no ponto do TM, dentro do vblank; so' com NOTE bit 7): aviso "PALETA: ..." por cima do jogo.
; O BG3 vai so' para a SUBTELA ($212D) e a matematica de cor SOMA a subtela ao BG1, BG2, OBJ (paletas 4-7) e fundo ($2130 = $02, $2131 = $33): onde a
; fonte e' transparente a subtela e' a cor fixa preta ($2132 = $E0) e soma 0 (a imagem fica igual); nas letras soma branco = branco.
; FONTE: SNESdev wiki (TS $212D, CGWSEL $2130, CGADSUB $2131, COLDATA $2132, BG3SC $2109, VMAIN $2115; sprites das paletas 0-3 nao entram na soma).
; A 8 bits, X 16 bits.  Tudo o que escreve na VRAM passa pelo VOk.
OsdIrq: lda.w OSDK
        cmp.b #$05
        bcc .nshow
        jmp .show
.nshow: cmp.b #$04
        beq .text
        lda.b #236-200          ; limpeza: 7 linhas do mapa (448 B, ~2,6 linhas de vblank) so' se terminar bem antes da OAM
        jsr VOk
        bcc .r
        rep #$20
        lda.w OSDK
        and.w #$00FF
        asl
        tax
        lda.l OsdOff,x          ; k * 7 * 32
        clc
        adc.w #OSDMAP
        sta.w $2116
        lda.w #OsdClr
        sta.w $4302
        lda.w #448
        sta.w $4305
        sep #$20
        jsr .dma
        inc.w OSDK
.r:     rts
.text:  lda.b #245-200
        jsr VOk
        bcc .r
        rep #$20
        lda.w #OSDMAP+OSDROW*32
        sta.w $2116
        lda.b PSEL
        and.w #$0003
        xba
        lsr
        lsr                     ; * 64
        clc
        adc.w #OSDLN
        sta.w $4302
        lda.w #64
        sta.w $4305
        sep #$20
        lda.b #$7E
        jsr .dmab
        lda.b #OSDMAP>>8
        sta.w $2109             ; BG3: o mapa do aviso, 32x32
        lda.b #$04
        sta.w $212D             ; subtela: so' o BG3
        lda.b #$E0
        sta.w $2132             ; cor fixa preta (fundo da subtela)
        lda.b #$02
        sta.w $2130             ; soma a subtela
        lda.b #$33
        sta.w $2131             ; em BG1, BG2, OBJ e fundo
        lda.b #$05
        sta.w OSDK
        lda.b #$80+120          ; 2 s a 60 quadros/s
        sta.b NOTE
        rts
.show:  dec.b NOTE
        lda.b NOTE
        cmp.b #$80
        bne .r
        stz.w $2131             ; fim: tudo como no boot
        stz.w $2130
        stz.w $212D
        lda.b #$1C
        sta.w $2109
        stz.b NOTE
        rts
.dma:   lda.b #OsdClr>>16
.dmab:  sta.w $4304
        lda.b #$80
        sta.w $2115             ; incrementa depois do byte alto (o valor de sempre)
        lda.b #$01
        sta.w $4300             ; 2 registros ($2118/$2119)
        lda.b #$18
        sta.w $4301
        lda.b #$01
        sta.w $420B
        rts
OsdOff: dw 0*224, 1*224, 2*224, 3*224

OsdBuild:
        phb
        phk
        plb
        lda.l PNM
        cmp.b #'P'
        bne .emb
        lda.l PNM+1
        cmp.b #'N'
        bne .emb
        lda.l PNM+2
        cmp.b #'M'
        bne .emb
        lda.l PNM+3
        cmp.b #'1'
        bne .emb
        rep #$20
        ldx.w #$0000
        lda.w #$0100
.fill:  sta.l $7E0000+OSDLN,x
        inx
        inx
        cpx.w #192
        bne .fill
        sep #$20
        ldx.w #0
        ldy.w #0
        jsr OsdLine
        ldx.w #28
        ldy.w #64
        jsr OsdLine
        ldx.w #56
        ldy.w #128
        jsr OsdLine
        plb
        rts
.emb:   ldx.w #$0000
.cp:    lda.l OsdTx,x
        sta.l $7E0000+OSDLN,x
        inx
        cpx.w #192
        bne .cp
        plb
        rts

; OsdLine: X = texto (offset a partir de PNM+4), Y = linha (offset em bytes a partir de OSDLN).  A 8 bits, X/Y 16 bits.
OsdLine:
        phy
        phx
        ldy.w #$0000
.len:   lda.l PNM+4,x
        beq .lend
        iny
        inx
        cpy.w #27
        bne .len
.lend:  phy
        rep #$20
        lda.w #32
        sec
        sbc $01,s
        and.w #$FFFE
        clc
        adc $05,s
        tax
        lda $03,s
        tay
        sep #$20
.put:   lda $01,s
        beq .done
        dec
        sta $01,s
        lda.w PNM+4,y
        cmp.b #$61
        bcc .nolc
        cmp.b #$7B
        bcs .nolc
        sbc.b #$1F
.nolc:  cmp.b #$20
        bcc .sp
        cmp.b #$60
        bcc .ok
.sp:    lda.b #$20
.ok:    sec
        sbc.b #$20
        sta.l $7E0000+OSDLN,x
        lda.b #$01
        sta.l $7E0000+OSDLN+1,x
        inx
        inx
        iny
        bra .put
.done:  ply
        plx
        ply
        rts
        incsrc "pal_osd.inc"
        incsrc "pal_tabs.inc"
