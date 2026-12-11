; cache.asm -- CACHE DE BANCOS DE CHR do player do NES (r6).  SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
; Escrito para este projeto.  Ativo so' quando o core publica trechos de bancos (cabecalho do buffer, palavra 7 != 0: cores m1k/ck/m3k com CK_EN).
;
; O core converteu o CHR-ROM inteiro no boot para a PSRAM: fundo 2bpp em $100000 + 1024*b (b = banco de 1 KB) e sprites 4bpp em $180000 + 2048*b.
; A cada quadro o core grava ate' 8 TRECHOS em +$1C00 do buffer (16 B cada): byte 0 = linha NES inicial, byte 1 = {8x16, tabela dos sprites, tabela do fundo},
; bytes 2..9 = bancos de 1 KB das janelas $0000..$1C00 do PPU.
; VRAM (palavras): fundo em 4 POSICOES de 4 KB ($0000/$1000/$2000/$3000; $210B = posicao), sprites em 2 PARES ($4000+$5000 e $6000+$7000;
; OBJSEL = 2 ou 3, intervalo 0: a tabela 1 do NES (8x16, bit de nome) fica em +$1000).  Composto de fundo = os 4 bancos de 1 KB de uma tabela do NES;
; composto de sprites = tabelas 0 e 1 (8x16) ou so' a tabela usada (8x8, metade baixa do par).
; Regra: o quadro novo so' e' exibido quando TODOS os compostos que ele usa estao na VRAM; senao o player SEGURA o quadro exibido (nao copia mapa, OAM, paletas
; nem troca o buffer travado) e usa o vblank para carregar o que falta, em pedacos de 1 KB (fundo) / 2 KB (sprites), sem tocar nas posicoes do quadro exibido.
; Convencao: A de 8 bits e X/Y de 16 bits na entrada e na saida; contas de indice com A em 16 bits (TAX/TAY copiam os 16 bits do acumulador).

CBT     = $0300         ; fundo: 4 posicoes x 4 bytes de banco (etiqueta)
CBV     = $0310         ; fundo: 1 = posicao valida (4 bytes)
COT     = $0320         ; sprites: 2 pares x 8 bytes (8x8: bancos da tabela + $FF x4)
COV     = $0330         ; sprites: 1 = par valido (2 bytes)
CUBG    = $0334         ; mascara das posicoes de fundo usadas pelo quadro exibido
CUOB    = $0335         ; mascara dos pares de sprites usados pelo quadro exibido
NDBG    = $0336         ; mascara das posicoes de fundo pedidas pelo quadro candidato
NDOB    = $0337
LDK     = $0338         ; carga em andamento: 0 = nenhuma; senao (proximo pedaco + 1)
LDKIND  = $0339         ; 0 = fundo, 1 = sprites
LDPOS   = $033A         ; posicao (fundo 0..3) ou par (sprites 0..1)
LDN     = $033B         ; pedacos da carga (fundo 4; sprites 4 ou 8)
LDTAG   = $0340         ; 8 bytes de banco da carga
SEGN    = $0348         ; trechos do quadro candidato
SEGL    = $0350         ; 8 x linha NES inicial
SEGF    = $0358         ; 8 x flags
SEGBG   = $0360         ; 8 x posicao de fundo resolvida
SEGOB   = $0368         ; 8 x par de sprites resolvido
SEGB    = $0370         ; 8 x 8 bancos ($0370-$03AF)
KEY     = $03B0         ; chave procurada (8 bytes)
RRBG    = $03B8         ; rodizio de vitimas
RROB    = $03B9
CI      = $03BA         ; indice do trecho (2 bytes)
CMODE   = $03BC         ; 1 = o quadro exibido veio de um core com cache
CT0     = $03BD
CT1     = $03BE
RCUR    = $03C0         ; BuildRuns: linha SNES corrente
REND    = $03C1         ;            fim do trecho
RLEFT   = $03C2         ;            linhas restantes
RVAL    = $03C3         ;            valor
RCNT    = $03C4         ;            linhas da entrada
ROFS    = $03C5         ;            desvio (0 fundo, 1 sprites)
RTAB    = $03C6         ;            endereco da tabela de valores (2 bytes)
OLDT    = $03C8         ; etiqueta anterior da posicao que esta' sendo recarregada (8 bytes): pedacos iguais nao sao copiados
OLDV    = $03D8         ; 1 = OLDT valida
MISSI   = $03DB         ; 1o trecho cujo composto falta
MISSK   = $03DC         ; 0 = fundo, 1 = sprites
SEGOBU  = $03DA         ; trechos cujos sprites NAO foram resolvidos (sem sprite visivel nas linhas deles; bit i = trecho i)
SROW    = $03E0         ; 30 faixas de 8 linhas NES: 1 = algum sprite visivel nela (SprRows)
; conjunto CONFIRMADO (o IRQ so' le' este): copia de SEGN..SEGB+63 ($0348-$03AF) em $0400-$0467 e de SEGOBU em $0468
COFS    = $00B8
C_SEGN  = SEGN+COFS
C_SEGL  = SEGL+COFS
C_SEGF  = SEGF+COFS
C_SEGBG = SEGBG+COFS
C_SEGOB = SEGOB+COFS
C_SEGB  = SEGB+COFS
C_SEGOBU = $0468
HTB2    = $2060         ; WRAM $7E: tabela HDMA direta do $210B (canal 2)
HTB4    = $20A0         ; WRAM $7E: tabela HDMA direta do $2101 (canal 4)

; ---- CacheReset: diretorio vazio ----
CacheReset:
        ldx.w #$0000
.cr:    stz.w CBT,x
        inx
        cpx.w #$00D0
        bne .cr
        jsr PfReset             ; pre-carga: tabela de sucessores e estado
        jmp PgReset

; ---- CacheCheck: A = buffer candidato (0..2).  Saida: carry = 1 -> exibir (trechos em SEG*, posicoes resolvidas em SEGBG/SEGOB; CMODE diz se ha' cache);
;      carry = 0 -> segurar (carga iniciada ou em andamento).  Usa HP (ponteiro longo). ----
CacheCheck:
        jsr BankOf
        sta.b HP+2
        ldx.w #$800E
        stx.b HP
        lda.b [HP]              ; palavra 7 do cabecalho: trechos (bits 3:0), estouro (bit 7)
        and.b #$0F
        bne .cm
        stz.w CMODE             ; core sem cache: caminho antigo
        sec
        rts
.cm:    pha
        lda.b #$01
        sta.w CMODE             ; core com cache
        pla
        cmp.b #$09
        bcc .cn
        lda.b #$08
.cn:    sta.w SEGN
        ; copia os trechos para a WRAM: Y percorre o buffer ($9C00 + 16 i), X o trecho
        ldx.w #$9C00
        stx.b HP
        ldx.w #$0000
.cp:    rep #$20
        txa
        asl
        asl
        asl
        asl
        tay                     ; Y = 16 i
        sep #$20
        lda.b [HP],y
        sta.w SEGL,x
        iny
        lda.b [HP],y
        sta.w SEGF,x
        iny
        stx.w CI
        rep #$20
        txa
        asl
        asl
        asl
        tax                     ; X = 8 i
        sep #$20
        lda.b #$08
        sta.w CT0
.cb:    lda.b [HP],y
        sta.w SEGB,x
        iny
        inx
        dec.w CT0
        bne .cb
        ldx.w CI
        inx
        cpx.w SEGN
        bne .cp                 ; (SEGN e' 1 byte; o byte seguinte e' $03... nao: compara so' 16 bits -> ver SEGN+1 = 0 abaixo)
        ; resolve cada trecho
        stz.w NDBG
        stz.w NDOB
        stz.w SEGOBU
        lda.b #$FF
        sta.w MISSI             ; 1o trecho que falta ($FF = nenhum)
        ; 1a passada: resolve TODOS os trechos (NDBG/NDOB completos: a vitima de uma carga nunca e' uma posicao que o proprio quadro usa)
        ldx.w #$0000
.rs:    stx.w CI
        jsr KeyBg               ; KEY[0..3] = bancos da tabela do fundo deste trecho
        jsr FindBg              ; A = posicao ou $FF
        ldx.w CI
        sta.w SEGBG,x
        cmp.b #$FF
        beq .mbg
        jsr OrNdBg
        bra .ob
.mbg:   jsr SetMiss             ; fundo faltando (MISSK = 0)
.ob:
.obnx:  ldx.w CI
        inx
        cpx.w SEGN
        beq .rsd
        brl .rs
.rsd:   jsr PfLearn             ; pre-carga: compostos de fundo do candidato, troca aprendida (sucessor) e acerto da pre-carga
        jsr ObPrep              ; sprites: paginas (renumera a OAM, planeja cargas); carry = 1 se todas residentes
        lda.b #$00
        rol
        sta.w CT1               ; 1 = sprites prontos
        lda.w MISSI
        cmp.b #$FF
        bne .miss
        lda.w CT1
        lsr                     ; carry = sprites prontos (fundo todo residente)
        rts
.miss:  lda.w LDK
        beq .mst
        lda.w LDPF
        beq .hold               ; uma carga de fundo (normal) ja' em andamento: segura
        stz.w LDK               ; a carga em andamento e' PRE-CARGA (previsao errada): aborta; a posicao dela ja' esta' invalida (CBV = 0 desde o inicio)
        stz.w LDPF
.mst:
        rep #$20
        lda.w MISSI
        and.w #$00FF
        sta.w CI
        sep #$20
        jsr KeyBg
        jsr StartBg
.hold:  clc
        rts

; ---- Aproxima: cada trecho sem composto recebe a posicao/par residente com MAIS bancos iguais (nunca a que esta' sendo carregada) ----
Aproxima:
        ldx.w #$0000
.ap:    stx.w CI
        lda.w SEGBG,x
        cmp.b #$FF
        bne .apo
        jsr KeyBg
        stz.w CT1               ; melhor sobreposicao
        lda.b #$00
        sta.w RVAL              ; melhor posicao
        ldx.w #$0000
.ab:    lda.w LDK
        beq .ab1
        lda.w LDKIND
        bne .ab1
        txa
        cmp.w LDPOS
        beq .abn                ; a posicao em carga esta' pela metade
.ab1:   jsr OvBg
        cmp.w CT1
        bcc .abn
        beq .abn
        sta.w CT1
        txa
        sta.w RVAL
.abn:   inx
        cpx.w #$0004
        bne .ab
        ldx.w CI
        lda.w RVAL
        sta.w SEGBG,x
.apo:   ldx.w CI
        lda.w SEGOB,x
        cmp.b #$FF
        bne .apn
        lda.b #$00              ; par 0, ou 1 se o 0 estiver em carga
        ldy.w LDK
        beq .apo2
        ldy.w LDKIND
        beq .apo2
        ldy.w LDPOS
        bne .apo2
        lda.b #$01
.apo2:  sta.w SEGOB,x
.apn:   ldx.w CI
        inx
        cpx.w SEGN
        bne .ap
        rts

; SetMiss / SetMissK (A = tipo): guarda o 1o trecho que falta
SetMiss:
        lda.b #$00
SetMissK:
        pha
        lda.w MISSI
        cmp.b #$FF
        bne .ja
        lda.w CI
        sta.w MISSI
        pla
        sta.w MISSK
        rts
.ja:    pla
        rts

; KEY[0..3] = bancos da tabela de fundo do trecho CI (flags bit 0); KEY[4..7] = $FF
KeyBg:  ldx.w CI
        lda.w SEGF,x
        and.b #$01
        bra KeyHalf
; KEY = chave dos sprites do trecho CI: 8x16 -> os 8 bancos; 8x8 -> os 4 da tabela (bit 1) + $FF x4
KeyOb:  ldx.w CI
        lda.w SEGF,x
        and.b #$04
        bne .k16
        lda.w SEGF,x
        lsr
        and.b #$01
        bra KeyHalf
.k16:   rep #$20
        lda.w CI
        asl
        asl
        asl
        tax
        lda.w SEGB,x
        sta.w KEY
        lda.w SEGB+2,x
        sta.w KEY+2
        lda.w SEGB+4,x
        sta.w KEY+4
        lda.w SEGB+6,x
        sta.w KEY+6
        sep #$20
        rts
; KeyHalf: A = metade (0/1) -> KEY[0..3] = SEGB[8 CI + 4 metade ..], KEY[4..7] = $FF
KeyHalf:
        rep #$20
        and.w #$0001
        asl
        asl
        sta.w CT0               ; (CT0/CT1: 2 bytes)
        lda.w CI
        asl
        asl
        asl
        clc
        adc.w CT0
        tax
        lda.w SEGB,x
        sta.w KEY
        lda.w SEGB+2,x
        sta.w KEY+2
        lda.w #$FFFF
        sta.w KEY+4
        sta.w KEY+6
        sep #$20
        rts

; FindBg: A = posicao 0..3 valida cuja etiqueta = KEY[0..3], senao $FF
FindBg: ldx.w #$0000
.fp:    lda.w CBV,x
        beq .fn
        rep #$20
        txa
        asl
        asl
        tay
        lda.w CBT,y
        cmp.w KEY
        bne .fd
        lda.w CBT+2,y
        cmp.w KEY+2
        bne .fd
        sep #$20
        txa
        rts
.fd:    sep #$20
.fn:    inx
        cpx.w #$0004
        bne .fp
        lda.b #$FF
        rts

; FindOb: A = par 0..1 valido cuja etiqueta (8 bytes) = KEY, senao $FF
FindOb: ldx.w #$0000
.op:    lda.w COV,x
        beq .on
        rep #$20
        txa
        asl
        asl
        asl
        tay
        lda.w COT,y
        cmp.w KEY
        bne .od
        lda.w COT+2,y
        cmp.w KEY+2
        bne .od
        lda.w COT+4,y
        cmp.w KEY+4
        bne .od
        lda.w COT+6,y
        cmp.w KEY+6
        bne .od
        sep #$20
        txa
        rts
.od:    sep #$20
.on:    inx
        cpx.w #$0002
        bne .op
        lda.b #$FF
        rts

; OrNdBg / OrNdOb: A = posicao/par -> marca na mascara de pedidos
OrNdBg: rep #$20
        and.w #$0003
        tax
        sep #$20
        lda.w BitT,x
        ora.w NDBG
        sta.w NDBG
        rts
OrNdOb: rep #$20
        and.w #$0001
        tax
        sep #$20
        lda.w BitT,x
        ora.w NDOB
        sta.w NDOB
        rts
BitT:   db $01, $02, $04, $08
BitT8:  db $01, $02, $04, $08, $10, $20, $40, $80

; ---- SprRows: SROW[0..29] = 1 nas faixas de 8 linhas NES com algum sprite visivel (OAM do SNES no buffer em HP+2:$9100, 128 objetos x 4 bytes, Y no byte 1;
;      escondido = Y $F0; linha NES do topo = Y + 8; um objeto de 8 linhas ocupa no maximo 2 faixas) ----
SprRows:
        ldx.w #$0000
.z:     stz.w SROW,x
        inx
        cpx.w #$0020
        bne .z
        ldx.w #$9101
        stx.b HP
        ldy.w #$0000
.o:     lda.b [HP],y
        cmp.b #$F0
        beq .nx
        clc
        adc.b #$08
        bcs .nx                 ; topo >= 256: fora da imagem
        cmp.b #240
        bcs .nx
        lsr
        lsr
        lsr
        rep #$20
        and.w #$00FF
        tax
        sep #$20
        lda.b #$01
        sta.w SROW,x
        sta.w SROW+1,x          ; (SROW tem 32 bytes: faixa 30 nao e' consultada)
.nx:    iny
        iny
        iny
        iny
        cpy.w #$0200
        bne .o
        rts

; ---- SegNeedOb: trecho CI; carry = 1 se alguma faixa das linhas do trecho tem sprite (SROW) ----
SegNeedOb:
        ldx.w CI
        lda.w SEGL,x
        lsr
        lsr
        lsr
        sta.w CT0               ; faixa inicial
        inx
        lda.b #240
        cpx.w SEGN
        bcs .lst
        lda.w SEGL,x
.lst:   dec
        lsr
        lsr
        lsr
        sta.w CT1               ; faixa final
        rep #$20
        lda.w CT0
        and.w #$00FF
        tax
        sep #$20
.lp:    lda.w SROW,x
        bne .yes
        txa
        cmp.w CT1
        bcs .no
        inx
        bra .lp
.yes:   sec
        rts
.no:    clc
        rts

; StartBg: posicao de fundo fora do quadro exibido e ainda nao pedida, a de MAIOR sobreposicao (bancos iguais na mesma janela) com KEY[0..3];
; guarda a etiqueta anterior (OLDT) para nao copiar os pedacos iguais; invalida a posicao e comeca a carga.
StartBg:
        lda.b #$FF
        sta.w CT1               ; melhor posicao ($FF = nenhuma)
        stz.w RCNT              ; melhor sobreposicao + 1
        ldx.w #$0000
.sv:    lda.w BitT,x
        and.w CUBG
        bne .nx
        lda.w BitT,x
        and.w NDBG
        bne .nx
        lda.w BitT,x            ; 4 buffers: o quadro ja' PREPARADO (confirmado, ainda nao exibido) tambem e' protegido
        and.w C_NDBG
        bne .nx
        jsr OvBg                ; A = 1 + bancos iguais (0 se a posicao nao e' valida: 1)
        cmp.w RCNT
        bcc .nx
        beq .nx
        sta.w RCNT
        txa
        sta.w CT1
.nx:    inx
        cpx.w #$0004
        bne .sv
        lda.w CT1
        cmp.b #$FF
        bne .got
        ldx.w #$0000            ; 2a passada: aceita uma posicao do quadro EXIBIDO (ele pode mostrar tiles errados por poucos quadros; melhor que congelar)
.sv2:   lda.w BitT,x
        and.w NDBG
        bne .sv3
        lda.w BitT,x
        and.w C_NDBG
        beq .g2
.sv3:
        inx
        cpx.w #$0004
        bne .sv2
        bra .rr
.g2:    txa
        bra .got
.rr:    lda.w RRBG              ; o candidato sozinho usa as 4 posicoes e ainda falta uma: rodizio (nao converge; ver o limite de compostos)
        inc
        and.b #$03
        sta.w RRBG
.got:   rep #$20
        and.w #$0003
        tax
        asl
        asl
        tay
        lda.w CBT,y
        sta.w OLDT
        lda.w CBT+2,y
        sta.w OLDT+2
        lda.w #$FFFF
        sta.w OLDT+4
        sta.w OLDT+6
        sep #$20
        lda.w CBV,x
        sta.w OLDV
        stz.w CBV,x
        txa
        sta.w LDPOS
        stz.w LDKIND
        lda.b #$04
        sta.w LDN
        jsr CopyKey
        stz.w LDPF              ; carga normal (nao pode ser abortada)
        lda.b #$01
        sta.w LDK
        rts
; OvBg: X = posicao -> A = 1 + numero de janelas cuja etiqueta = KEY (1 se a posicao nao e' valida)
OvBg:   lda.w CBV,x
        bne .v
        lda.b #$01
        rts
.v:     phx
        rep #$20
        txa
        asl
        asl
        tax
        sep #$20
        lda.b #$01
        sta.w CT0
        ldy.w #$0000
.c:     lda.w CBT,x
        cmp.w KEY,y
        bne .d
        inc.w CT0
.d:     inx
        iny
        cpy.w #$0004
        bne .c
        plx
        lda.w CT0
        rts

; StartOb: idem para os pares de sprites (8x8: 4 pedacos de 2 KB; 8x16: 8)
StartOb:
        lda.b #$02
        sta.w CT1
.sv:    lda.w RROB
        inc
        and.b #$01
        sta.w RROB
        rep #$20
        and.w #$0001
        tax
        sep #$20
        lda.w BitT,x
        and.w CUOB
        bne .nx
        lda.w BitT,x
        and.w NDOB
        beq .ok
.nx:    dec.w CT1
        bne .sv
        ldx.w #$0000            ; 2a passada: aceita o par do quadro exibido (nunca um par que o candidato usa)
        lda.w NDOB
        and.b #$01
        beq .ok
        inx
.ok:    lda.w COV,x
        sta.w OLDV
        stz.w COV,x
        phx
        rep #$20
        txa
        and.w #$0001
        asl
        asl
        asl
        tax
        lda.w COT,x
        sta.w OLDT
        lda.w COT+2,x
        sta.w OLDT+2
        lda.w COT+4,x
        sta.w OLDT+4
        lda.w COT+6,x
        sta.w OLDT+6
        sep #$20
        plx
        txa
        sta.w LDPOS
        lda.b #$01
        sta.w LDKIND
        lda.b #$04
        ldy.w KEY+4
        cpy.w #$FFFF
        beq .n4
        lda.b #$08
.n4:    sta.w LDN
        jsr CopyKey
        lda.b #$01
        sta.w LDK
        rts

CopyKey:
        rep #$20
        lda.w KEY
        sta.w LDTAG
        lda.w KEY+2
        sta.w LDTAG+2
        lda.w KEY+4
        sta.w LDTAG+4
        lda.w KEY+6
        sta.w LDTAG+6
        sep #$20
        rts

; ---- CacheLoad: copia pedacos da carga em andamento enquanto houver tempo no vblank.  Usa o canal 0. ----
CacheLoad:
        lda.b #VLIM-13          ; limite normal: um pedaco de 2 KB leva ~12 linhas
        sta.w TLIM
        jsr PgLoad              ; paginas de sprites primeiro (2 KB cada)
        bcc CacheLoadBg
        rts                     ; fila de paginas nao terminou (sem tempo): o fundo espera
; CacheLoadPf: no vblank de um quadro EXIBIDO, antes do CacheHdma (~10 linhas): um pedaco de 1 KB da PRE-CARGA se ainda estiver antes da linha 238
; (~6 linhas de copia + CacheHdma terminam ~254 < 261).  Sem isso a pre-carga so' andava nos quadros segurados (entrada da carga ~248 nos exibidos).
CacheLoadPf:
        lda.w LDPF
        beq .r
        lda.w LDK
        beq .r
        lda.w LDKIND
        bne .r
        lda.b #VLIM-7           ; (pv5) as tabelas ja' vem montadas do laco principal: 1 KB (~6 linhas) pode comecar ate' a linha 247
        sta.w TLIM
        jmp CacheLoadBg
.r:     rts
CacheLoadBg:
.next:
if !DIAGRIT == 1
        lda.w $2137             ; (diagnostico) linha V na entrada da carga, em todo vblank
        lda.w $213D
        sta.w DG_LDV
        lda.w $213D
endif
        lda.w LDK
        bne .go
        rts
.go:    lda.w $2137             ; trava H/V
        lda.w $213D
        sta.b TMPV
        lda.w $213D
        and.b #$01
        beq .vk
        rts                     ; V >= 256
.vk:    lda.b TMPV
        cmp.b #$E1              ; V < 225: o IRQ ja' passou para a imagem seguinte (escrita na VRAM se perderia): nada (2026-11-12)
        bcs .vb
        rts
.vb:    cmp.w TLIM              ; limite da chamada (CacheLoad: VLIM-13; CacheLoadPf: 238)
        bcc .tm
        rts
.tm:    lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        rep #$20
        lda.w LDK
        and.w #$00FF
        dec
        sta.w CT0               ; k
        tax
        lda.w LDTAG,x
        and.w #$00FF
        sta.w KEY               ; banco b do pedaco (KEY: 2 bytes)
        lda.w OLDV
        and.w #$00FF
        beq .cp                 ; a posicao nao tinha nada valido: copia
        lda.w OLDT,x
        and.w #$00FF
        cmp.w KEY
        bne .cp
        sep #$20                ; o mesmo banco ja' esta' nesta janela da VRAM: pula a copia
        brl .skip
.cp:
        lda.w LDKIND
        and.w #$00FF
        bne .ob
        ; fundo: VRAM = posicao*$1000 + k*$200; fonte = PSRAM $100000 + 1024 b = banco $20 + b>>5, endereco $8000 + (b & 31)*1024
        lda.w LDPOS
        and.w #$0003
        xba
        asl
        asl
        asl
        asl
        sta.w KEY+2
        lda.w CT0
        xba
        asl
        clc
        adc.w KEY+2
        sta.w $2116
        lda.w KEY
        and.w #$001F
        xba
        asl
        asl
        ora.w #$8000
        sta.w $4302
        lda.w #$0400
        sta.w $4305
        lda.w KEY
        lsr
        lsr
        lsr
        lsr
        lsr
        clc
        adc.w #$0020
        bra .dma
.ob:    ; sprites: VRAM = $4000 + par*$2000 + k*$400; fonte = PSRAM $180000 + 2048 b = banco $30 + b>>4, endereco $8000 + (b & 15)*2048
        lda.w LDPOS
        and.w #$0001
        xba
        asl
        asl
        asl
        asl
        asl
        clc
        adc.w #$4000
        sta.w KEY+2
        lda.w CT0
        xba
        asl
        asl
        clc
        adc.w KEY+2
        sta.w $2116
        lda.w KEY
        and.w #$000F
        xba
        asl
        asl
        asl
        ora.w #$8000
        sta.w $4302
        lda.w #$0800
        sta.w $4305
        lda.w KEY
        lsr
        lsr
        lsr
        lsr
        clc
        adc.w #$0030
.dma:   sep #$20
        sta.w $4304
        lda.b #$01
        sta.w $420B
.skip:  ; proximo pedaco
        lda.w LDK
        cmp.w LDN
        bcs .done               ; LDK = k+1 >= LDN: era o ultimo
        inc
        sta.w LDK
        brl .next
.done:  stz.w LDK
        lda.w LDKIND
        bne .fo
        rep #$20
        lda.w LDPOS
        and.w #$0003
        tax
        asl
        asl
        tay
        lda.w LDTAG
        sta.w CBT,y
        lda.w LDTAG+2
        sta.w CBT+2,y
        sep #$20
        lda.b #$01
        sta.w CBV,x
        rts
.fo:    rep #$20
        lda.w LDPOS
        and.w #$0001
        tax
        asl
        asl
        asl
        tay
        lda.w LDTAG
        sta.w COT,y
        lda.w LDTAG+2
        sta.w COT+2,y
        lda.w LDTAG+4
        sta.w COT+4,y
        lda.w LDTAG+6
        sta.w COT+6,y
        sep #$20
        lda.b #$01
        sta.w COV,x
        rts

; ---- CacheHdma: tabelas HDMA diretas do $210B (posicao do fundo) e do $2101 (OBJSEL = 2 + par) a partir dos trechos resolvidos; canais 2 e 4 em modo direto.
;      Linha SNES y (1..224) = linha NES y+7; o OBJSEL vale para a busca de sprites da linha seguinte (uma linha antes).
CacheShow:                      ; (pv5) IRQ, quadro do cache exibido: as tabelas dele (copia C_TAB, montada pelo TabBuild) viram as do HDMA
        lda.w C_NDBG            ; (pv5) posicoes do conjunto CONFIRMADO (o que vai para a tela); NDBG ja' pode ser o do proximo candidato
        sta.w CUBG
        lda.w NDOB
        sta.w CUOB
        lda.b #$01
        sta.w CMODE
        lda.w C_TAB
        sta.w D_TAB
        stz.w $4320             ; canal 2: direto, 1 registrador ($210B)
        lda.b #$0B
        sta.w $4321
        stz.w $4340             ; canal 4: direto, $2101
        lda.b #$01
        sta.w $4341
        lda.b #$7E
        sta.w $4324
        sta.w $4344
        lda.w D_TAB             ; (8 bits: a variavel seguinte nao entra no teste)
        rep #$20
        beq .t0
        lda.w #HTB2+TABD
        bra .t1
.t0:    lda.w #HTB2
.t1:    sta.w $4322
        clc
        adc.w #HTB4-HTB2
        sta.w $4342
        sep #$20
        rts
; TabBuild (pv5, laco principal): monta as tabelas diretas do $210B (posicao do fundo) e do $2101 (OBJSEL = 2 + par) do conjunto CONFIRMADO na copia que
; o quadro exibido NAO usa (D_TAB); C_TAB passa a apontar para ela.  O HDMA nunca le' uma tabela em montagem e nunca combina tabela de um quadro com a imagem
; de outro: o IRQ so' exibe o confirmado depois disto (C_PREPOK).
TabBuild:
        lda.w D_TAB
        eor.b #$01
        sta.w C_TAB
        lda.b #$7E
        sta.b HP+2
        lda.w C_TAB             ; (8 bits)
        rep #$20
        beq .b0
        lda.w #HTB2+TABD
        bra .b1
.b0:    lda.w #HTB2
.b1:    sta.b HP
        sep #$20
        stz.w ROFS
        ldx.w #C_SEGBG
        stx.w RTAB
        jsr BuildRuns
        rep #$20
        lda.b HP
        clc
        adc.w #HTB4-HTB2
        sta.b HP
        sep #$20
        lda.b #$01
        sta.w ROFS
        ldx.w #C_SEGOB
        stx.w RTAB
        jsr BuildRuns
        rts
C_TAB   = $0ECA         ; (pv5) copia (0/1) das tabelas do conjunto confirmado
D_TAB   = $0ECB         ; (pv5) copia das tabelas do quadro exibido
TABD    = $0120         ; (pv5) copia 1: HTB2 $7E2180, HTB4 $7E21C0

; BuildRuns: grava em [HP],y entradas {linhas, valor} e o 0 final.  Trecho i cobre as linhas SNES [inicio(i), inicio(i+1)), inicio(0) = 0,
; inicio(i) = C_SEGL[i] - 7 - ROFS (limitado a 0..225).  Valor = RTAB[i] (+2 nos sprites).
BuildRuns:
        ldy.w #$0000
        stz.w RCUR
        ldx.w #$0000
.br:    stx.w CI
        inx
        cpx.w C_SEGN
        bcc .mid
        lda.b #225
        bra .endc
.mid:   lda.w C_SEGL,x
        sec
        sbc.b #$07
        bcs .s1
        lda.b #$00
.s1:    sec
        sbc.w ROFS
        bcs .s2
        lda.b #$00
.s2:    cmp.b #225
        bcc .endc
        lda.b #225
.endc:  sta.w REND
        sec
        sbc.w RCUR
        bcc .skip               ; trecho vazio ou fora de ordem
        beq .skip
        sta.w RLEFT
        rep #$20
        lda.w CI
        clc
        adc.w RTAB
        tax
        sep #$20
        lda.w $0000,x
        clc
        adc.w ROFS
        adc.w ROFS              ; sprites: + 2
        sta.w RVAL
        lda.w ROFS
        bne .rv
        lda.w RVAL              ; fundo: a mesma base no BG1 e no BG2 (linhas B de cinza/enfase)
        asl
        asl
        asl
        asl
        ora.w RVAL
        sta.w RVAL
.rv:
.wr:    lda.w RLEFT
        cmp.b #$80
        bcc .last
        lda.b #$7F
.last:  sta.w RCNT
        sta.b [HP],y
        iny
        lda.w RVAL
        sta.b [HP],y
        iny
        lda.w RLEFT
        sec
        sbc.w RCNT
        sta.w RLEFT
        bne .wr
        lda.w REND
        sta.w RCUR
.skip:  ldx.w CI
        inx
        cpx.w C_SEGN
        bcs .bre
        brl .br
.bre:   lda.b #$00
        sta.b [HP],y
        rts

; ---- CacheSame: A = buffer (0..2).  carry = 1 se o buffer tem EXATAMENTE os mesmos trechos (contagem, linhas, flags, bancos) que os da WRAM (o ultimo preparado):
;      entao ele herda a resolucao (C_SEGBG/C_SEGOB) sem refazer nada.  Barato o bastante para o IRQ (os bancos quase nunca mudam de um quadro para o outro). ----
CacheSame:
        jsr BankOf
        sta.b HP+2
        ldx.w #$800E
        stx.b HP
        lda.b [HP]
        and.b #$0F
        cmp.b #$09
        bcc .sn
        lda.b #$08
.sn:    cmp.w C_SEGN
        beq .k1
        jmp .no
.k1:
        ldx.w #$9C00
        stx.b HP
        ldx.w #$0000
.sc:    rep #$20
        txa
        asl
        asl
        asl
        asl
        tay
        sep #$20
        iny                     ; (a linha inicial do trecho NAO precisa ser igual: a resolucao depende so' dos bancos; as linhas novas sao copiadas no fim)
        lda.b [HP],y
        cmp.w C_SEGF,x
        beq .k2
        jmp .no
.k2:
        iny
        stx.w CI
        lda.w C_SEGOBU          ; trecho sem sprites resolvidos: so' os 4 bancos do FUNDO importam (os dos sprites podem estar a meio caminho: SMB3 linha 193)
        and.w BitT8,x
        beq .full
        lda.w C_SEGF,x
        and.b #$01              ; metade do fundo (0 = $0000, 1 = $1000)
        beq .h0
        iny
        iny
        iny
        iny
.h0:    rep #$20
        and.w #$00FF
        asl
        asl
        sta.w CT0
        lda.w CI
        asl
        asl
        asl
        clc
        adc.w CT0
        tax
        lda.b [HP],y
        cmp.w C_SEGB,x
        bne .nol
        iny
        iny
        lda.b [HP],y
        cmp.w C_SEGB+2,x
        bne .nol
        sep #$20
        bra .bok
.full:  rep #$20
        txa
        asl
        asl
        asl
        tax
        lda.b [HP],y
        cmp.w C_SEGB,x
        bne .nol
        iny
        iny
        lda.b [HP],y
        cmp.w C_SEGB+2,x
        bne .nol
        iny
        iny
        lda.b [HP],y
        cmp.w C_SEGB+4,x
        bne .nol
        iny
        iny
        lda.b [HP],y
        cmp.w C_SEGB+6,x
        bne .nol
        sep #$20
.bok:
        ldx.w CI
        inx
        cpx.w C_SEGN
        beq .sce
        brl .sc
.sce:   ldx.w #$0000            ; mesmos bancos: copia as linhas iniciais deste quadro (divisoes que se movem: caixa do menu do Kirby, cortinas)
.cl:    rep #$20
        txa
        asl
        asl
        asl
        asl
        tay
        sep #$20
        lda.b [HP],y
        sta.w C_SEGL,x
        inx
        cpx.w C_SEGN
        bne .cl
        sec                     ; (trechos sem sprites resolvidos: o IRQ aceita e zera PREPOK; o laco principal reconfere a OAM fora do IRQ)
        rts
.nol:   sep #$20
.no:    clc
        rts

; ---- SameOb (fim do CacheSame): carry = 1 (mesmo) se nenhum trecho marcado em SEGOBU passou a ter sprite visivel ----
SameOb:
        lda.w SEGOBU
        beq .same
        jsr SprRows
        ldx.w #$0000
.su:    stx.w CI
        lda.w SEGOBU
        and.w BitT8,x
        beq .sn2
        jsr SegNeedOb
        bcs .dif
.sn2:   ldx.w CI
        inx
        cpx.w SEGN
        bne .su
.same:  sec
        rts
.dif:   clc
        rts

; ---- Commit: conjunto de trabalho -> confirmado (chamado com 'sei'): MVN de 104 bytes (~6 linhas no pior caso) ----
Commit:
        php
        rep #$30
        phb
        ldx.w #SEGN
        ldy.w #C_SEGN
        lda.w #$0067            ; 104 bytes ($0348-$03AF)
        mvn $00,$00
        plb
        sep #$20
        lda.w SEGOBU
        sta.w C_SEGOBU
        lda.w OWIN              ; paginas de sprites: janela, sombra da OAM e paginas usadas do preparado
        sta.w C_OWIN
        lda.w OAMS
        sta.w C_OAMS
        lda.w PUSE
        sta.w C_PUSE
        lda.w NDBG              ; posicoes de fundo do preparado (protegidas nas cargas seguintes)
        sta.w C_NDBG
        plp
        rts

; =====================================================================================================================================================
; PAGINAS DE SPRITES (r6m).  O composto de sprites (par de tabelas de 8 KB: 8 pedacos de 2 KB no 8x16 = 16 KB por carga, so' 2 pares) virou um diretorio de 16
; PAGINAS de 2 KB (= 1 banco de 1 KB do NES em 4bpp) na VRAM $4000-$7FFF: pagina s em $4000 + s*$400 palavras.  Duas JANELAS de 8 paginas (OBJSEL = 2 -> paginas 0-7,
; 3 -> paginas 8-15; tile de 9 bits = (s & 7)*64 + (tile & 63)).  O player RENUMERA a OAM de cada quadro (o core grava os tiles do NES): cada objeto visivel acha o
; banco de 1 KB que o NES usaria (trecho da linha do topo dele; tabela = bit de nome no 8x16 ou a tabela dos sprites do trecho no 8x8) e a pagina onde esse banco esta'.
; A OAM renumerada vai para uma de duas SOMBRAS na WRAM (o IRQ copia a do conjunto confirmado).  Um banco que falta custa 2 KB (antes 8 ou 16 KB) e os bancos sao
; compartilhados entre trechos e quadros.  Vitima: pagina fora do quadro exibido, a mais antiga (LRU).  Mais de 8 bancos distintos num quadro: os sprites dos excedentes
; somem (contados em OHID; nao visto nos jogos testados).
; Por que o FUNDO nao usa paginas: o tile do mapa do SNES e' um so' por celula, mas o banco de 1 KB que a celula usa depende do trecho (divisao de tela com troca de banco):
; renumerar o mapa exigiria um mapa por trecho.  O fundo continua em 4 posicoes (base do BG1 por trecho via HDMA) com carga POR PAGINA (so' os bancos que diferem).
OAMW0   = $0500         ; sombra 0 da OAM renumerada (544 B)
OAMW1   = $0740         ; sombra 1
NEED    = $0960         ; 64: indice (trecho*8 + janela do NES) usado por algum objeto visivel
NB      = $09A0         ; 64: bit de nome do objeto para o indice ($FF = sem pagina: o objeto some)
TH      = $09E0         ; 64: bits 7:6 do tile para o indice
DIX     = $0A20         ; 64: indice -> banco distinto (0..15)
OPB     = $0A60         ; 16: banco de cada pagina
OPV     = $0A70         ; 16: 1 = pagina valida
OPS     = $0A80         ; 16: carimbo do ultimo uso (LRU)
DLB     = $0A90         ; 16: bancos distintos pedidos pelo quadro
DLS     = $0AA0         ; 16: pagina de cada banco distinto ($FF = nenhuma)
DLN     = $0AB0
OLQS    = $0AB8         ; 8: fila de carga (pagina)
OLQB    = $0AC0         ; 8: (banco)
OLQN    = $0AC8         ; tamanho da fila (0 = vazia)
OLQK    = $0AC9         ; proximo item
OWIN    = $0ACA         ; janela do quadro preparado
C_OWIN  = $0ACB         ; janela do conjunto confirmado
D_OWIN  = $0ACC         ; janela do quadro exibido
OAMS    = $0ACD         ; sombra do quadro preparado
C_OAMS  = $0ACE         ; sombra do confirmado
OBUSY   = $0ACF         ; 1 = o laco principal esta' mexendo no diretorio (o IRQ nao carrega paginas)
STAMP   = $0AD0
OBIG    = $0AD1         ; 1 = OAM do quadro em 8x16 (pares de objetos)
OCNT0   = $0AD2
OCNT1   = $0AD3
RES     = $0AD4         ; paginas da janela escolhida ja' atribuidas neste quadro (mascara de 8)
PUSE    = $0AD5         ; paginas usadas pelo quadro preparado (mascara da janela OWIN)
C_PUSE  = $0AD6
DUSE    = $0AD7         ; paginas usadas pelo quadro exibido (janela D_OWIN)
OHID    = $0AD8         ; objetos escondidos por falta de pagina (depuracao)
SEGLST  = $0ADA         ; 2 bytes: ultimo trecho (SEGN-1)
OT0     = $0ADC
OT1     = $0ADD
OT2     = $0ADE
OT3     = $0ADF
BSLOT   = $0B00         ; 256: banco -> pagina ($FF = nao residente)
SHP     = $50           ; (pagina direta) ponteiro da sombra em preparo

; ---- PgReset: diretorio de paginas vazio ----
PgReset:
        ldx.w #$0000
.z:     stz.w NEED,x
        inx
        cpx.w #$01A0            ; $0960..$0AFF
        bne .z
        ldx.w #$0000
        lda.b #$FF
.b:     sta.w BSLOT,x
        inx
        cpx.w #$0100
        bne .b
        rts

; ---- ObPrep: quadro em HP+2 (banco $70+n), trechos ja' em SEGN/SEGL/SEGF/SEGB.  Renumera a OAM na sombra livre, escolhe a janela, planeja as cargas.
;      Saida: carry = 1 se todas as paginas do quadro estao na VRAM (fila vazia). ----
ObPrep:
        lda.b #$01
        sta.w OBUSY
        lda.b #$00
        xba                     ; B = 0 (TAX/TAY em 16 bits)
        inc.w STAMP
        stz.w OHID
        ; flags do quadro: palavra 2 do cabecalho, bit 1 = 8x16
        ldx.w #$8004
        stx.b HP
        lda.b [HP]
        lsr
        and.b #$01
        sta.w OBIG
        lda.w SEGN
        dec
        sta.w SEGLST
        stz.w SEGLST+1
        ; sombra livre
        lda.w C_OAMS
        eor.b #$01
        sta.w OAMS
        ldx.w #OAMW0
        cmp.b #$00
        beq .s0
        ldx.w #OAMW1
.s0:    stx.b SHP
        ldx.w #$0000
.zn:    stz.w NEED,x
        inx
        cpx.w #$0040
        bne .zn
        ldx.w #$9100
        stx.b HP
        ; ---- passada 1: copia X/Y, acha o indice de cada objeto visivel (guardado no byte do atributo da sombra) ----
        ldy.w #$0000
.p1:    lda.b [HP],y            ; X
        sta.b (SHP),y
        iny
        lda.b [HP],y            ; Y
        sta.b (SHP),y
        cmp.b #$F0
        beq .h1
        clc
        adc.b #$08              ; linha NES do topo (com volta: Y $F8..$FF = linhas 0..7)
        ldx.w SEGLST
.sg:    cmp.w SEGL,x
        bcs .sgf
        dex
        bne .sg
.sgf:   sta.w OT3
        txa
        asl
        asl
        asl
        sta.w OT1               ; trecho * 8
        iny
        lda.b [HP],y            ; tile
        sta.w OT2
        iny
        lda.w OBIG
        beq .t8
        lda.b [HP],y            ; 8x16: bit de nome = tabela
        and.b #$01
        asl
        asl
        bra .tt
.t8:    lda.w SEGF,x            ; 8x8: tabela dos sprites do trecho (flags bit 1)
        and.b #$02
        asl
.tt:    ora.w OT1
        sta.w OT1
        lda.w OT2
        asl
        rol
        rol
        and.b #$03              ; tile >> 6 = janela de 1 KB dentro da tabela
        ora.w OT1
        sta.b (SHP),y           ; indice (trecho*8 + janela) no byte do atributo (a passada 2 reescreve)
        tax
        lda.b #$01
        sta.w NEED,x
        iny
        bra .pn
.h1:    iny
        iny
        iny
.pn:    cpy.w #$0200
        bne .p1
        ; tabela alta (32 B): copia
.hi:    lda.b [HP],y
        sta.b (SHP),y
        iny
        cpy.w #$0220
        bne .hi
        ; ---- bancos distintos ----
        stz.w DLN
        ldx.w #$0000
.dl:    lda.w NEED,x
        beq .dln
        lda.w SEGB,x            ; SEGB[trecho*8 + janela] = banco de 1 KB
        sta.w OT0
        phx
        ldy.w #$0000
.ds:    cpy.w DLN
        beq .dnew
        lda.w DLB,y
        cmp.w OT0
        beq .dfnd
        iny
        bra .ds
.dnew:  cpy.w #$000F
        bcs .dfnd               ; (15 ou mais distintos: o indice aponta para o 16o, sem pagina -- DLS[15] = $FF)
        lda.w OT0
        sta.w DLB,y
        inc.w DLN
.dfnd:  plx
        tya
        sta.w DIX,x
.dln:   inx
        cpx.w #$0040
        bne .dl
        ; ---- janela: a que ja' tem mais bancos residentes; empate -> a que NAO esta' na tela ----
        stz.w OCNT0
        stz.w OCNT1
        ldy.w #$0000
.wc:    cpy.w DLN
        beq .wce
        lda.w DLB,y
        tax
        lda.w BSLOT,x
        cmp.b #$FF
        beq .wcn
        cmp.b #$08
        bcs .w1
        inc.w OCNT0
        bra .wcn
.w1:    inc.w OCNT1
.wcn:   iny
        bra .wc
.wce:   lda.w OCNT0
        cmp.w OCNT1
        beq .wtie
        lda.b #$00
        bcs .wset               ; OCNT0 > OCNT1
        lda.b #$01
        bra .wset
.wtie:  lda.w D_OWIN
        eor.b #$01
.wset:  sta.w OWIN
        ; ---- atribui paginas: residentes na janela primeiro ----
        stz.w RES
        stz.w OLQN
        stz.w OLQK
        ldx.w #$0000
        lda.b #$FF
.rz:    sta.w DLS,x
        inx
        cpx.w #$0010
        bne .rz
        ldy.w #$0000
.ra:    cpy.w DLN
        beq .rae
        lda.b #$FF
        sta.w DLS,y
        cpy.w #$0008
        bcs .ran                ; so' 8 paginas por janela
        lda.w DLB,y
        tax
        lda.w BSLOT,x
        cmp.b #$FF
        beq .ran
        sta.w OT0
        lsr
        lsr
        lsr
        cmp.w OWIN
        bne .ran
        lda.w OT0
        sta.w DLS,y
        and.b #$07
        tax
        lda.w BitT8,x
        ora.w RES
        sta.w RES
.ran:   iny
        bra .ra
.rae:   ; ---- os que faltam: vitima na janela (livre > fora do quadro exibido e mais antiga > mais antiga) ----
        ldy.w #$0000
.va:    cpy.w DLN
        beq .vae
        cpy.w #$0008
        bcs .vae
        lda.w DLS,y
        cmp.b #$FF
        bne .van
        phy
        jsr PgVictim            ; A = pagina (0..15)
        ply
        sta.w DLS,y
        pha
        and.b #$07
        tax
        lda.w BitT8,x
        ora.w RES
        sta.w RES
        ldx.w OLQN              ; fila: (pagina, banco)
        pla
        sta.w OLQS,x
        lda.w DLB,y
        sta.w OLQB,x
        inc.w OLQN
.van:   iny
        bra .va
.vae:   lda.w RES
        sta.w PUSE
        ; carimbo LRU das paginas usadas
        ldy.w #$0000
.st:    cpy.w DLN
        beq .ste
        lda.w DLS,y
        cmp.b #$FF
        beq .stn
        tax
        lda.w STAMP
        sta.w OPS,x
.stn:   iny
        bra .st
.ste:   ; ---- NB/TH por indice ----
        ldx.w #$0000
.nt:    lda.w NEED,x
        beq .ntn
        lda.w DIX,x
        tay
        lda.w DLS,y
        cmp.b #$FF
        beq .ntx
        and.b #$07
        tay
        lda.w PgNb,y
        sta.w NB,x
        lda.w PgTh,y
        sta.w TH,x
        bra .ntn
.ntx:   sta.w NB,x              ; $FF: o objeto some
.ntn:   inx
        cpx.w #$0040
        bne .nt
        ; ---- passada 2: tile e atributo renumerados ----
        ldy.w #$0001
.p2:    lda.b (SHP),y           ; Y
        cmp.b #$F0
        beq .n2
        iny
        iny
        lda.b (SHP),y           ; indice
        tax
        lda.w NB,x
        bmi .hide
        sta.w OT0
        lda.b [HP],y            ; atributo original: troca o bit de nome
        and.b #$FE
        ora.w OT0
        sta.b (SHP),y
        dey
        lda.b [HP],y            ; tile original
        and.b #$3F
        ora.w TH,x
        sta.b (SHP),y
        dey
        bra .n2
.hide:  dey
        dey
        lda.b #$F0
        sta.b (SHP),y
        inc.w OHID
.n2:    iny
        iny
        iny
        iny
        cpy.w #$0201
        bcc .p2
        ; trechos: OBJSEL de todos = janela
        ldx.w #$0000
.so:    lda.w OWIN
        sta.w SEGOB,x
        inx
        cpx.w #$0008
        bne .so
        stz.w OBUSY
        lda.w OLQN
        beq .rdy
        clc                     ; carga pendente
        rts
.rdy:   sec
        rts

; PgVictim: A = pagina livre da janela OWIN (nao reservada em RES): 1) invalida; 2) fora do quadro exibido, a mais antiga; 3) a mais antiga
PgVictim:
        ldx.w #$0000
.v1:    lda.w BitT8,x
        and.w RES
        bne .v1n
        jsr PgAbs
        lda.w OPV,y
        bne .v1n
        tya
        rts
.v1n:   inx
        cpx.w #$0008
        bne .v1
        lda.b #$00
        sta.w OT2               ; 0 = 2a passada (fora do exibido), 1 = 3a
.vp:    lda.b #$FF
        sta.w OT1               ; melhor
        stz.w OT3               ; maior idade
        ldx.w #$0000
.v2:    lda.w BitT8,x
        and.w RES
        bne .v2n
        lda.w OT2
        bne .v2a
        lda.w OWIN
        cmp.w D_OWIN
        bne .vc
        lda.w BitT8,x
        and.w DUSE
        bne .v2n
.vc:    lda.w OWIN              ; 4 buffers: paginas do quadro ja' preparado (confirmado) tambem sao protegidas
        cmp.w C_OWIN
        bne .v2a
        lda.w BitT8,x
        and.w C_PUSE
        bne .v2n
.v2a:   jsr PgAbs
        lda.w STAMP
        sec
        sbc.w OPS,y
        cmp.w OT3
        bcc .v2n
        sta.w OT3
        tya
        sta.w OT1
.v2n:   inx
        cpx.w #$0008
        bne .v2
        lda.w OT1
        cmp.b #$FF
        bne .vr
        inc.w OT2
        lda.w OT2
        cmp.b #$02
        bcc .vp
        lda.w OWIN              ; (nao acontece: no maximo 7 reservadas)
        asl
        asl
        asl
.vr:    rts
; PgAbs: X = pagina dentro da janela (0..7) -> Y = pagina absoluta (OWIN*8 + X)
PgAbs:  lda.w OWIN
        asl
        asl
        asl
        sta.w OT0
        txa
        ora.w OT0
        tay
        rts
PgNb:   db $00, $00, $00, $00, $01, $01, $01, $01
PgTh:   db $00, $40, $80, $C0, $00, $40, $80, $C0

; ---- PgLoad (no IRQ, chamado pelo CacheLoad): carrega as paginas da fila enquanto houver tempo no vblank.  carry = 1 se ainda ha' fila. ----
PgLoad:
.nx:    lda.w OBUSY
        beq .nb
        clc                     ; o laco principal esta' no diretorio: as paginas esperam, o fundo pode carregar
        rts
.nb:    lda.w OLQK
        cmp.w OLQN
        bcc .nd
        jmp .done
.nd:
        lda.w $2137             ; trava H/V
        lda.w $213D
        sta.b TMPV
        lda.w $213D
        and.b #$01
        beq .nv1
        jmp .out
.nv1:   lda.b TMPV
        cmp.b #$E1              ; V < 225: o IRQ ja' passou para a imagem seguinte: nada (2026-11-12)
        bcs .nv3
        jmp .out
.nv3:   cmp.b #VLIM-13          ; 2 KB ~12 linhas
        bcc .nv2
        jmp .out
.nv2:
        rep #$20
        lda.w OLQK
        and.w #$00FF
        tax
        lda.w OLQS,x
        and.w #$000F
        tay                     ; Y = pagina
        lda.w OLQB,x
        and.w #$00FF
        sta.w KEY               ; banco
        sep #$20
        lda.w OPV,y             ; a pagina deixa de valer para o banco antigo
        beq .nv
        lda.w OPB,y
        tax
        tya
        cmp.w BSLOT,x
        bne .nv
        lda.b #$FF
        sta.w BSLOT,x
.nv:    lda.b #$00
        sta.w OPV,y
        lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        rep #$20
        tya
        xba
        asl
        asl                     ; pagina * $400
        clc
        adc.w #$4000
        sta.w $2116
        lda.w KEY
        and.w #$000F
        xba
        asl
        asl
        asl
        ora.w #$8000
        sta.w $4302
        lda.w #$0800
        sta.w $4305
        lda.w KEY
        lsr
        lsr
        lsr
        lsr
        clc
        adc.w #$0030
        sep #$20
        sta.w $4304
        lda.b #$01
        sta.w $420B
        lda.w KEY
        sta.w OPB,y
        tax
        tya
        sta.w BSLOT,x
        lda.b #$01
        sta.w OPV,y
        inc.w OLQK
        jmp .nx
.done:  stz.w OLQN
        stz.w OLQK
        clc
        rts
.out:   sec
        rts

; =====================================================================================================================================================
; PALETA NO MEIO DO QUADRO (r6m).  O core grava em +$1D00 a lista das trocas de paleta feitas durante a imagem (8 B cada: linha NES efetiva, indice NES 0..31,
; cor nova, cor antiga, ja' em BGR555) e a contagem na palavra 9 do cabecalho (bit 5 = estouro).  A paleta do buffer e' a do FIM do quadro: o IRQ desfaz a lista
; (do fim para o comeco) direto na CGRAM e monta a tabela do HDMA (canal 6, modo 3 em $2121/$2122: endereco, endereco, cor) que reaplica cada troca na sua linha.
; Uma troca por linha (a 2a troca na mesma linha vai para a linha seguinte).  Indices 4/8/12 (cor 0 das paletas 1-3 do fundo, so' visiveis com a imagem desligada)
; sao ignorados.  Mais de 16 trocas: sem lista (paleta do fim do quadro, como antes).
PLW     = $0C00         ; 128 B: copia da lista
PLH     = $0C80         ; 128 B: tabela do HDMA do canal 6 (copia 0)
PLH2    = $0F00         ; (pv5) 128 B: copia 1 (o canal 6 usa uma enquanto a outra e' montada)
PLO     = $0ECC         ; (pv5) 2 B: deslocamento da copia em uso (0 ou PLH2-PLH)
PLC     = $0AE0         ; trocas na lista
PLON    = $0AE1         ; 1 = canal 6 ligado neste quadro
PLT     = $0AE2
PLT2    = $0AE3
PLCUR   = $0AE4         ; 2 B: linha SNES do inicio da ultima entrada emitida
PLLC    = $0AE6         ; 2 B: endereco do contador da ultima entrada
PLYT     = $0AE8         ; 2 B: linha alvo
PLJ     = $0AEA         ; 2 B: deslocamento da troca (8 j)

PalList:
        stz.w PLON
        stz.w PLC
        ldx.w #$8012
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        and.b #$3F
        bne .t1
        brl .bb                 ; sem trocas: so' a faixa B (cinza/enfase)
.t1:    cmp.b #$11
        bcc .t2
        brl .bb                 ; mais de 16 (ou estouro): paleta do fim do quadro
.t2:    sta.w PLC
        ; copia a lista para a WRAM (DMA no vblank, canal 0, $2180)
        ldx.w #PLR              ; lista CRUA do core (4 B: linha, indice, nova, antiga -- indices do NES)
        stx.w $2181
        stz.w $2183
        stz.w $4300
        lda.b #$80
        sta.w $4301
        ldx.w #$9D00
        stx.w $4302
        lda.b KK
        sta.w $4304
        rep #$20
        lda.w PLC
        and.w #$00FF
        asl
        asl
        sta.w $4305
        sep #$20
        lda.b #$01
        sta.w $420B
        jsr PlExp               ; expande para PLW (8 B) com as cores convertidas pelo estado A (cinza/enfase)
        rep #$20
        lda.w PLC
        and.w #$00FF
        asl
        asl
        asl
        sec
        sbc.w #$0008
        tax                     ; X = 8 (n-1)
        sep #$20
        ; desfaz (do fim para o comeco): as trocas das linhas visiveis voltam a cor antiga
.ud:    lda.w PLW,x
        cmp.b #$08
        bcc .un                 ; linha <= 7: antes da 1a linha exibida (vale desde o topo)
        lda.w PLW+1,x
        jsr PlCg
        bcs .un
        sta.w $2121
        lda.w PLW+4,x
        sta.w $2122
        lda.w PLW+5,x
        sta.w $2122
.un:    rep #$20
        txa
        sec
        sbc.w #$0008
        tax
        sep #$20
        bcs .ud
.bb:    ; faixa B (tons de cinza/enfase a partir de uma linha: palavra 10 do cabecalho): a cor de fundo (CGRAM 0) troca na 1a linha B e volta na 1a linha A seguinte;
        ; entram na lista como trocas sinteticas (indice $80), em ordem de linha
        ldx.w #$8014
        stx.b HP
        lda.b [HP]
        beq .bbn
        sta.w PLT2
        ldx.w #$8017            ; cor de fundo B = indice cru 0 convertido com o estado B
        stx.b HP
        lda.b [HP]
        jsr CvSet
        jsr Raw0
        sta.w PLYT
        sep #$20
        ldx.w #$8016            ; cor de fundo A = idem com o estado A
        stx.b HP
        lda.b [HP]
        jsr CvSet
        jsr Raw0
        sta.w PLCUR
        sep #$20
        lda.b KK
        sta.b HP+2
        lda.w PLT2
        jsr PlIns               ; A = linha; nova = PLYT (B), antiga = PLCUR (A)
        ldx.w #$8015
        stx.b HP
        lda.b [HP]
        beq .bbn
        sta.w PLT2
        rep #$20
        lda.w PLYT              ; volta: nova = A, antiga = B
        ldx.w PLCUR
        sta.w PLCUR
        stx.w PLYT
        sep #$20
        lda.w PLT2
        jsr PlIns
.bbn:   lda.w PLC
        bne .tb
        rts
.tb:    ; tabela do HDMA (pv5: DUAS copias -- monta na que o HDMA nao esta' usando; o ponteiro so' troca no fim, no mesmo vblank)
        rep #$20
        lda.w PLO
        eor.w #PLH2-PLH         ; alterna a copia (0 <-> $0280)
        sta.w PLO
        tay                     ; Y = posicao na tabela (a partir da copia livre)
        sep #$20
        ldx.w #$0000
        stx.w PLJ
        stz.w PLCUR
        stz.w PLCUR+1
.fw:    ldx.w PLJ
        lda.w PLW,x
        cmp.b #$08
        bcs .f1
        jmp .fn
.f1:    sec
        sbc.b #$07              ; linha SNES = linha NES - 7 (como as tabelas dos trechos)
        cmp.b #224
        bcc .f2
        jmp .fn
.f2:
        sta.w PLYT
        stz.w PLYT+1
        lda.w PLW+1,x
        jsr PlCg
        bcc .f3
        jmp .fn
.f3:    sta.w PLT               ; endereco da CGRAM
        lda.w PLON
        bne .ne
        ; 1a entrada: inocua na linha 0 (reescreve a cor antiga desta troca)
        lda.b #$01
        sta.w PLON
        sty.w PLLC
        lda.b #$01
        sta.w PLH,y
        iny
        jsr PlOld
.ne:    rep #$20
        lda.w PLYT
        cmp.w PLCUR
        beq .sh
        bcs .gp
.sh:    lda.w PLCUR             ; mesma linha (ou antes): vai para a linha seguinte
        inc
        cmp.w #224
        bcc .sh2
        sep #$20
        bra .fn
.sh2:   sta.w PLYT
.gp:    lda.w PLYT               ; intervalo > 127: entradas de enchimento (cor antiga)
        sec
        sbc.w PLCUR
        cmp.w #$0080
        bcc .gk
        sep #$20
        ldx.w PLLC
        lda.b #$7F
        sta.w PLH,x
        sty.w PLLC
        lda.b #$01
        sta.w PLH,y
        iny
        ldx.w PLJ
        jsr PlOld
        rep #$20
        lda.w PLCUR
        clc
        adc.w #$007F
        sta.w PLCUR
        bra .gp
.gk:    sep #$20
        ldx.w PLLC
        sta.w PLH,x             ; contador da entrada anterior = intervalo
        sty.w PLLC
        lda.b #$01
        sta.w PLH,y
        iny
        lda.w PLT
        sta.w PLH,y
        iny
        sta.w PLH,y
        iny
        ldx.w PLJ
        lda.w PLW+2,x           ; cor nova
        sta.w PLH,y
        iny
        lda.w PLW+3,x
        sta.w PLH,y
        iny
        ldx.w PLYT
        stx.w PLCUR
.fn:    rep #$20
        lda.w PLJ
        clc
        adc.w #$0008
        sta.w PLJ
        lsr
        lsr
        lsr
        sep #$20
        cmp.w PLC
        bcs .fe
        brl .fw
.fe:    lda.w PLON
        beq .out
        lda.b #$00
        sta.w PLH,y             ; fim da tabela
        lda.b #$03              ; canal 6: direto, modo 3 ($2121, $2121, $2122, $2122)
        sta.w $4360
        lda.b #$21
        sta.w $4361
        rep #$20
        lda.w PLO
        clc
        adc.w #PLH
        sta.w $4362             ; ponteiro do canal 6 = copia recem-montada
        sep #$20
        stz.w $4364
.out:   rts
; PlOld: grava na tabela (Y) os 4 bytes {endereco, endereco, cor antiga} da troca PLJ (endereco em PLT)
PlOld:  lda.w PLT
        sta.w PLH,y
        iny
        sta.w PLH,y
        iny
        ldx.w PLJ
        lda.w PLW+4,x
        sta.w PLH,y
        iny
        lda.w PLW+5,x
        sta.w PLH,y
        iny
        rts
; PlIns: A = linha; insere na lista (ordenada por linha) a troca sintetica {linha, $80, PLYT (nova), PLCUR (antiga)}; PLC++
PlIns:  sta.w PLT
        rep #$20
        lda.w PLC
        and.w #$00FF
        asl
        asl
        asl
        tax                     ; X = fim da lista
        sep #$20
.f:     cpx.w #$0000            ; desloca (8 B) as entradas com linha > A
        beq .put
        lda.w PLW-8,x
        cmp.w PLT
        beq .put
        bcc .put
        rep #$20
        lda.w PLW-8,x
        sta.w PLW,x
        lda.w PLW-6,x
        sta.w PLW+2,x
        lda.w PLW-4,x
        sta.w PLW+4,x
        lda.w PLW-2,x
        sta.w PLW+6,x
        txa
        sec
        sbc.w #$0008
        tax
        sep #$20
        bra .f
.put:   lda.w PLT
        sta.w PLW,x
        lda.b #$80
        sta.w PLW+1,x
        rep #$20
        lda.w PLYT
        sta.w PLW+2,x
        lda.w PLCUR
        sta.w PLW+4,x
        sep #$20
        inc.w PLC
        rts
; PlCg: A = indice NES (0..31, ja' sem os espelhos; $80 = sintetica: cor de fundo) -> A = endereco da CGRAM; carry = 1 se nao se aplica
PlCg:   cmp.b #$80
        bne .r
        lda.b #$00
        clc
        rts
.r:     cmp.b #$10
        bcs .ob
        bit.b #$03
        bne .ok
        cmp.b #$00
        bne .no
.ok:    clc
        rts
.ob:    and.b #$0F
        sta.w PLT2
        and.b #$03
        beq .no
        sta.w PLT
        lda.w PLT2
        and.b #$0C
        asl
        asl
        ora.w PLT
        ora.b #$80
        clc
        rts
.no:    sec
        rts

; ---- BMode (IRQ): faixa B de tons de cinza/enfase (palavra 10 do cabecalho != 0): paleta B do fundo (+$1360) na CGRAM 32.. (BG2 do modo 0) e dos sprites (+$1380) nas
;      paletas de OBJ 4-7 (o core ja' pos o BG2 no TM e a paleta +4 nos sprites das linhas B); liga o canal 7 (rolagem do BG2). ----
BMode:
        ldx.w #$8014
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        bne .on
        rts
.on:    ldx.w #$8017            ; estado B {enfase, cinza} (palavra 11, byte alto)
        stx.b HP
        lda.b [HP]
        jsr CvSet
        lda.b #$20              ; BG2 (modo 0): CGRAM 32..47
        sta.w $2121
        ldx.w #$9360
        ldy.w #$0010
        jsr CvRun
        ldx.w #$9380            ; OBJ 4..7: CGRAM $C0 + 16 p (4 cores cada)
        lda.b #$C0

.ob:    sta.w $2121
        sta.w CVT
        ldy.w #$0004
        phx
        jsr CvRun
        plx
        rep #$20
        txa
        clc
        adc.w #$0008
        tax
        sep #$20
        lda.w CVT
        clc
        adc.b #$10
        sta.w CVT
        bne .ob
        lda.b HDM
        ora.b #$80
        sta.b HDM
        sta.w $420C
        rts

; ---- AEmph (IRQ): paleta A com ENFASE (estado A, palavra 11 byte baixo, bits 3:1 != 0): reconverte do indice cru (o core so' aplica o cinza) ----
AEmph:
        ldx.w #$8016
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        and.b #$0E
        bne .on
        rts
.on:    lda.b [HP]
        jsr CvSet
        stz.w $2121
        ldx.w #$9360
        ldy.w #$0010
        jsr CvRun
        ldx.w #$9380
        lda.b #$80

.ob:    sta.w $2121
        sta.w CVT
        ldy.w #$0004
        phx
        jsr CvRun
        plx
        rep #$20
        txa
        clc
        adc.w #$0008
        tax
        sep #$20
        lda.w CVT
        clc
        adc.b #$10
        sta.w CVT
        cmp.b #$C0
        bne .ob
        rts

; ---- conversao indice cru -> BGR555 (tabela PalEmph: mesma paleta do core) ----
CVM     = $0AF0         ; mascara do indice ($30 = cinza, $3F = normal)
CVO     = $0AF2         ; 2 B: enfase * 128 (deslocamento na tabela)
CVT     = $0AF4         ; endereco da CGRAM corrente (laco dos OBJ)
CVX     = $0AF6         ; 2 B
; CvSet: A = estado {bits 3:1 enfase, bit 0 cinza}
CvSet:  pha
        lda.b #$3F
        sta.w CVM
        pla
        pha
        lsr
        bcc .ng
        lda.b #$30
        sta.w CVM
.ng:    pla
        rep #$20
        and.w #$000E
        asl
        asl
        asl
        asl
        asl
        asl                     ; (enfase*2)*64 = enfase*128
        sta.w CVO
        sep #$20
        rts
; CvRun: X = endereco no buffer (banco KK) das palavras cruas, Y = quantas; grava na CGRAM (endereco ja' em $2121); devolve em CVT o endereco de partida da CGRAM
CvRun:  lda.b KK
        sta.b HP+2
        stx.b HP
        sty.w CVX
        ldy.w #$0000
.c:     lda.b [HP],y
        jsr Cv1
        sep #$20
        sta.w $2122
        xba
        sta.w $2122
        iny
        iny
        dec.w CVX
        bne .c
        rts
; Cv1: A (8 bits) = indice cru -> A (16 bits, rep #$20 na saida) = cor
Cv1:    and.w CVM
        rep #$20
        and.w #$003F
        asl
        clc
        adc.w CVO
        phx
        tax
        lda.l $7E3000,x         ; (player_pc) a tabela da paleta escolhida, copiada para a WRAM no boot (mesmos ciclos da ROM do banco 0)
        plx
        rts

; Raw0: A (16 bits) = indice cru da cor 0 (+$1360) convertido pelo estado do CvSet
Raw0:   ldx.w #$9360
        stx.b HP
        lda.b [HP]
        jmp Cv1
; PlEmph: estado A com enfase (palavra 11, byte baixo): troca as cores nova/antiga das PLC entradas da lista pelas convertidas dos indices crus (+6 nova, +7 antiga)
PlEmph: ldx.w #$8016
        stx.b HP
        lda.b [HP]
        bit.b #$0E
        beq .x
        jsr CvSet
        ldx.w #$0000
        lda.w PLC
        sta.w CVT
.l:     lda.w PLW+6,x
        jsr Cv1
        sta.w PLW+2,x
        sep #$20
        lda.w PLW+7,x
        jsr Cv1
        sta.w PLW+4,x
        sep #$20
        rep #$20
        txa
        clc
        adc.w #$0008
        tax
        sep #$20
        dec.w CVT
        bne .l
.x:     rts

; BankOf: A = buffer (0..3) -> A = banco do SNES ($70, $71, $72, $74: o 4o buffer fica em $3A0000, depois da area estatica do core)
; ---- PRE-CARGA PELO CICLO (2026-11-11) ----
; Jogos que animam o fundo trocando bancos de CHR em ciclo (SMB3: 4 estados a cada 8 quadros; HUD do Kirby) precisam de mais compostos do que as 4 posicoes;
; cada passo seria uma falta (carga de 1..4 KB, quadros segurados).  O player aprende, a cada troca, qual composto veio depois de qual (tabela de 8
; sucessores) e, com o cache em dia (nada faltando, nenhuma carga), carrega o SUCESSOR previsto do composto atual numa posicao que nao e' usada pelo
; quadro exibido, nem pelo confirmado, nem pelo candidato.  Se o quadro seguinte pedir outra coisa, a pre-carga e' abortada (CacheCheck .miss) e a
; carga normal segue: nunca se exibe nada que nao esteja inteiro na VRAM (mesma regra do cache).
PFT     = $0E40         ; 8 x {de: 4 bancos, para: 4 bancos}
PFV     = $0E80         ; 8 x 1 = entrada valida
PFR     = $0E88         ; proxima entrada a substituir (rodizio 0..7)
CUK     = $0E90         ; compostos de fundo do candidato (ate' 4 x 4); PVK logo depois (deslocamento positivo: indices nunca cruzam o banco)
LDPF    = $0EA1         ; 1 = a carga em andamento e' pre-carga
PFPOS   = $0EA2         ; posicoes carregadas por pre-carga ainda nao usadas (mascara)
PNEW    = $0EA3         ; novos no candidato
PGONE   = $0EA4         ; sumidos
PNI     = $0EA5         ; indice do novo
PGJ     = $0EA6         ; indice do sumido
PJ      = $0EA7
CUN     = $0EA8
PVN     = $0EA9
PVK     = $0EB0         ; compostos de fundo do candidato anterior (ate' 4 x 4)
DG_PFL  = $0EC2         ; (diagnostico, 16 bits) pre-cargas iniciadas
DG_PFH  = $0EC4         ; (16 bits) compostos novos que ja' estavam na VRAM por pre-carga (acertos)
DG_PFM  = $0EC6         ; (16 bits) compostos novos que faltaram (carga normal)
TLIM    = $0EC9         ; linha limite para comecar um pedaco (por chamada)
DG_LDV  = $0EC8         ; (diagnostico) linha V (byte baixo) na entrada do CacheLoad

PfReset:                        ; partida e CacheReset
        ldx.w #$0000
.z:     stz.w PFT,x
        inx
        cpx.w #$0088            ; $0E40-$0EC7: tabela, estado e contadores
        bne .z
        rts

; InCU / InPV: carry = 1 se KEY[0..3] esta' em CUK / PVK
InCU:   ldx.w #$0000
        lda.w CUN
        bra InL
InPV:   ldx.w #PVK-CUK
        lda.w PVN
InL:    sta.w PJ
.l:     lda.w PJ
        beq .no
        rep #$20
        lda.w CUK,x
        cmp.w KEY
        bne .d
        lda.w CUK+2,x
        cmp.w KEY+2
        bne .d
        sep #$20
        sec
        rts
.d:     sep #$20
        inx
        inx
        inx
        inx
        dec.w PJ
        bra .l
.no:    clc
        rts

; KEY <- CUK/PVK no indice X*4 (X = deslocamento ja' multiplicado)
KeyAt:  rep #$20
        lda.w CUK,x
        sta.w KEY
        lda.w CUK+2,x
        sta.w KEY+2
        lda.w #$FFFF
        sta.w KEY+4
        sta.w KEY+6
        sep #$20
        rts

PfLearn:
        stz.w CUN
        ldx.w #$0000
.l:     stx.w CI
        jsr KeyBg
        jsr InCU
        bcs .nx
        lda.w CUN
        cmp.b #$04
        bcs .nx
        rep #$20
        lda.w CUN
        and.w #$0003
        asl
        asl
        tax
        lda.w KEY
        sta.w CUK,x
        lda.w KEY+2
        sta.w CUK+2,x
        sep #$20
        inc.w CUN
.nx:    ldx.w CI
        inx
        cpx.w SEGN
        bne .l
        ; novos (em CUK, nao em PVK) e sumidos (em PVK, nao em CUK)
        stz.w PNEW
        stz.w PGONE
        ldx.w #$0000
.n1:    txa
        cmp.w CUN
        bcs .n1f
        phx
        rep #$20
        txa
        asl
        asl
        tax
        sep #$20
        jsr KeyAt
        jsr InPV
        bcs .n1n
        inc.w PNEW
        lda $01,s
        sta.w PNI
        jsr FindBg              ; o novo ja' esta' na VRAM?  por pre-carga = acerto
        cmp.b #$FF
        beq .n1m
        rep #$20
        and.w #$0003
        tax
        sep #$20
        lda.w BitT,x
        and.w PFPOS
        beq .n1n
        lda.w BitT,x
        eor.b #$FF
        and.w PFPOS
        sta.w PFPOS
        rep #$20
        inc.w DG_PFH
        sep #$20
        bra .n1n
.n1m:   rep #$20
        inc.w DG_PFM
        sep #$20
.n1n:   plx
        inx
        bra .n1
.n1f:   ldx.w #$0000
.n2:    txa
        cmp.w PVN
        bcs .n2f
        phx
        rep #$20
        txa
        asl
        asl
        clc
        adc.w #PVK-CUK
        tax
        sep #$20
        jsr KeyAt
        jsr InCU
        bcs .n2n
        inc.w PGONE
        lda $01,s
        sta.w PGJ
.n2n:   plx
        inx
        bra .n2
.n2f:   lda.w PNEW
        cmp.b #$01
        bne .cp
        lda.w PGONE
        cmp.b #$01
        bne .cp
        jsr PfRec               ; uma troca limpa: sumido -> novo
.cp:    ldx.w #$0000            ; PVK <- CUK
.c:     lda.w CUK,x
        sta.w PVK,x
        inx
        cpx.w #$0010
        bne .c
        lda.w CUN
        sta.w PVN
        rts

; PfRec: grava PVK[PGJ] -> CUK[PNI] (substitui a entrada com o mesmo 'de', senao a do rodizio)
PfRec:  rep #$20
        lda.w PGJ
        and.w #$0003
        asl
        asl
        clc
        adc.w #PVK-CUK
        tax
        sep #$20
        jsr KeyAt               ; KEY = sumido
        jsr PfFind              ; A = entrada ou $FF
        cmp.b #$FF
        bne .e
        lda.w PFR
        pha
        inc
        and.b #$07
        sta.w PFR
        pla
.e:     rep #$20
        and.w #$0007
        tay                     ; Y = entrada
        asl
        asl
        asl
        tax                     ; X = 8 * entrada
        lda.w KEY
        sta.w PFT,x
        lda.w KEY+2
        sta.w PFT+2,x
        phx
        lda.w PNI
        and.w #$0003
        asl
        asl
        tax
        lda.w CUK,x
        sta.w KEY
        lda.w CUK+2,x
        plx
        sta.w PFT+6,x
        lda.w KEY
        sta.w PFT+4,x
        sep #$20
        tyx
        lda.b #$01
        sta.w PFV,x
        rts

; PfFind: A = entrada valida cujo 'de' = KEY[0..3], senao $FF
PfFind: ldx.w #$0000
.f:     lda.w PFV,x
        beq .n
        phx
        rep #$20
        txa
        asl
        asl
        asl
        tax
        lda.w PFT,x
        cmp.w KEY
        bne .d
        lda.w PFT+2,x
        cmp.w KEY+2
        bne .d
        sep #$20
        plx
        txa
        rts
.d:     sep #$20
        plx
.n:     inx
        cpx.w #$0008
        bne .f
        lda.b #$FF
        rts

; Prefetch: laco principal, cache em dia e nenhuma carga.  Para cada composto do candidato preparado, se o sucessor aprendido nao esta' na VRAM nem e'
; usado pelo candidato, carrega-o numa posicao livre (nunca a do quadro exibido, do confirmado ou do candidato).  Uma por vez.
Prefetch:
        stz.w PJ
.l:     lda.w PJ
        cmp.w PVN
        bcs .fim
        rep #$20
        lda.w PJ
        and.w #$0003
        asl
        asl
        clc
        adc.w #PVK-CUK
        tax
        sep #$20
        jsr KeyAt
        jsr PfFind
        cmp.b #$FF
        beq .nx
        rep #$20
        and.w #$0007
        asl
        asl
        asl
        tax
        lda.w PFT+4,x           ; KEY = sucessor
        sta.w KEY
        lda.w PFT+6,x
        sta.w KEY+2
        sep #$20
        lda.w PJ
        pha
        jsr InPV
        pla
        sta.w PJ
        bcs .nx
        jsr FindBg
        cmp.b #$FF
        bne .nx                 ; ja' residente
        jsr StartPf
        bcs .fim                ; iniciada
.nx:    inc.w PJ
        bra .l
.fim:   rts

; StartPf: como a 1a passada do StartBg (nunca uma posicao do exibido, do confirmado ou do candidato); carry = 1 se iniciou
StartPf:
        lda.b #$FF
        sta.w CT1
        stz.w RCNT
        ldx.w #$0000
.sv:    lda.w BitT,x
        and.w CUBG
        bne .nx
        lda.w BitT,x
        and.w NDBG
        bne .nx
        lda.w BitT,x
        and.w C_NDBG
        bne .nx
        jsr OvBg
        cmp.w RCNT
        bcc .nx
        beq .nx
        sta.w RCNT
        txa
        sta.w CT1
.nx:    inx
        cpx.w #$0004
        bne .sv
        lda.w CT1
        cmp.b #$FF
        bne .got
        clc
        rts
.got:   rep #$20
        and.w #$0003
        tax
        asl
        asl
        tay
        lda.w CBT,y
        sta.w OLDT
        lda.w CBT+2,y
        sta.w OLDT+2
        lda.w #$FFFF
        sta.w OLDT+4
        sta.w OLDT+6
        sep #$20
        lda.w CBV,x
        sta.w OLDV
        stz.w CBV,x
        txa
        sta.w LDPOS
        lda.w BitT,x
        ora.w PFPOS
        sta.w PFPOS
        stz.w LDKIND
        lda.b #$04
        sta.w LDN
        jsr CopyKey
        lda.b #$01
        sta.w LDPF
        sta.w LDK               ; por ultimo: o IRQ so' olha a carga com LDK != 0
        rep #$20
        inc.w DG_PFL
        sep #$20
        sec
        rts

BankOf: phx
        rep #$20
        and.w #$0003
        tax
        sep #$20
        lda.l BankTab,x
        plx
        rts
BankTab: db $70, $71, $72, $74

; PlExp: PLR (PLC x 4 B crus) -> PLW (8 B: linha, indice, cor nova, cor antiga, nova crua, antiga crua) com o estado A (palavra 11, byte baixo)
PLR     = $0D00
C_NDBG  = $0AF8         ; posicoes de fundo usadas pelo conjunto confirmado
PlExp:  ldx.w #$8016
        stx.b HP
        lda.b [HP]
        jsr CvSet
        ldx.w #$0000            ; X = 4 j (PLR), Y = 8 j (PLW)
        ldy.w #$0000
        lda.w PLC
        sta.w CVT
.l:     lda.w PLR,x
        sta.w PLW,y
        lda.w PLR+1,x
        sta.w PLW+1,y
        lda.w PLR+2,x
        sta.w PLW+6,y
        jsr Cv1
        sta.w PLW+2,y
        sep #$20
        lda.w PLR+3,x
        sta.w PLW+7,y
        jsr Cv1
        sta.w PLW+4,y
        sep #$20
        inx
        inx
        inx
        inx
        rep #$20
        tya
        clc
        adc.w #$0008
        tay
        sep #$20
        dec.w CVT
        bne .l
        rts
