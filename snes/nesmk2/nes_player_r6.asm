; nes_player_v2.asm -- player do NES para o sd2snes Mk.II (v2 = v0 + mapeamento de controles do Mk.III 2.18.1 + controle 2 + combos + HUD de diagnostico), 65816, assembler asar.   SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
; Escrito para este projeto a partir da arquitetura do player do STorm2600 (MESMO AUTOR; ca65): IRQ de V, DMA do buffer da
; PSRAM, HDMA indireto lendo o proprio buffer travado, controle pela janela de registradores do core ($2020-$202F), descongelamento do S-DSP (SpcUnmute),
; combinacao L+R+Select+X = volta ao menu.  Nao emula nada do NES: mostra o que o FPGA (nes_xlat) gravou.
;
; MODO DE VIDEO: BG modo 0 (BG1 2bpp 4 cores por paleta) + OBJ 8x8 4bpp; 224 linhas (sem overscan; recorte das linhas NES 8..231).  ORCAMENTO DE DMA (NTSC 224 linhas =
; 6.123 B no vblank, SNESdev Timing): tilemap 4096 + OAM 544 + CGRAM 32 + 4x8 = 4.704 B por quadro (77%); HDMA durante a imagem: 224 x (4 + 1) = 1.120 B.
;
; MAPA DA VRAM (palavras):  $0000 CHR dos BG tabela 0 (256 tiles 2bpp = 4 KB) | $1000 tabela 1 | $2000 mapa do BG1 (2 telas 32x32 = 2 KB palavras... 4 KB bytes) | $4000 CHR dos OBJ 4bpp (16 KB)
;   BG12NBA ($210B) e' escrito POR LINHA por HDMA (0 = tabela 0 em $0000, 1 = tabela 1 em $1000 palavras = $2000 bytes).  OBJSEL ($2101) = $02: base de nomes em $4000 palavras, 8x8.
; PSRAM (ver nes_xlat.v): buffer n em banco $70+n offset $8000: +$0000 cabecalho, +$1100 OAM, +$1320 paleta BG, +$1340 paleta OBJ, +$1400 rolagem (240 x 4 B), +$1800 base do BG (240 x 1 B);
;   area estatica em $73:8000: +$0000 mapa do BG1, +$2000 CHR BG tabela 0, +$3000 tabela 1, +$4000 CHR OBJ.
; Configuracao em $00:FF00..FF07: 'N','E','S',$A3, mapper, PRG/16 KB, CHR/8 KB, espelhamento (2 = vertical, 3 = horizontal).  A ROM do NES (PRG depois CHR, sem cabecalho iNES) vai no
; mesmo arquivo, a partir de $00:8000 do arquivo (= PSRAM $008000, ROM_BASE do nes_top): montado pelo firmware (src/nesmk2.c).

; asar 1.x evaluates expressions left to right unless told otherwise; asar 2 (the
; version this player was written for) always uses operator priority.  Same image from both.
if !assembler_ver < 20000
        math pri on
endif
lorom
!NOOBJ ?= 0
; VARIANTES DE TESTE NO CONSOLE (2026-11-11, riscos nos sprites): cada uma desliga UMA fonte de escrita por linha durante a imagem
!NOPALL ?= 0                    ; A: sem a paleta por linha (lista de trocas, HDMA canal 6 na CGRAM)
!NOBMODE ?= 0                   ; B: sem o cinza/enfase por linha (faixa B, canal 7 e paletas B)
!OBJFIX ?= 1                    ; OBJSEL fixo em $0A (so' com os cores que gravam o bit de nome pela tabela da linha; 0 = OBJSEL da linha 8, para os cores da pv3)
!NOHOBJ ?= 1                    ; OBJSEL ($2101) NUNCA por HDMA (canal 4 desligado; escrito uma vez no vblank).  PADRAO desde 2026-11-11 (variante C aprovada no console:
                                ; o OBJSEL escrito durante a imagem causava os riscos nos sprites).  Exige os cores com o bit de nome da OAM pela tabela da linha (nes_xl_frame).
!NOHTM ?= 0
!PADTST ?= 0                    ; (player_pc) so' para teste (asar -DPADTST=1): simula L+R+Esquerda+Y nos 2 primeiros de cada 256 IRQs (o replay nao tem controle do SNES)
!NOFBK ?= 1                    ; (pv6b) 1 = sem o blank de seguranca: IRQ atrasado pula a OAM e as paletas do quadro (0 = blank antigo da pv5/pv6)
!DIAGRIT ?= 0                   ; player de DIAGNOSTICO do ritmo (2026-11-11): HUD ligado na partida com contadores por quadro do SNES (ver DiagIrq/BuildHud)
!FDS ?= 0                       ; 1 = the Famicom Disk System player (fds_snes.bin, the FDS of the Mk.II by AndinhoNFS - STorm FDS, GPL-2.0-only): this player + the side change on L (FdsLado)
LCMB    = $0E11             ; (DIAGRIT) combo do quadro anterior (combo diferente rearma o latch)
RQRST   = $0E12             ; (DIAGRIT) 1 = o laco principal esvazia e recarrega o cache de tiles (L+R+Select)
NTSCB   = $0E10             ; $40 = SNES NTSC ($213F bit 4 = 0): vai no bit 6 do registrador 7 (o core amarra o ce ao SNES_SYSCLK); 0 = PAL
macro vmark(i)
if !DIAGRIT == 1
        php
        sep #$20
        pha
        lda.w $2137
        lda.w $213D
        sta.w $0ED0+<i>*2
        lda.w $213D
        and.b #$01
        sta.w $0ED1+<i>*2
        pla
        plp
endif
endmacro
; (DIAGRIT) marcas de linha V por etapa do IRQ em $0ED0 (16 bits cada): 0 entrada, 1 inicio do DMA do mapa, 2 fim do mapa, 3 inicio da OAM, 4 fim da OAM,
; 5 inicio das paletas, 6 fim das paletas, 7 inicio do CacheLoadPf, 8 inicio do CacheHdma, 9 fim do CacheHdma, 10 fim do CacheLoad, 11 fim do IRQ; $FFFF = nao passou
DG_HLD  = $0E00             ; (DIAGRIT) 16 bits: quadros do SNES em que o quadro exibido NAO mudou (segurado)
DG_PUL  = $0E02             ; 16 bits: quadros do NES pulados (passo do contador exibido >= 2)
DG_VOL  = $0E04             ; 16 bits: voltas para tras (contador exibido diminuiu)
DG_LST  = $0E06             ; contador do quadro exibido no quadro anterior do SNES
DG_ATR  = $0E07             ; atraso atual: publicados - exibido
DG_MAX  = $0E08             ; atraso maximo
DG_INI  = $0E09             ; 0 = ainda nao ha' quadro anterior
DG_Q    = $0E0A             ; 16 bits: quadros do SNES desde a partida
DG_SKP  = $0E0D             ; (DIAGRIT) 1 = acabou de fechar a tela: nao conta ate' o 1o quadro exibido depois da recarga do cache
DG_CAC  = $0E0E             ; (DIAGRIT) 16 bits: segurados COM quadro novo publicado (cache nao pronto); DG_HLD = segurados sem quadro novo (core)
DG_SCR  = $0E0C             ; (DIAGRIT) 1 = a tela de texto esta' na VRAM (ao sair: cache e paginas esvaziados, tudo recarregado)                     ; D: TM ($212C) nunca por HDMA (canal 3 desligado; escrito uma vez no vblank)
!OAMV ?= 0
!DBGV ?= 0                 ; 1 = grava em $03D0/$03D1 a linha do inicio do DMA da OAM (depuracao de tempo do vblank)                 ; 0 = normal; 1 = escreve a OAM duas vezes por vblank; 2 = tela apagada durante a escrita (testes do fantasma do Balloon Fight)

WIN     = $2020             ; janela de registradores do core ($2020-$202F)
; direct page
SBIT    = $13
KK      = $2E
HP      = $20               ; ponteiro longo (3 bytes) para o cabecalho do buffer travado
FLG     = $24
TM      = $25
JL      = $26
JH      = $27
NESP    = $28
TMPV    = $29
NOTE    = $2A               ; quadros restantes do aviso PAL (tela so com o texto)
IGR     = $2B               ; latch dos combos (1 = ja disparado; nasce armado, como o Mk.III)
HUD     = $2C               ; 1 = texto de diagnostico ligado
CMB     = $2D               ; combo detectado neste quadro (0 nenhum, 1 = HUD, $80 = reinicia o jogo, $81 = volta ao menu)
IRQC    = $30               ; contador de IRQs do player (mostrado no HUD)
NESP2   = $31               ; controle 2 (byte NES)
JL2     = $32
JH2     = $33
TRBC    = $34               ; turbo: quadros ate a proxima troca de fase
TRBP    = $35               ; turbo: fase atual (1 = botao do NES apertado, 0 = solto)
JT      = $38               ; indice (9 bits) do tile de CHR-RAM tirado do diario (2 bytes)
T8      = $3A               ; JT * 8 (2 bytes)
IMGON   = $3C               ; 1 = a imagem ja foi ligada (o player nasce com a tela apagada e a paleta preta)
BLANKED = $3D               ; 1 = tela apagada de proposito (carga em lote de tiles de CHR-RAM)
RESYNC  = $3E               ; 1 = o diario estourou: copiar a CHR inteira
TILC    = $3F               ; tiles copiados (contador de baixa ordem, HUD)
NUF     = $41               ; bits de 'a tabela por linha MUDA neste quadro' (cabecalho palavra 5: bit0 OBJSEL, bit1 TM, bit2 TMW)
TMU     = $42               ; TM uniforme do quadro (linha 8)
HDM     = $43
DISP    = $44               ; buffer exibido (o travado)
MVER    = $48               ; versao do mapa ja' copiada para a VRAM (cabecalho do buffer, palavra 8)
HOLDN   = $4A               ; quadros seguidos segurando (o cache aproxima a partir de HOLDMAX)
HOLDMAX = 255             ; aproximacao DESLIGADA (testada com 2: buracos pretos no SMB3, pior que segurar; ver PAUSA)
C_PREPB = $4B               ; buffer do conjunto confirmado do cache (C_*: o que o IRQ usa)
C_PREPOK = $4C              ; 1 = o conjunto confirmado esta' todo na VRAM
CBUSY   = $49               ; 1 = o laco principal esta' no CacheCheck: o IRQ segura o quadro exibido e nao mexe no cache (sem 'sei': o IRQ da linha 225 nunca atrasa)
PREPB   = $46               ; buffer ja' verificado pelo laco principal ($FF = nenhum)
PREPOK  = $47               ; 1 = PREPB tem todos os bancos na VRAM
HOLD    = $45               ; 1 = cache: o quadro novo ainda nao tem os bancos na VRAM; segura o exibido
ALLOW   = $40               ; entradas do diario que ja' pertencem ao quadro exibido e ainda nao foram copiadas (cabecalho do buffer - reg 6)

; CHR-RAM: o conversor do core grava cada tile alterado na area estatica da PSRAM e o inclui no DIARIO (regs 10-12); o player copia esses tiles para a VRAM.
CT_QUOTA = 48               ; (pv6b; era 16 = o Battletoads escreve 16 por quadro na fase: sem folga) maximo de tiles por vblank; o limite real e' o tempo: CopyTiles para quando V >= VLIM (o vblank vai da linha 225 a 261)
VLIM     = 254
MAPVLIM  = 237              ; ultima linha em que o DMA do mapa pode comecar (~24 linhas: 237 + 24 < 262)
CT_BULK  = 96               ; (pv6b; era 24: apagava 2 quadros a cada 8 na fase do Battletoads) atraso acumulado (tiles) a partir do qual a tela e' apagada ate' esvaziar o diario

; ---- TURBO (SNES X = turbo do A do NES, SNES Y = turbo do B do NES) ----
; A fase troca a cada TURBO_HALF quadros: TURBO_HALF = 2 -> 2 quadros apertado + 2 solto = 15 toques por segundo a 60 quadros por segundo.  Mude so' esta constante.
TURBO_HALF = 2
if !DIAGRIT == 1
HBUF    = $2400             ; (DIAGRIT) WRAM $7E:2400: 8 linhas de texto (as 4 ultimas: cache de fundo e trechos; acima de $2200 nada usa)
else
HBUF    = $2100             ; WRAM $7E:2100: 3 linhas de texto do HUD (32 B cada; 1 byte por palavra do mapa do BG3)
endif
DGT     = $0E13             ; (DIAGRIT) contador do texto do cache
DGT2    = $0E14             ; (DIAGRIT, 2 bytes)
; (FDS) troca de lado no L.  $0E18-$0E1B: livres no player do NES (conferido: nenhum uso de $0E15-$0E3F em nes_player_r6.asm/cache.asm)
FDR8    = $0E18             ; (FDS) copia do registrador 8 do core: bit 0 = disco dentro, bits 2:1 = lado, bit 3 = protecao (sempre 0 aqui)
FDNL    = $0E19             ; (FDS) quantidade de lados (byte 9 do bloco de configuracao, escrito pelo firmware: fdsmk2.c)
FDLH    = $0E1A             ; (FDS) L: bit 0 = segurado neste aperto, bit 1 = outro botao apertado junto (este L nao vale)
FDPEND  = $0E1B             ; (FDS) 1 = no proximo IRQ, inserir o disco (bit 0 do registrador 8)
FDINI   = $0E1C             ; (FDS) 1 = o proximo IRQ e' o primeiro (L segurado ali = comecar sem disco)
TBLS    = $2000             ; WRAM $7E:2000: tabela HDMA da rolagem; $7E:2010: tabela do BG12NBA

org $008000
Reset:
        sei
        clc
        xce
        rep #$10
        sep #$20
        ldx.w #$1FFF
        txs
        phk
        plb
        lda.b #$8F
        sta.w $2100             ; forced blank
        stz.w $4200
        stz.w $420B
        stz.w $420C
        stz.b IMGON
        stz.b BLANKED
        stz.b RESYNC
        stz.b TILC
        stz.w $2121             ; CGRAM inteira em preto: nenhuma cor de lixo (da CGRAM do menu) aparece antes do primeiro quadro completo
        ldx.w #$0200
.cgz:
        stz.w $2122
        dex
        bne .cgz
        lda.b #$0A
        sta.w $2101             ; OBJSEL: OBJ 8x8, base de nomes em $4000 palavras, intervalo 1 (tabela 1 em $6000); POR LINHA via HDMA (canal 4): $0A/$0B = tabela de sprites 0/1 do NES
        stz.w $2102
        stz.w $2103
        stz.w $2105             ; BG modo 0
        stz.w $2106
        lda.b #$09
        sta.w $2107             ; BG1: mapa em $0800 palavras (r6: $2000-$3FFF e' do cache de BG), 64x32 (alterado por quadro)
        stz.w $2108
        stz.w $2109
        stz.w $210A
        stz.w $210B             ; BG1 CHR base 0 (por linha via HDMA)
        stz.w $210C
        stz.w $210D
        stz.w $210D
        stz.w $210E
        stz.w $210E
        lda.b #$80
        sta.w $2115             ; incremento da VRAM apos o byte alto
        stz.w $2124
        stz.w $2128
        stz.w $2129
        stz.w $212A
        stz.w $212B
        stz.w $2126             ; janela 1 = colunas 0-7: o PPU do NES esconde a coluna da esquerda (BG e sprites) quando $2001 bits 1/2 = 0 (TMW por linha, HDMA canal 5)
        lda.b #$07
        sta.w $2127
        lda.b #$02
        sta.w $2125             ; OBJ: janela 1 ligada
        lda.b #$22
        sta.w $2123             ; BG1 e BG2 (linhas B de cinza/enfase): janela 1 ligada
        lda.b #$11
        sta.w $212C             ; BG1 + OBJ (por quadro conforme o cabecalho)
        stz.w $212D
        stz.w $212E
        stz.w $212F
        stz.w $2130
        stz.w $2131
        stz.w $2133             ; 224 linhas

        ldx.w #$0000            ; zera o buffer de texto do HUD (WRAM nao tem valor inicial; as pontas das linhas ficam em branco)
.zb:
        stz.b CMB
        lda.b #$00
        sta.l $7E0000+HBUF,x
        inx
if !DIAGRIT == 1
        cpx.w #$0120            ; 9 linhas (diagnostico: pre-carga, posicoes do fundo, trechos e atraso do IRQ)
else
        cpx.w #$0080            ; 4 linhas (a 4a so' no diagnostico: pre-carga)
endif
        bne .zb
        lda.b #$01
        sta.b IGR               ; um combo ainda segurado atraves de um reset nao dispara de novo
        lda.w $213F             ; bit 4: 0 = SNES NTSC, 1 = PAL
        and.b #$10
        bne .pal
        lda.b #$40
        bra .ntset
.pal:   lda.b #$00
.ntset: sta.w NTSCB
        stz.w PLO               ; (pv5) tabela do canal 6: comeca na copia 0
        stz.w PLO+1
        stz.w VRFOK             ; (pv5) mapa da VRAM desconhecido: a 1a copia e' inteira
        stz.w FBK
        stz.w RFB               ; (pv6b) rodizio do mapa
        stz.w PJV               ; (pv6b) nenhum tile guardado
        stz.w RN+1              ; (pv6b) byte alto de RN16 sempre 0
        stz.w PENDBLK           ; (pv6c)
        stz.w DCNTV             ; (pv6b) nenhum quadro exibido ainda
        stz.w C_TAB             ; (pv5) tabelas dos canais 2/4 (cache): copia do confirmado
        stz.w D_TAB             ;       e do exibido
        stz.b HUD               ; texto de diagnostico DESLIGADO na partida (L+R+Start+Cima liga/desliga)
if !DIAGRIT == 1
        stz.w LCMB
        stz.w RQRST
        stz.w DG_SCR            ; diagnostico: a tela de texto so' aparece com L+R+Start+Cima (nada do HUD toca a VRAM durante o jogo)
if defined("DGTEST")
        lda.b #$01
        sta.b HUD               ; SO' TESTE NO REPLAY: tela de texto desde a partida
endif
        jsr DiagZero
        stz.w DG_SKP            ; na partida conta desde o 1o quadro
endif
        lda.b #TURBO_HALF+1
        sta.b TRBC              ; (+1: a primeira fase apertada dura TURBO_HALF quadros inteiros)
        lda.b #$01
        sta.b TRBP
        stz.b IRQC

        ; ---- configuracao do core: rodape do ROM ou NROM-256 padrao ----
        lda.b #$00
        sta.b NESP              ; mapper
        lda.b #$02
        sta.b TMPV              ; PRG 16 KB x2
        lda.b #$01
        sta.b KK                ; CHR 8 KB x1 (temporario)
        lda.l $00FF03
        cmp.b #$A3
        bne .nomagic
        lda.l $00FF04           ; bloco de configuracao em $00:FF00 (escrito pelo firmware, src/nesmk2.c; o firmware do Atari usa $FFF0/$FFF1, entao nao ali)
        sta.b NESP              ; mapper
        lda.l $00FF05
        sta.b TMPV              ; PRG em unidades de 16 KB
        lda.l $00FF06
        sta.b KK                ; CHR em unidades de 8 KB
        lda.l $00FF07
        sta.b FLG               ; espelhamento (2 = vertical, 3 = horizontal)
        bra .cfg
.nomagic:
        lda.b #$02
        sta.b FLG               ; vertical
.cfg:
        lda.b TMPV
        sta.w WIN+4
        lda.b KK
        sta.w WIN+5
        lda.b NESP
        sta.w WIN+8
        lda.b FLG
        sta.w WIN+9
if !FDS == 1
        ; (FDS) estado da troca de lado: o registrador 8 como o core o recebeu e a quantidade de lados (padrao 1 sem o bloco)
        lda.b NESP
        sta.w FDR8
        lda.b #$01
        sta.w FDNL
        lda.l $00FF03
        cmp.b #$A3
        bne .fdn1
        lda.l $00FF09
        beq .fdn1
        sta.w FDNL
.fdn1:
        stz.w FDLH
        stz.w FDPEND
        lda.b #$01
        sta.w FDINI
endif
        ; ---- save da EEPROM Bandai (16/159): o firmware carregou o .srm na janela de PRG-RAM da PSRAM ($CA000 = $19:A000 no mapa LoROM);
        ;      os 256 bytes vao para a EEPROM do core (reg 14 = endereco 0, reg 13 = byte; 10-12 sao do diario de CHR-RAM), com a CPU do NES ainda parada ----
        lda.b NESP
        cmp.b #16
        beq .eep
        cmp.b #159
        bne .noeep
.eep:
        sta.w WIN+14
        ldx.w #$0000
.eepl:
        lda.l $19A000,x
        sta.w WIN+13
        inx
        cpx.w #$0100
        bne .eepl
.noeep:
        lda.b #$01
        sta.w WIN+3             ; run: o FPGA copia PRG+CHR da PSRAM para a SRAM, converte o CHR e solta o console
        jsr PcBoot              ; (player_pc) paleta: registro 2 do core + tabela na WRAM (dentro da espera do core pronto, logo abaixo)

        ; ---- espera o core ficar pronto (reg 14: bit0 imagem na SRAM, bit1 conversao do CHR concluida) ----
        ldx.w #$FFFF
.rdy:
        lda.w WIN+14
        and.b #$03
        cmp.b #$03
        beq .ready
        dex
        bne .rdy
.ready:
        ; ---- CHR estatico para a VRAM: BG tabela 0, tabela 1, OBJ ----
        ldx.w #$0000
        stx.w $2116
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        ldx.w #$A000
        stx.w $4302
        lda.b #$73
        sta.w $4304
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$1000
        stx.w $2116
        ldx.w #$B000
        stx.w $4302
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$4000
        stx.w $2116
        ldx.w #$C000
        stx.w $4302
        ldx.w #$2000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$6000
        stx.w $2116
        ldx.w #$E000
        stx.w $4302
        ldx.w #$2000
        stx.w $4305
        lda.b #$01
        sta.w $420B

        ; ---- aviso (PAL / Dendy): o modulo nesmk2.bin grava em $00:FF08 o flag e, em $00:FE80, 32 bytes de texto ASCII (idioma do menu).  O core NTSC roda a ROM PAL no
        ; passo NTSC; o aviso aparece por 2 s numa tela so' com o texto (BG3 fica atras do BG1: so' aparece onde o fundo e' transparente, entao o jogo fica oculto nesses quadros).
        stz.b NOTE
.donote:
        ldx.w #$1800
        stx.w $2116             ; fonte (64 tiles 2bpp = 1024 B) -> VRAM $1800 (base do BG3 em $1000: tiles 256..319)
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        ldx.w #FontTiles
        stx.w $4302
        lda.b #$00
        sta.w $4304
        ldx.w #$0400
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$40
        sta.w $2121             ; CGRAM 64.. = paleta 0 do BG3 (modo 0)
        stz.w $2122
        stz.w $2122             ; cor 0: transparente
        lda.b #$FF
        sta.w $2122
        lda.b #$7F
        sta.w $2122             ; cor 1: branco
        lda.b #$FF
        sta.w $2122
        sta.w $2122
        lda.b #$FF
        sta.w $2122
        sta.w $2122
        lda.b #$1C
        sta.w $2109             ; BG3: mapa em $1C00 palavras, 32x32
        lda.b #$01
        sta.w $210C             ; BG3: CHR em $1000 (a fonte e' o tile 256+) palavras
        stz.w $2111
        stz.w $2111
        stz.w $2112
        stz.w $2112
        ldx.w #$1C00
        stx.w $2116
        ldx.w #$0400
.clr:
        stz.w $2118             ; limpa o mapa do BG3 (a VRAM nao tem valor inicial): tile 256 = espaco da fonte
        lda.b #$01
        sta.w $2119
        dex
        bne .clr
        lda.l $00FF08           ; so' com o flag PAL o modulo gravou o texto do aviso
        bne .havenote
        brl .nonote
.havenote:
        ldx.w #$0000            ; comprimento do texto
.len:
        lda.l $00FE80,x
        beq .lend
        inx
        cpx.w #$0020
        bne .len
.lend:
        stx.b KK                ; (KK e' temporario aqui)
        lda.b #$20
        sec
        sbc.b KK
        lsr
        rep #$20
        and.w #$00FF
        clc
        adc.w #$1DA0            ; linha 13, centralizado
        sta.w $2116
        sep #$20
        ldx.w #$0000
.put:
        cpx.b KK
        beq .putend
        lda.l $00FE80,x
        cmp.b #$60
        bcc .up
        sec
        sbc.b #$20              ; minusculas -> maiusculas (a fonte so' tem ASCII 32..95)
.up:
        sec
        sbc.b #$20
        bcs .okc
        lda.b #$00
.okc:
        and.b #$3F
        sta.w $2118
        lda.b #$01
        sta.w $2119
        inx
        bra .put
.putend:
        lda.b #120
        sta.b NOTE              ; 2 s a 60 quadros/s
.nonote:

        ; ---- tabelas HDMA em WRAM $7E:2000 (iguais para os 3 buffers: so' o banco muda) ----
        ; rolagem (modo 3 -> $210D,$210D,$210E,$210E): linha V=0 (nao visivel) + 2 x 112 linhas; dados em +$1400 + 4*L, L = 8 + r
        ; base do BG (modo 0 -> $210B): idem em +$1800 + L
        lda.b #$7E
        pha
        plb                     ; DB = $7E para escrever a tabela
        ; HDMA: a transferencia #0 acontece no fim da linha V=0 e vale para a linha V=1 (1a linha da imagem): entao a tabela comeca JA' na linha NES L=8
        ; (achado no emulador de referencia: com uma entrada de 1 linha na frente, a rolagem trocava uma linha tarde na divisao da barra de status)
        lda.b #$F0
        sta.w TBLS+0
        ldx.w #$9420            ; $1400 + 4*8
        stx.w TBLS+1
        lda.b #$F0
        sta.w TBLS+3
        ldx.w #$95E0            ; $9420 + 112*4
        stx.w TBLS+4
        stz.w TBLS+6
        lda.b #$F0
        sta.w TBLS+$10
        ldx.w #$9808            ; $1800 + 8
        stx.w TBLS+$11
        lda.b #$F0
        sta.w TBLS+$13
        ldx.w #$9878            ; $9808 + 112
        stx.w TBLS+$14
        stz.w TBLS+$16
        lda.b #$F0
        sta.w TBLS+$30          ; canal 4: OBJSEL ($2101) por linha, dados em +$1900 + L (mesmo esquema do canal 2)
        ldx.w #$9908            ; $1900 + 8
        stx.w TBLS+$31
        lda.b #$F0
        sta.w TBLS+$33
        ldx.w #$9978            ; $9908 + 112
        stx.w TBLS+$34
        stz.w TBLS+$36
        lda.b #$F0
        sta.w TBLS+$40          ; canal 3 (modo indireto): TM ($212C) por linha, dados em +$1A00 + L
        ldx.w #$9A08
        stx.w TBLS+$41
        lda.b #$F0
        sta.w TBLS+$43
        ldx.w #$9A78
        stx.w TBLS+$44
        stz.w TBLS+$46
        lda.b #$F0
        sta.w TBLS+$50          ; canal 5: TMW ($212E) por linha, dados em +$1B00 + L
        ldx.w #$9B08
        stx.w TBLS+$51
        lda.b #$F0
        sta.w TBLS+$53
        ldx.w #$9B78
        stx.w TBLS+$54
        stz.w TBLS+$56
        ; canal 3: TM ($212C) por linha, para o HUD ocupar as ultimas 24 linhas (so' BG3).  Trechos: 127 + 73 + 24 = 224 linhas; o IRQ reescreve os bytes de TM.
        lda.b #$7F
        sta.w TBLS+$20
        lda.b #$11
        sta.w TBLS+$21
        lda.b #$49
        sta.w TBLS+$22
        lda.b #$11
        sta.w TBLS+$23
        lda.b #$18
        sta.w TBLS+$24
        lda.b #$11
        sta.w TBLS+$25
        stz.w TBLS+$26
        phk
        plb                     ; DB = banco do codigo

        ; canal 1: rolagem ($43 = indireto, modo 3, destino $210D); canal 2: BG12NBA ($40 = indireto, modo 0, destino $210B)
        lda.b #$43
        sta.w $4310
        lda.b #$0D
        sta.w $4311
        ldx.w #TBLS
        stx.w $4312
        lda.b #$7E
        sta.w $4314
        lda.b #$40
        sta.w $4320
        lda.b #$0B
        sta.w $4321
        ldx.w #TBLS+$10
        stx.w $4322
        lda.b #$7E
        sta.w $4324
        lda.b #$40
        sta.w $4340             ; canal 4: indireto, modo 0, destino $2101 (OBJSEL)
        lda.b #$01
        sta.w $4341
        ldx.w #TBLS+$30
        stx.w $4342
        lda.b #$7E
        sta.w $4344
        lda.b #$70
        sta.w $4317
        sta.w $4327
        sta.w $4347
        sta.w $4337
        sta.w $4357
        lda.b #$40
        sta.w $4350             ; canal 5: indireto, modo 0, destino $212E (TMW)
        lda.b #$2E
        sta.w $4351
        ldx.w #TBLS+$50
        stx.w $4352
        lda.b #$7E
        sta.w $4354
        lda.b #$43
        sta.w $4370             ; canal 7: rolagem do BG2 = a do BG1 (indireto, modo 3, $210F; so' nos quadros com faixa B de cinza/enfase)
        lda.b #$0F
        sta.w $4371
        ldx.w #TBLS
        stx.w $4372
        lda.b #$7E
        sta.w $4374
        lda.b #$70
        sta.w $4377
        lda.b #$40
        sta.w $4330             ; canal 3: TM por linha, indireto do buffer travado (o IRQ troca para a tabela direta do HUD/aviso)
        lda.b #$2C
        sta.w $4331             ; destino $212C (TM)
        ldx.w #TBLS+$40
        stx.w $4332
        lda.b #$7E
        sta.w $4334
        lda.b #$3E
        sta.w $420C             ; HDMA nos canais 1, 2, 3, 4 e 5

        jsr SpcUnmute
        jsr CacheReset
        stz.b DISP
        stz.b HOLD
        lda.b #$FF
        sta.b PREPB
        sta.b MVER
        stz.b PREPOK
        lda.b #$FF
        sta.b C_PREPB
        stz.b C_PREPOK
        stz.b CBUSY
        stz.b HOLDN

        ; ---- espera o primeiro quadro publicado, liga a imagem e o IRQ de V ----
.first:
        lda.w WIN+1
        beq .first
        lda.b #$E1
        sta.w $4209             ; V-IRQ na linha 225 (inicio do vblank)
        stz.w $420A
        stz.w $4207
        stz.w $4208
        lda.b #$21
        sta.w $4200             ; V-IRQ ligado, NMI desligado, leitura automatica do controle
        cli                     ; a imagem so' e' ligada no fim do 1o IRQ (mapa, OAM e paletas do 1o quadro ja' na VRAM/CGRAM)
.idle:
if !DIAGRIT == 1
        lda.b HUD
        beq .nhd
        brl .nobulk
.nhd:                           ; (tela de texto: nada de preparo nem de carga)
        lda.w RQRST             ; (L+R+Select) cache de tiles esvaziado e recarregado do zero, so' aqui (nenhuma carga sendo iniciada)
        beq .nrq
        sei
        stz.w RQRST
        jsr CacheReset
        jsr PgReset
        lda.b #$FF
        sta.b PREPB
        stz.b PREPOK
        sta.b C_PREPB
        stz.b C_PREPOK
        cli
.nrq:
        ; tela de texto: nada de preparo nem de carga (a VRAM e' do texto)
endif
        lda.w WIN+0             ; cache: verifica o buffer mais novo fora do vblank (0..3: 4 buffers)
        and.b #$03
.pv:    cmp.b PREPB
        beq .same
        pha                     ; (pv6b) buffer novo: se o confirmado esta' pronto, ainda nao foi exibido e e' mais novo que o exibido, espera o IRQ exibi-lo
        lda.b C_PREPOK          ; (a 2a trava continua nele; trocar a trava antes deixava o IRQ exibir um buffer sem protecao, ou fora de ordem)
        beq .pgo
        lda.b C_PREPB
        cmp.b DISP
        beq .pgo
        jsr Newer
        bcc .pgo
        pla
        brl .noprep
.pgo:   pla
        brl .doprep
.same:
        lda.b PREPOK
        bne .noprep             ; pronto: nada a refazer
        lda.b HOLDN
        cmp.b #HOLDMAX
        bcs .reav               ; ja' segurou demais: reavalia (o cache aproxima)
        lda.w LDK
        bne .noprep             ; carga em andamento: espera
        lda.w OLQN
        bne .noprep             ; paginas de sprites em carga: espera
.reav:
        lda.b PREPB             ; a carga terminou: reavalia o mesmo buffer (pode faltar outro composto)
.doprep:
        sta.b PREPB
        ora.b #$80
        sta.w WIN+15            ; 2a trava (4 buffers): o core nao grava no buffer em preparo/preparado
        lda.w $2137             ; (depuracao) linha V no inicio do preparo
        lda.w $213D
        sta.w $03D6
        lda.w $213D
        lda.b PREPB             ; A = buffer (a leitura de V acima usou o A)
        jsr CacheCheck          ; trabalha no conjunto de TRABALHO (SEG*), com a imagem ligada e o IRQ livre
        php
        lda.w $2137             ; (depuracao) linha V no fim do preparo
        lda.w $213D
        sta.w $03D7
        lda.w $213D
        plp
        lda.b #$00
        rol
        sta.b PREPOK
        sei
        jsr Commit              ; copia o conjunto de trabalho para o confirmado (C_*) num trecho curto
        lda.b PREPB
        sta.b C_PREPB
        stz.b C_PREPOK          ; (pv5) so' fica pronto depois das tabelas HDMA montadas (abaixo)
        cli
        lda.b PREPOK
        beq .nobld
        lda.w CMODE
        beq .nob3               ; core sem cache: sem tabelas dos canais 2/4
        jsr TabBuild            ; (pv5) tabelas dos canais 2/4 do confirmado, na copia que o HDMA nao usa (fora do vblank)
        sei
        lda.b PREPB
        cmp.b C_PREPB           ; (nada mudou no meio? o Commit so' roda aqui, entao sempre igual)
        bne .nob2
        lda.b PREPOK
        sta.b C_PREPOK
.nob2:  cli
        bra .nobld
.nob3:  lda.b PREPOK
        sta.b C_PREPOK
.nobld:
.noprep:
        lda.b PREPOK            ; pre-carga pelo ciclo: so' com o candidato pronto, nenhuma carga e core com cache
        beq .npf
        lda.w LDK
        bne .npf
        lda.w CMODE
        beq .npf
        jsr Prefetch
.npf:
        lda.b BLANKED
        beq .nobulk
        jsr Bulk
.nobulk:
        lda.b HUD
        bne .bh
        brl .idle
.bh:    jsr BuildHud            ; monta o texto do HUD em WRAM com a imagem ligada; o IRQ so' faz o DMA
        brl .idle

; PalFlat: carry = 1 se as 16 palavras da paleta do fundo do buffer travado (KK:$9320) sao todas iguais (paleta chapada: nada foi escrito ainda ou so' preto).
PalFlat:
        ldx.w #$9320
        stx.b HP
        lda.b KK
        sta.b HP+2
        rep #$30
        ldy.w #$0000
        lda.b [HP],y
        tax
        ldy.w #$0002
.pf:    txa
        cmp.b [HP],y
        bne .pfd
        iny
        iny
        cpy.w #$0020
        bne .pf
        sep #$20
        rep #$10
        sec
        rts
.pfd:   sep #$20
        rep #$10
        clc
        rts

; ---------------------------------------------------------------- IRQ (V = 225) ----
Irq:
        rep #$30
        pha
        phx
        phy
        lda.b HP                ; o laco principal tambem usa HP (CacheCheck, Bulk): salvo aqui e devolvido no fim
        pha
        lda.b HP+2
        pha
        phb                     ; rascunho do cache ($03B0-$03C7: KEY, CI, CT0/CT1, RCUR..RTAB) usado pelos dois lados: salvo em $0470
        ldx.w #$03B0
        ldy.w #$0470
        lda.w #$0017
        mvn $00,$00
        plb
        sep #$20
        lda.w $213F             ; (depuracao) linha na entrada do IRQ
        lda.w $2137
        lda.w $213D
        sta.w $03D2
        lda.w $213D
        and.b #$01
        sta.w $03D4
        lda.w $4211             ; reconhece o IRQ
if !DIAGRIT == 1
        rep #$20
        lda.w #$FFFF
        ldx.w #$0016
.vmc:   sta.w $0ED0,x
        dex
        dex
        bpl .vmc
        sep #$20
endif
        %vmark(0)
if !DIAGRIT == 1
        lda.b HUD
        beq .dgn
        lda.b #240-200          ; (pv6c) tela de texto so' dentro do vblank (a 1a vez leva ~15 linhas: fonte + mapa)
        jsr VOk
        bcc .dgs
        jsr DiagScreen          ; tela so' de texto: o core segue rodando, o controle segue indo para ele
.dgs:   brl .padwait
.dgn:   lda.w DG_SCR
        beq .dgk
        stz.w DG_SCR            ; saindo da tela de texto: a VRAM do cache foi sobrescrita -> esvazia o diretorio e as paginas e recarrega tudo
        jsr DiagZero            ; janela nova: contadores zerados, o salto do tempo com a tela aberta e a recarga NAO entram
        lda.b #$01
        sta.w RQRST             ; cache e paginas esvaziados pelo laco principal (no IRQ, um StartBg/StartPf interrompido terminava com OLDV/OLDT de antes
                                ; do esvaziamento e pulava pedacos: posicao valida com conteudo velho)
        lda.b #$FF
        sta.b MVER              ; forca a copia do mapa
        stz.w VRFOK             ; (pv5) idem com as marcas: copia inteira
        sta.b PREPB
        stz.b PREPOK
        sta.b C_PREPB
        stz.b C_PREPOK
        sep #$20
        rep #$10
.dgk:
endif
        stz.w LATEF
        stz.w ALLV
        lda.b #250-200          ; (pv6c) IRQ que comeca depois da 250 (ou ja' na imagem): quadro SEGURADO, nada visivel escrito
        jsr VOk
        bcs .intime
        jsr Late
        lda.b #$01
        sta.b HOLD
        brl .vlate
.intime:
        lda.w PENDBLK           ; (pv6c) apagar adiado do IRQ anterior: agora, no inicio do vblank
        beq .npb
        stz.w PENDBLK
        lda.b #$8F
        sta.w $2100
        lda.b #$01
        sta.b BLANKED
.npb:
        lda.w WIN+0             ; buffer completo mais novo (0..3), amostrado UMA vez
        and.b #$03
.nok:
        ; cache de bancos (r6): o quadro novo so' e' exibido com todos os bancos na VRAM; senao segura o exibido (DISP).  A verificacao (CacheCheck) roda no
        ; laco principal, durante a imagem (PREPB/PREPOK); aqui so' se confere que o mais novo e' o preparado (senao segura 1 quadro e o laco prepara o novo)
        cmp.b C_PREPB           ; conjunto CONFIRMADO do cache (C_*): o laco principal so' o troca dentro de um trecho curto com 'sei' (Commit)
        bne .nprep
        pha
        lda.b C_PREPOK
        lsr                     ; carry = pronto
        pla
        bcc .hld
        bra .chk
.nprep: pha
        lda.w CMODE
        beq .nocm               ; core sem cache: exibe sempre
        pla                     ; o mais novo ainda nao foi preparado: mostra o ULTIMO preparado se ainda nao foi exibido
        lda.b C_PREPOK
        beq .hld
        lda.b C_PREPB
        cmp.b PREPB             ; (pv6b) so' se ainda protegido pela 2a trava: depois que o laco comeca a preparar outro buffer, o core pode escrever neste
        bne .hld
        cmp.b DISP
        beq .hld
.chk:   jsr Newer               ; (pv6b) NUNCA um quadro mais velho (ou de mesmo contador) que o exibido: regra do quadro mais recente
        bcc .hld
        bra .show
.hld:
        lda.b HOLDN
        inc
        beq .hsat
        sta.b HOLDN
.hsat:  lda.b #$01
        sta.b HOLD
        lda.b DISP
        bra .selb
.nocm:  pla
.show:  stz.b HOLD
        stz.b HOLDN
        sta.b DISP
        pha
        jsr CntOf               ; (pv6b) contador do quadro exibido
        sta.w DCNT
        lda.b #$01
        sta.w DCNTV
        lda.w C_OWIN            ; paginas de sprites do quadro que vai para a tela
        sta.w D_OWIN
        lda.w C_PUSE
        sta.w DUSE
        pla
.selb:
        sta.b SBIT
        ora.b #$80
        ora.w NTSCB             ; bit 6: SNES NTSC (cores com o ce pelo SNES_SYSCLK; os anteriores ignoram o bit)
        sta.w WIN+7             ; trava: o core nunca grava num buffer travado
        lda.b SBIT
        jsr BankOf
        sta.b KK                ; banco do buffer N
if !DIAGRIT == 1
        jsr DiagIrq
        lda.b KK                ; o codigo seguinte grava A (= banco do buffer) nos registradores de banco do DMA/HDMA
endif
        sta.w $4317
        sta.w $4327             ; banco dos dados do HDMA indireto = buffer travado
        sta.w $4347
        sta.w $4337
        sta.w $4357
        sta.w $4377
        ; DMA 1 (PRIMEIRO, logo depois de escolher o buffer: e' o mais longo, ~24 linhas): mapa do BG1 (4096 B) da COPIA DESTE BUFFER (KK:$A000; r6: mapa versionado por quadro) para a VRAM $0800 -- so' quando a versao do mapa (palavra 8 do
        ; cabecalho) difere da ja' copiada.  Segurando o quadro (cache) nada muda.
        lda.w CMODE             ; (pv5) tabelas dos canais 2/4: o ponteiro troca ANTES de tudo (instantaneo; tem de valer ja' na linha 0)
        beq .ncs
        lda.b HOLD
        bne .ncs
        jsr CacheShow
.ncs:
        lda.b #$80
        sta.w $2115
        stz.w MPLAN
        lda.b HOLD
        beq .hok
        brl .nomapdma
.hok:   jsr MapPlan             ; (pv5) 0 = nada; 1 = faixas marcadas (depois da OAM e das paletas); 2 = mapa inteiro (aqui, antes de tudo)
        sta.w MPLAN
        cmp.b #$02
        beq .mfull
        brl .nomapdma
.mfull:
        lda.w $213F             ; o DMA do mapa (4 KB) leva ~26 linhas: so' comeca se termina dentro do vblank (escrita na VRAM durante a imagem se perde);
        lda.w $2137             ; senao fica para o proximo quadro (MVER nao muda)
        lda.w $213D
        xba
        lda.w $213D
        and.b #$01
        xba
        rep #$20
        cmp.w #MAPVLIM
        bcs .mapl
        cmp.w #225
        bcs .mapok
.mapl:  sep #$20
        brl .nomapdma
.mapok: sep #$20
        ldx.w #$8010
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        sta.b MVER              ; (pv5) a decisao de copiar ja' foi tomada no MapPlan
        %vmark(1)
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b KK
        sta.w $4304
        ldx.w #$0800
        stx.w $2116
        ldx.w #$A000
        stx.w $4302
        lda.w VRFOK             ; (pv5) 1a copia (ou apos reinicio): 4096 B -- as linhas 30-31 (constantes no core) aparecem com rolagem Y 240-255
        bne .m30
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        bra .mfe
.m30:   ldx.w #$0780            ; depois: so' as linhas 0..29 de cada tela (2 x 1920 B; as 30-31 nunca mudam)
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$0C00
        stx.w $2116
        ldx.w #$A800
        stx.w $4302
        ldx.w #$0780
        stx.w $4305
        lda.b #$01
        sta.w $420B
.mfe:   ldx.w #$8002
        stx.b HP
        lda.b [HP]
        sta.w VRF               ; quadro cujo mapa esta' na VRAM
        ldx.w #$801C            ; (pv6b) quadro marcado 'mapa inteiro' pelo core (troca de cena, estouro da fila, mapa ainda em refacao): o PROXIMO quadro copiado
        stx.b HP                ; tambem e' inteiro (o mapa deste pode nao estar completo)
        lda.b [HP]
        and.b #$01
        eor.b #$01
        sta.w VRFOK
        %vmark(2)
        lda.w $213F             ; (depuracao) linha no fim do DMA do mapa ($213F zera o seletor de byte)
        lda.w $2137
        lda.w $213D
        sta.w $03D1
        lda.w $213D
        and.b #$01
        sta.w $03D3
.nomapdma:
        lda.b #260-200          ; (pv6c) registros do quadro (BG, TM, OBJSEL, TMW, HDMA dos canais 3/4/5/6): so' ate' a 259
        jsr VOk
        bcs .regok
        jsr Late
        brl .lateskip           ; fica o do quadro anterior (registros, OAM e paletas)
.regok:
        ; cabecalho: palavra 2 = flags (bit0 layout H, bit2 BG ligado, bit3 OBJ ligado)
        ldx.w #$8004
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        sta.b FLG
        ldx.w #$8008
        stx.b HP
        rep #$20
        lda.b [HP]              ; palavra 4 do cabecalho: entradas do diario empurradas ate' o fim da area visivel deste quadro (modulo 2048)
        sec
        sbc.w WIN+5             ; menos as ja' retiradas (reg 5 = bits 7:0, reg 6 = bits 10:8: lidos como palavra): so' estas podem ser copiadas antes de exibir o quadro
        and.w #$07FF
        cmp.w #$0400
        bcc .alok
        lda.w #$0000            ; (>= 1024: o quadro e' mais velho que o que ja' foi copiado)
.alok:
        cmp.w #$0100
        bcc .alok2
        lda.w #$00FF            ; satura em 255 (o limiar de lote e' 24)
.alok2:
        sep #$20
        sta.b ALLOW
        lda.b #$01
        sta.w ALLV              ; (pv6c)
        lda.b ALLOW
        ; Tabelas por linha (OBJSEL $2101, TM $212C, TMW $212E): so' viram HDMA quando o valor MUDA dentro do quadro (o core avisa no cabecalho, palavras 5 e 6); no caso comum (tudo
        ; constante, como no Marco 1) o registrador e' escrito UMA vez aqui no vblank e o canal fica desligado (menos HDMA durante a imagem e nenhuma escrita em $2101 na busca de sprites).
        ldx.w #$800A
        stx.b HP
        lda.b [HP]
        sta.b NUF
        ldx.w #$800B
        stx.b HP
        lda.b [HP]
if !OBJFIX == 1
        lda.b #$0A              ; OBJSEL FIXO: nome 0 = tabela 0 do NES ($4000), nome 1 = tabela 1 ($6000); o core grava o bit de nome de cada sprite pela tabela da linha
endif
        sta.w $2101             ; OBJSEL (com o canal 4 ligado -- so' com !NOHOBJ = 0 -- ele troca por linha a partir da 1a transferencia)
        lda.w CMODE
        beq .osn
        lda.w D_OWIN            ; cache: janela de paginas do quadro exibido
        ora.b #$02
        sta.w $2101
.osn:
        ldx.w #$800C
        stx.b HP
        lda.b [HP]
        sta.w $212E             ; TMW da linha 8
        ldx.w #$800D
        stx.b HP
        lda.b [HP]
        sta.b TMU
        lda.b NUF
        and.b #$01
        asl
        asl
        asl
        asl
        sta.b HDM
        lda.b NUF
        and.b #$04
        asl
        asl
        asl
        ora.b HDM
        ora.b #$0E
        sta.b HDM
        lda.w CMODE
        beq .hdind
        lda.b HDM
        ora.b #$14              ; canais 2 e 4 sempre (cache)
        sta.b HDM
        bra .hdset
.hdind: lda.b #$40              ; sem cache: canais 2 e 4 indiretos lendo o buffer (como antes)
        sta.w $4320
        sta.w $4340
        lda.b #$0B
        sta.w $4321
        lda.b #$01
        sta.w $4341
        ldx.w #TBLS+$10
        stx.w $4322
        ldx.w #TBLS+$30
        stx.w $4342
.hdset:
if !NOHOBJ == 1
        lda.b HDM
        and.b #$EF              ; variante C: sem o canal 4
        sta.b HDM
endif
if !NOHTM == 1
        lda.b HDM
        and.b #$F7              ; variante D: sem o canal 3 (o TM da linha 8 ja' foi escrito no $212C)
        sta.b HDM
endif
        lda.b HDM
        sta.w $420C             ; canais 1, 2, 3 sempre; 4 (OBJSEL) e 5 (TMW) so' se mudam no quadro
        lda.b FLG
        and.b #$01
        beq .lv
        lda.b #$0A              ; 32x64
        bra .sc
.lv:
        lda.b #$09              ; 64x32
.sc:
        sta.w $2107
        sta.w $2108             ; BG2 (linhas B) com o mesmo mapa
        stz.b TM
        lda.b FLG
        and.b #$04
        beq .nbg
        lda.b #$01
        sta.b TM
.nbg:
        lda.b FLG
        and.b #$08
        beq .nobj
        lda.b TM
        ora.b #$10
        sta.b TM
.nobj:
        lda.b NUF
        and.b #$02
        bne .tmnu
        lda.b TMU               ; TM constante no quadro: o valor da linha 8 (igual ao de todas as linhas)
        sta.b TM
.tmnu:
        lda.b NOTE
        beq .nonote2
        dec.b NOTE
        lda.b #$04              ; aviso: so' o BG3 (texto)
        sta.b TM
.nonote2:
if !NOOBJ == 1                  ; so' para TESTE (asar -DNOOBJ=1): player sem a camada de sprites, para isolar os pixels de sprite na comparacao com o NES
        lda.b TM
        and.b #$EF
        sta.b TM
endif
        lda.b TM
        sta.w $212C
        sta.l $7E2021           ; TM do jogo nos dois primeiros trechos da tabela HDMA do canal 3
        sta.l $7E2023
        lda.b HUD
        beq .hudoff
        lda.b #$04              ; ultimas 24 linhas: so' o BG3 (texto)
        bra .hudset
.hudoff:
        lda.b TM
.hudset:
        sta.l $7E2025
        ; canal 3: TM por linha do core (indireto, buffer travado); com o aviso PAL ou o HUD de diagnostico, a tabela direta de 3 trechos em WRAM ($7E:2020)
if !NOOBJ == 1
        bra .tmdir              ; teste sem sprites: TM direto (sem OBJ)
endif
        lda.b NOTE
        bne .tmdir
        lda.b HUD
        bne .tmdir
        lda.b NUF
        and.b #$02
        beq .tmdir              ; TM constante: tabela direta (como no Marco 1)
        lda.b #$40
        sta.w $4330
        ldx.w #TBLS+$40
        stx.w $4332
        bra .tmdone
.tmdir:
        stz.w $4330
        ldx.w #TBLS+$20
        stx.w $4332
.tmdone:

if !OAMV == 2
        lda.b #$80
        sta.w $2100             ; (teste) tela apagada durante a escrita da OAM
endif
        ; (pv5) BLANK FORCADO DE SEGURANCA: OAM + paletas + o resto levam ~10 linhas; se ja' passou da 251 (so' quadros com copia INTEIRA do mapa: core sem
        ; marcas ou troca de cena), apaga a tela ate' o fim do IRQ -- escrita na OAM/CGRAM/VRAM com a tela apagada e' valida (o topo deste quadro fica preto).
        lda.w $2137
        lda.w $213D
        xba
        lda.w $213D
        and.b #$01
        xba
        rep #$20
        cmp.w #252
        sep #$20
        bcc .nofb
        lda.b BLANKED
        bne .nofb
if !NOFBK == 0
        lda.b #$8F
        sta.w $2100
        lda.b #$01
        sta.w FBK
else
if !DIAGRIT == 1
        lda.b #$02
        sta.w $0EF1             ; (diagnostico) 2 = quadro com OAM/paletas puladas (IRQ atrasado)
endif
        jsr Late
        brl .lateskip           ; (pv6b) IRQ atrasado (>= 252 antes da OAM): SEM OAM/paletas neste quadro (ficam as do anterior; o IRQ reenvia em todo quadro),
                                ; SEM apagar a tela (o blank deixava o topo preto e estragava a tela da nave do Battletoads no console)
endif
.nofb:
if !DIAGRIT == 1
        lda.w FBK
        sta.w $0EF1             ; (diagnostico) blank de seguranca neste quadro
endif
        ; DMA 2: OAM (544 B) de KK:$9100
        %vmark(3)
        lda.w $213F             ; (depuracao) linha no inicio do DMA da OAM
        lda.w $2137
        lda.w $213D
        sta.w $03D0
        lda.w $213D
        and.b #$01
        sta.w $03D5
        lda.w CMODE
        beq .oamb
        lda.b HOLD
        bne .oamx               ; cache, segurando: a OAM do SNES ja' e' a do quadro exibido
        stz.w $2102
        stz.w $2103
        lda.b #$00
        sta.w $4300
        lda.b #$04
        sta.w $4301
        ldx.w #OAMW0            ; OAM renumerada (sombra do conjunto confirmado, WRAM)
        lda.w C_OAMS
        beq .oam0
        ldx.w #OAMW1
.oam0:  stx.w $4302
        stz.w $4304
        bra .oamd
.oamb:  stz.w $2102
        stz.w $2103
        lda.b #$00
        sta.w $4300
        lda.b #$04
        sta.w $4301
        ldx.w #$9100
        stx.w $4302
        lda.b KK
        sta.w $4304
.oamd:  ldx.w #$0220
        stx.w $4305
        lda.b #$01
        sta.w $420B
.oamx:
        %vmark(4)
if !OAMV == 3
        stz.w $2102             ; (teste) repete OAMADD depois do DMA da OAM
        stz.w $2103
endif
if !OAMV == 1
        ; (teste OAMV=1) 2a escrita da OAM (544 B) de KK:$9100
        stz.w $2102
        stz.w $2103
        lda.b #$00
        sta.w $4300
        lda.b #$04
        sta.w $4301
        ldx.w #$9100
        stx.w $4302
        lda.b KK
        sta.w $4304
        ldx.w #$0220
        stx.w $4305
        lda.b #$01
        sta.w $420B
endif
if !OAMV == 2
        lda.b #$0F
        sta.w $2100
endif
        ; DMA 3: paleta dos BG (16 palavras) em CGRAM[0..15]
        stz.w $2121
        lda.b #$00
        sta.w $4300
        lda.b #$22
        sta.w $4301
        ldx.w #$9320
        stx.w $4302
        lda.b KK
        sta.w $4304
        ldx.w #$0020
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ; DMA 4..7: paletas dos OBJ (4 x 4 palavras) em CGRAM[128+16p ..]
        lda.b #$80
        sta.w $2121
        ldx.w #$9340
        stx.w $4302
        ldx.w #$0008
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$90
        sta.w $2121
        ldx.w #$9348
        stx.w $4302
        ldx.w #$0008
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$A0
        sta.w $2121
        ldx.w #$9350
        stx.w $4302
        ldx.w #$0008
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$B0
        sta.w $2121
        ldx.w #$9358
        stx.w $4302
        ldx.w #$0008
        stx.w $4305
        lda.b #$01
        sta.w $420B
        %vmark(5)
        lda.b #258-200          ; (pv6c) paletas A/B e lista de trocas (CGRAM + canal 6): so' ate' a 257
        jsr VOk
        bcs .palok
        jsr Late
        brl .lateskip
.palok:
        jsr AEmph               ; r6n: paleta A com enfase (indices crus)
if !NOBMODE == 0
        jsr BMode               ; r6m: faixa B de cinza/enfase (paleta B no BG2 e nos OBJ 4-7; canal 7)
endif
if !NOPALL == 0
        jsr PalList             ; r6m: trocas de paleta no meio do quadro (desfaz na CGRAM + HDMA do canal 6)
endif
        lda.w PLON
        beq .nopl
        lda.b HDM
        ora.b #$40
        sta.b HDM
        sta.w $420C
.nopl:
.lateskip:
        %vmark(6)
        lda.w MPLAN             ; (pv5) faixas marcadas do mapa: por ultimo, com a trava de linha
        cmp.b #$01
        bne .nompart
        jsr MapPart
.nompart:

        ; ---- HUD: 96 bytes de WRAM ($7E:2100) -> tiles do mapa do BG3, linhas 25..27 (so' o byte baixo de cada palavra) ----
        lda.b HUD
        beq .nohuddma
        lda.b #260-200          ; (pv6c) HUD: so' ate' a 259
        jsr VOk
        bcs .hudok
        jsr Late
        brl .nohuddma
.hudok:
        lda.b #$00
        sta.w $2115             ; incrementa a VRAM depois do byte baixo
        ldx.w #$1F20
        stx.w $2116
        lda.b #$00
        sta.w $4300
        lda.b #$18
        sta.w $4301
        ldx.w #HBUF
        stx.w $4302
        lda.b #$7E
        sta.w $4304
        ldx.w #$0060
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$80
        sta.w $2115             ; incremento padrao
.nohuddma:
        lda.w CMODE
        beq .nohd2
        lda.b HOLD
        bne .nohd2
        %vmark(7)
        jsr CacheLoadPf         ; pre-carga: 1 pedaco de 1 KB antes das tabelas, se houver tempo (ver cache.asm)
        %vmark(8)
        %vmark(9)
.nohd2:
        jsr CacheLoad           ; cache: carrega bancos que faltam com o resto do vblank
.nold:
        %vmark(10)
        inc.b IRQC
        ; ---- CHR-RAM: tiles alterados (diario do core) -> VRAM ----
        ; A tela so' e' apagada/religada AQUI, no vblank (nunca no meio do quadro: religar no meio apagava a barra do topo).  Pouco atraso: copia o que cabe no vblank (limite por
        ; tempo) sem apagar.  Atraso grande (carga de cena, com o NES sem renderizar): apaga, o laco principal esvazia o diario e o proximo IRQ religa.
        lda.b BLANKED
        bne .blk
        ldx.w #CT_QUOTA
        jsr CopyTiles
        lda.b RESYNC
        bne .goblank            ; diario estourou: so' a copia inteira resolve
        lda.b ALLOW
        cmp.b #CT_BULK
        bcc .skipct
.goblank:
        lda.b #260-200          ; (pv6c) apagar so' dentro do vblank (senao fica para o proximo IRQ: RESYNC/ALLOW continuam)
        jsr VOk
        bcc .gbl
        lda.b #$8F
        sta.w $2100
        lda.b #$01
        sta.b BLANKED
        bra .skipct
.gbl:   jsr Late
        lda.b #$01
        sta.w PENDBLK           ; (pv6c) o apagar vai no INICIO do proximo IRQ (dentro do vblank), antes de tudo
        bra .skipct
.blk:
        lda.b RESYNC
        bne .skipct             ; ressincronizacao pendente
        lda.w WIN+10
        and.b #$7F
        beq .rlv                ; diario vazio: religa
        cmp.b #17               ; (pv6c) ou: no maximo 16 pendentes (um quadro do Battletoads) E nenhum deles do quadro exibido
        bcs .skipct
        lda.w ALLV              ; (pv6c) ALLOW = 0 calculado neste IRQ: os pendentes sao de quadros seguintes
        beq .skipct             ; (o Battletoads escreve 16 tiles em TODO quadro: o diario nunca fica vazio na hora do IRQ e a tela ficava apagada
        lda.b ALLOW             ; varios quadros; no Deadly Towers os pendentes eram do quadro exibido: religar com eles mostrava a moldura errada)
        bne .skipct
.rlv:
        lda.b #260-200          ; (pv6c) religar so' dentro do vblank (senao continua apagada e o proximo IRQ religa)
        jsr VOk
        bcs .rlok
        jsr Late
        bra .skipct
.rlok:  stz.b BLANKED
        lda.b IMGON
        beq .skipct             ; a imagem ainda nao foi ligada nenhuma vez: quem decide e' o portao do primeiro quadro completo (abaixo)
        lda.b #$0F
        sta.w $2100             ; diario vazio: religa no inicio do vblank
.skipct:
        jsr MapRefresh          ; (pv6b) rede de seguranca do mapa: uma faixa por quadro em rodizio, so' com o vblank que SOBROU (depois do cache e dos tiles de CHR-RAM)
        lda.b BLANKED
        bne .stay
        lda.b IMGON
        bne .stay
        lda.b FLG
        and.b #$0C
        beq .tmo                ; o jogo ainda nao ligou BG nem sprites
        jsr PalFlat             ; o jogo ligou a renderizacao, mas a paleta do fundo ainda e' UMA cor so' (o que sobrou do power-on: cinza chapado que piscava)?
        bcc .go                 ; paleta com 2 cores ou mais: primeiro quadro completo
.tmo:
        lda.b IRQC
        cmp.b #60
        bcc .stay               ; ate' 1 s de espera (jogo que nunca liga a renderizacao ou que so' tem paleta chapada)
.go:
        lda.b #260-200          ; (pv6c) primeira imagem so' dentro do vblank (senao no proximo IRQ)
        jsr VOk
        bcc .stay
        lda.b #$0F
        sta.w $2100             ; primeira imagem: so' agora (nunca os quadros de partida do PPU, com a renderizacao desligada)
        lda.b #$01
        sta.b IMGON
.stay:
.vlate:                         ; (pv6c) IRQ atrasado vem direto para ca' (nada visivel escrito)
if !DIAGRIT == 1
        jsr DgEnd
endif

        ; ---- controle 1: espera o fim da leitura automatica ----
.padwait:
        lda.w $4212
        and.b #$01
        bne .padwait
        lda.w $4218
        sta.b JL
        lda.w $4219
        sta.b JH
        lda.w $421A
        sta.b JL2
        lda.w $421B
        sta.b JH2
        ; ---- combos (regra do Mk.III 2.18.1, snes/nes/nes_transport_device.a65: nes_dev_igr_check): comparacao EXATA da palavra {$4219,$4218}; dispara so' na
        ;      transicao solto -> combo (latch IGR, que nasce armado).  L+R+Select+X = menu, L+R+Start+Select = reinicia o jogo, L+R+Start+Up = liga/desliga o HUD ----
        stz.b CMB
        lda.b JL
        cmp.b #$70
        bne .cb1
        lda.b JH
        cmp.b #$20
        bne .cb1
        lda.b #$81
        sta.b CMB
        bra .cbdone
.cb1:
        lda.b JL
        cmp.b #$30
        bne .cbdone
        lda.b JH
        cmp.b #$30
        bne .cb2
        lda.b #$80
        sta.b CMB
        bra .cbdone
.cb2:
        cmp.b #$18
        bne .cbdone
        lda.b #$01
        sta.b CMB
.cbdone:
if !DIAGRIT == 1
        ; (diagnostico do titulo do SMB3) L+R = recopia o mapa inteiro; L+R+Select = esvazia e recarrega o cache de tiles.  L e R nao chegam ao NES.
        lda.b CMB
        bne .cbx
        lda.b JL
        cmp.b #$30
        bne .cbx
        lda.b JH
        bne .cbx1
        lda.b #$02
        sta.b CMB
        bra .cbx
.cbx1:  cmp.b #$20
        bne .cbx
        lda.b #$03
        sta.b CMB
.cbx:   lda.b CMB
        cmp.w LCMB
        beq .cby
        sta.w LCMB
        stz.b IGR               ; combo diferente do quadro anterior: rearma (L+R antes de L+R+Start+Cima continua ligando o HUD)
.cby:
endif
        lda.b CMB
        bne .cbhas
        stz.b IGR               ; nenhum combo: rearma
        bra .nocmb
.cbhas:
        lda.b IGR
        bne .nocmb              ; ja disparado neste hold
        lda.b #$01
        sta.b IGR
        lda.b CMB
if !DIAGRIT == 1
        cmp.b #$02
        bne .cbz1
        lda.b #$FF
        sta.b MVER              ; mapa inteiro no proximo quadro exibido
        stz.w VRFOK
        bra .nocmb
.cbz1:  cmp.b #$03
        bne .cbz2
        lda.b #$01
        sta.w RQRST             ; o laco principal faz (fora do meio de um StartBg/StartPf)
        bra .nocmb
.cbz2:  lda.b CMB
endif
        cmp.b #$01
        bne .cbmcu
        lda.b HUD
        eor.b #$01
        sta.b HUD
        bra .nocmb
.cbmcu:
        lda.b #$8F
        sta.w $2100
        stz.w $4200
        stz.w $420C
        lda.b CMB
        sta.w $2A00             ; $80 = SNES_CMD_RESET, $81 = SNES_CMD_RESET_TO_MENU (firmware, src/main.c)
.igrwait:
        bra .igrwait
.nocmb:
if !FDS == 1
        jsr FdsLado             ; (FDS) L sozinho = troca de lado (escreve so' o registrador 8 do core: nada visivel)
endif
        ; ---- mapeamento (igual ao Mk.III 2.18.1, nes_dev_map_pad1/2): A -> A, B -> B; Select, Start e direcoes diretos; L e R nao chegam ao NES; X e Y viram TURBO de A e de B (mais abaixo) ----
        stz.b NESP
        lda.b JL
        and.b #$80              ; SNES A -> NES A
        beq .p1a
        lda.b #$01
        sta.b NESP
.p1a:
        lda.b JH
        and.b #$80              ; SNES B -> NES B
        beq .p1b
        lda.b NESP
        ora.b #$02
        sta.b NESP
.p1b:
        lda.b JH
        and.b #$20              ; Select
        beq .p1c
        lda.b NESP
        ora.b #$04
        sta.b NESP
.p1c:
        lda.b JH
        and.b #$10              ; Start
        beq .p1d
        lda.b NESP
        ora.b #$08
        sta.b NESP
.p1d:
        lda.b JH
        and.b #$08              ; Up
        beq .p1e
        lda.b NESP
        ora.b #$10
        sta.b NESP
.p1e:
        lda.b JH
        and.b #$04              ; Down
        beq .p1f
        lda.b NESP
        ora.b #$20
        sta.b NESP
.p1f:
        lda.b JH
        and.b #$02              ; Left
        beq .p1g
        lda.b NESP
        ora.b #$40
        sta.b NESP
.p1g:
        lda.b JH
        and.b #$01              ; Right
        beq .p1h
        lda.b NESP
        ora.b #$80
        sta.b NESP
.p1h:
        stz.b NESP2
        lda.b JL2
        and.b #$80              ; SNES A -> NES A
        beq .p2a
        lda.b #$01
        sta.b NESP2
.p2a:
        lda.b JH2
        and.b #$80              ; SNES B -> NES B
        beq .p2b
        lda.b NESP2
        ora.b #$02
        sta.b NESP2
.p2b:
        lda.b JH2
        and.b #$20              ; Select
        beq .p2c
        lda.b NESP2
        ora.b #$04
        sta.b NESP2
.p2c:
        lda.b JH2
        and.b #$10              ; Start
        beq .p2d
        lda.b NESP2
        ora.b #$08
        sta.b NESP2
.p2d:
        lda.b JH2
        and.b #$08              ; Up
        beq .p2e
        lda.b NESP2
        ora.b #$10
        sta.b NESP2
.p2e:
        lda.b JH2
        and.b #$04              ; Down
        beq .p2f
        lda.b NESP2
        ora.b #$20
        sta.b NESP2
.p2f:
        lda.b JH2
        and.b #$02              ; Left
        beq .p2g
        lda.b NESP2
        ora.b #$40
        sta.b NESP2
.p2g:
        lda.b JH2
        and.b #$01              ; Right
        beq .p2h
        lda.b NESP2
        ora.b #$80
        sta.b NESP2
.p2h:
        ; ---- turbo: so' ACRESCENTA o botao na fase apertada, entao o botao normal (A ou B) tem prioridade; sem turbo neste quadro se houver combo (CMB) ou L+R juntos ----
        lda.b CMB
        bne .tbidle
        lda.b JL
        and.b #$30
        cmp.b #$30
        beq .tbidle             ; L+R: todos os combos comecam por eles
        lda.b JL
        ora.b JH
        ora.b JL2
        ora.b JH2
        and.b #$40              ; X ou Y segurado em algum controle?
        bne .tbrun
.tbidle:
        lda.b #TURBO_HALF+1     ; nada segurado (ou combo/L+R): rearma (o proximo hold comeca apertado)
        sta.b TRBC
        lda.b #$01
        sta.b TRBP
        bra .tbend
.tbrun:
        dec.b TRBC
        bne .tbapply
        lda.b #TURBO_HALF
        sta.b TRBC
        lda.b TRBP
        eor.b #$01
        sta.b TRBP
.tbapply:
        lda.b TRBP
        beq .tbend              ; fase solta
        lda.b JL                ; controle 1: X -> A do NES
        and.b #$40
        beq .tb1y
        lda.b NESP
        ora.b #$01
        sta.b NESP
.tb1y:
        lda.b JH                ; Y -> B do NES
        and.b #$40
        beq .tb2x
        lda.b NESP
        ora.b #$02
        sta.b NESP
.tb2x:
        lda.b JL2               ; controle 2
        and.b #$40
        beq .tb2y
        lda.b NESP2
        ora.b #$01
        sta.b NESP2
.tb2y:
        lda.b JH2
        and.b #$40
        beq .tbend
        lda.b NESP2
        ora.b #$02
        sta.b NESP2
.tbend:
        lda.b NESP
        sta.w WIN+0
        lda.b NESP2
        sta.w WIN+1
.exit:
        lda.w FBK               ; (pv5) religa a tela apagada pelo blank de seguranca (a carga em lote de tiles tem o seu proprio controle: BLANKED)
        beq .nfbx
        stz.w FBK
        lda.b BLANKED
        bne .nfbx
        lda.b #$0F
        sta.w $2100
.nfbx:
        %vmark(11)
        rep #$30
        phb
        ldx.w #$0470
        ldy.w #$03B0
        lda.w #$0017
        mvn $00,$00
        plb
        pla
        sta.b HP+2
        pla
        sta.b HP
        ply
        plx
        pla
        rti

Dummy:
        rti

if !FDS == 1
; ---------------------------------------------------------------- (FDS) troca de lado ----
; FdsLado: chamada no IRQ (vblank), A de 8 bits.  So' escreve o registrador 8 do core ($2028), que nao e' visivel (regra do player: nada visivel durante a imagem).
;   L SOZINHO: conta o aperto do L inteiro, do apertar ao soltar; se algum outro botao do controle 1 foi apertado nesse meio tempo (L+R+..., L+A...), o L nao vale.
;   Assim os combos do Mk.III (todos com L+R) e os do diagnostico (L+R, L+R+Select) nunca trocam o lado, mesmo apertando o L primeiro.
;   Ao soltar: registrador 8 = proximo lado com o disco FORA (bit 0 = 0); no IRQ seguinte, disco DENTRO (bit 0 = 1).  O core segura "sem disco" pelo tempo
;   minimo (2^21 ciclos = 1,17 s, fds_drive.v) antes de inserir: com 1 lado, o mesmo lado e' ejetado e inserido de novo.
;   COMECAR SEM DISCO: L segurado no primeiro IRQ (segurar o L ao escolher o jogo, ate' a imagem aparecer) -> o disco sai ja' no 1o quadro e fica fora
;   (a BIOS mostra a tela de pedir o disco); esse aperto do L nao conta; o proximo L sozinho insere o lado A (FDR8 fica no ultimo lado, o "proximo" e' o A).
;   $4218 (JOY1L): bit 7 A, 6 X, 5 L, 4 R, 3-0 assinatura (0).  $4219 (JOY1H): B, Y, Select, Start, Cima, Baixo, Esquerda, Direita.  FONTE: SNESdev "Joypad".
FdsLado:
        lda.w FDINI
        beq .fl00
        stz.w FDINI
        lda.b JL
        and.b #$20              ; L segurado no 1o IRQ?
        beq .fl00
        lda.w FDNL
        dec a                   ; ultimo lado: o proximo L insere o lado A
        asl a
        and.b #$06              ; bits 2:1 = lado; bit 0 = 0 (disco fora)
        sta.w FDR8
        sta.w WIN+8
        lda.b #$03              ; este aperto do L nao conta
        sta.w FDLH
        rts
.fl00:
        lda.w FDPEND
        beq .fl0
        stz.w FDPEND            ; 2o passo: disco dentro (o lado novo entra depois do tempo minimo fora)
        lda.w FDR8
        ora.b #$01
        sta.w FDR8
        sta.w WIN+8
.fl0:
        lda.b JL
        and.b #$20              ; L
        beq .flsolto
        lda.b JL
        and.b #$D0              ; A, X, R
        ora.b JH                ; B, Y, Select, Start, direcoes
        beq .flso
        lda.b #$02              ; outro botao junto: este aperto do L nao vale
        tsb.w FDLH
.flso:  lda.b #$01
        tsb.w FDLH
        rts
.flsolto:
        lda.w FDLH
        stz.w FDLH
        cmp.b #$01              ; segurado e solto sem nenhum outro botao
        bne .flfim
        lda.w FDR8
        lsr a
        and.b #$03              ; lado atual
        inc a
        cmp.w FDNL
        bcc .flok
        lda.b #$00              ; depois do ultimo, o primeiro
.flok:  asl a                   ; bits 2:1 = lado; bit 0 = 0 (disco fora); bit 3 = 0
        sta.w FDR8
        sta.w WIN+8
        lda.b #$01
        sta.w FDPEND
.flfim: rts
endif

; ---------------------------------------------------------------- CHR-RAM ----
; CopyTiles: X = maximo de tiles.  Tira entradas do diario (reg 10 = quantidade, bit 7 = estouro; 11 = indice[7:0]; 12 = indice[8], a leitura retira) e copia cada tile
; da area estatica (bank $73) para a VRAM: BG 16 B de $A000+16*t para a palavra 8*t (+$800 na tabela 1, t >= 256) e OBJ 32 B de $C000+32*t para a palavra $4000+16*t.
; Entrada/saida com A de 8 bits e indices de 16 bits.  Estouro -> RESYNC.
CopyTiles:
        lda.w WIN+10
        bpl .noov0
        brl .ovf                ; estouro (troca de banco reconvertida / diario cheio): vale MESMO sem tempo de vblank (antes so' era visto se sobrasse tempo)
.noov0:
.next:
        lda.b BLANKED
        bne .noguard            ; tela apagada: pode copiar a qualquer hora
        lda.w $2137             ; trava os contadores H/V
        lda.w $213D
        sta.b TMPV              ; V (baixo)
        lda.w $213D
        and.b #$01
        beq .vok1
        brl .done               ; V >= 256: o vblank esta acabando
.vok1:
        lda.b TMPV
        cmp.b #$E1              ; (pv5) V < 225: o IRQ ja' passou para a imagem seguinte -> nada
        bcs .vok3
        brl .done
.vok3:  cmp.b #VLIM
        bcc .vok2
        brl .done               ; sem tempo para mais um tile (a VRAM so' aceita escrita no vblank)
.vok2:  lda.b #VLIM             ; (pv6b) tamanho maximo da sequencia pelo tempo que sobra: 2 tiles por linha (48 B por tile ~0,3 linha + configuracao)
        sec
        sbc.b TMPV
        asl
        cmp.b #16
        bcc .rm
        lda.b #16
.rm:    sta.w RMAX
        bra .rmok
.noguard:
        lda.b #16
        sta.w RMAX
.rmok:
        ; (pv6b) SEQUENCIA: tiles consecutivos do diario (o Battletoads reescreve 1..16 em todo quadro da fase) viram UM DMA de fundo e UM de sprites.
        ; Antes era 1 tile por vez (2 DMAs com toda a configuracao): ~1,7 linha por tile, ~7 por vblank < 16 por quadro -> atraso -> carga em lote
        ; apagava 2 quadros a cada 8.  O 1o tile que quebra a sequencia fica guardado (PJV/PJT) e abre a proxima.
        jsr GetT
        bcs .t0
        brl .done
.t0:    rep #$20
        lda.b JT
        sta.w RT0
        sep #$20
        lda.b #$01
        sta.w RN
.ext:   lda.w RN
        cmp.w RMAX
        bcs .emit
        rep #$20                ; cota restante (X) > RN?
        txa
        cmp.w RN16
        sep #$20
        beq .emit
        bcc .emit
        jsr GetT
        bcc .emit
        rep #$20
        lda.w RT0
        clc
        adc.w RN16
        cmp.b JT
        bne .brk
        eor.w RT0
        and.w #$0100            ; nao atravessa a fronteira das tabelas (t = 256)
        bne .brk
        sep #$20
        inc.w RN
        bra .ext
.brk:   lda.b JT
        sta.w PJT
        sep #$20
        lda.b #$01
        sta.w PJV
.emit:  lda.b #$80              ; (pv6c) preparacao do canal 0 so' aqui, ja' dentro do vblank (antes ia no inicio, mesmo sem nada a copiar)
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b #$73
        sta.w $4304
        rep #$20
        lda.w RT0
        asl
        asl
        asl
        sta.b T8                ; T8 = 8*t0 (palavras)
        and.w #$0800
        clc
        adc.b T8
        sta.w $2116
        lda.b T8
        asl
        clc
        adc.w #$A000
        sta.w $4302
        lda.w RN16
        asl
        asl
        asl
        asl
        sta.w $4305             ; 16 B por tile
        sep #$20
        lda.b #$01
        sta.w $420B
        rep #$20
        lda.b T8
        asl
        sta.b T8                ; T8 = 16*t0 (palavras)
        and.w #$1000            ; t >= 256: tabela 1 em $6000 (= $5000 + 16*t)
        clc
        adc.b T8
        clc
        adc.w #$4000
        sta.w $2116
        lda.b T8
        asl
        clc
        adc.w #$C000
        sta.w $4302
        lda.w RN16
        asl
        asl
        asl
        asl
        asl
        sta.w $4305             ; 32 B por tile
        sep #$20
        lda.b #$01
        sta.w $420B
        lda.b TILC
        clc
        adc.w RN
        sta.b TILC
        rep #$20
        txa
        sec
        sbc.w RN16
        tax
        sep #$20
        beq .done
        bmi .done
        brl .next
.done:
        rts
.ovf:
        stz.w PJV
        lda.b #$01
        sta.b RESYNC
        rts
; GetT (pv6b): carry = 1 e JT = proximo tile (o guardado primeiro, senao o diario, respeitando ALLOW fora da tela apagada); carry = 0 se nada.
; Estouro do diario: RESYNC = 1, descarta o guardado, carry = 0.
GetT:   lda.w PJV
        beq .j
        stz.w PJV
        rep #$20
        lda.w PJT
        sta.b JT
        sep #$20
        sec
        rts
.j:     lda.w WIN+10
        bmi .ov
        beq .no
        lda.b BLANKED
        bne .any
        lda.b ALLOW
        beq .no
        dec.b ALLOW
.any:   lda.w WIN+11
        sta.b JT
        lda.w WIN+12
        sta.b JT+1
        sec
        rts
.ov:    lda.b #$01
        sta.b RESYNC
.no:    clc
        rts
PJV     = $0EF2             ; (pv6b) 1 = ha' um tile guardado (quebrou a sequencia anterior)
PJT     = $0EF3             ; (2 bytes) tile guardado
RMAX    = $0EF7             ; (pv6b) tamanho maximo da sequencia neste passo (pelo tempo que sobra)
RN      = $0EF5             ; tiles da sequencia (RN16 = RN com o byte alto $0EF6 sempre 0)
RN16    = $0EF5
RT0     = $0EFB             ; (2 bytes) 1o tile da sequencia

; CopyAll: a CHR convertida inteira (BG tabela 0 e 1, OBJ) da area estatica para a VRAM (como no boot).  Com a tela apagada.  A de 8 bits, indices de 16 bits.
CopyAll:
        lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b #$73
        sta.w $4304
        ldx.w #$0000
        stx.w $2116
        ldx.w #$A000
        stx.w $4302
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$1000
        stx.w $2116
        ldx.w #$B000
        stx.w $4302
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$4000
        stx.w $2116
        ldx.w #$C000
        stx.w $4302
        ldx.w #$2000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$6000
        stx.w $2116
        ldx.w #$E000
        stx.w $4302
        ldx.w #$2000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        rts

; Bulk (laco principal, tela apagada): esvazia o diario; quem religa a imagem e' o IRQ (so' no vblank).
Bulk:
        sei
        lda.w WIN+10
        and.b #$7F
        cmp.b #$7F
        bne .nosat
        lda.b #$01
        sta.b RESYNC            ; diario saturado (>= 127 tiles visiveis, ex.: Castlevania ~800 por quadro na carga de cena): copiar a CHR inteira (24 KB, ~0,5 quadro) e' mais rapido
.nosat:                         ; que tile a tile (~170 por quadro: a tela ficava preta ~23 quadros a mais que o NES)
        lda.b RESYNC
        beq .jn
        stz.b RESYNC
        sta.w WIN+10            ; descarta o diario visivel (escrita = CLR)
        stz.w PJV               ; (pv6b) o tile guardado tambem (a copia inteira cobre)
        jsr CopyAll
.jn:
        ldx.w #16
        jsr CopyTiles
        cli
.more:
        rts

; ---------------------------------------------------------------- HUD de diagnostico ----
; Monta 3 linhas de texto (32 bytes cada, ASCII-32) em WRAM $7E:HBUF; o IRQ as copia para o mapa do BG3.  Valores lidos da janela do core (ver nes_top.v):
;   linha 1: PC = ultimo opcode buscado pela CPU do NES | FR = quadros do PPU | NM = NMIs atendidos | S0 = {acertou no quadro anterior, neste, contagem[5:0]}
;   linha 2: P1 = ultimos 8 bits lidos de $4016 | N = leituras de $4016 | 2002 = ultimo valor lido de $2002 | PUB = quadros publicados pelo core | RS = pulsos de reset do core (1 = so' a partida; mais que isso = o core foi reiniciado)
;   linha 3: CT = $2000 | MK = $2001 | ST = parada da memoria (x256 clk, byte alto) | IRQ = IRQs do player (se parar, o defeito e' do lado do SNES) | RD = reg 14 (03 = core pronto e CHR convertido; 00/01 = core em reset)
PutNib:
        clc
        adc.b #$10              ; '0' - 32
        cmp.b #$1A
        bcc .dig
        adc.b #$06              ; 'A'..'F' (o carry ja soma 1)
.dig:
        sta.l $7E0000+HBUF,x
        inx
        rts
PutH:
        pha
        lsr
        lsr
        lsr
        lsr
        jsr PutNib
        pla
        and.b #$0F
        jsr PutNib
        rts
PutS:
.l:
        lda.w $0000,y
        beq .e
        sec
        sbc.b #$20
        and.b #$3F
        sta.l $7E0000+HBUF,x
        inx
        iny
        bra .l
.e:
        rts
; (pv6b) Newer: A = buffer candidato (preservado) -> carry = 1 se pode ser exibido: e' o proprio exibido, nenhum exibido ainda, ou o contador dele e' MAIS NOVO
; (1..127 quadros) que o do exibido.  CntOf: A = buffer -> A = contador do cabecalho (palavra 1).  Usam HP (o IRQ o salva).
Newer:  pha
        cmp.b DISP
        beq .y
        lda.w DCNTV
        beq .y
        lda $01,s
        jsr CntOf
        sec
        sbc.w DCNT
        beq .n
        cmp.b #$80
        bcs .n
.y:     pla
        sec
        rts
.n:     pla
        clc
        rts
CntOf:  phx
        jsr BankOf
        sta.b HP+2
        ldx.w #$8002
        stx.b HP
        lda.b [HP]
        plx
        rts
; (pv6c) VOk: A = limite - 200 (limite = 1a linha em que JA' NAO pode escrever, 226..262).  carry = 1 se a linha atual esta' no vblank (225..261) e antes do
; limite.  REGRA: o IRQ so' escreve algo visivel (VRAM, CGRAM, OAM, $21xx, $43xx do HDMA, $420C) com VOk; o que nao couber fica para o proximo vblank,
; mantendo o do quadro anterior.  Preserva X e Y; usa VOKL/VOKV.
VOk:    sta.w VOKL
        lda.w $213F             ; zera o seletor de byte de $213C/$213D
        lda.w $2137
        lda.w $213D
        sta.w VOKV
        lda.w $213D
        and.b #$01
        bne .hi
        lda.w VOKV              ; V 0..255
        cmp.b #225
        bcc .no                 ; imagem
        sec
        sbc.b #200
        cmp.w VOKL
        bcs .no
        sec
        rts
.hi:    lda.w VOKV              ; V 256..261
        clc
        adc.b #56
        cmp.w VOKL
        bcs .no
        sec
        rts
.no:    clc
        rts
; (pv6c) Late: marca o quadro como ADIADO (diagnostico).  Preserva A/X/Y.
Late:   pha
        lda.b #$01
        sta.w LATEF
        pla
        rts
PENDBLK = $0FD4             ; (pv6c) 1 = apagar (carga em lote) adiado para o inicio do proximo IRQ
ALLV    = $0FD3             ; (pv6c) 1 = ALLOW foi calculado neste IRQ (o bloco de registros rodou)
VOKL    = $0FCA
VOKV    = $0FCB
LATEF   = $0FCC             ; (pv6c) 1 = este IRQ adiou alguma escrita visivel
DG_IEND = $0FCE             ; (pv6c, 2) linha mais tarde do fim do IRQ desde a abertura da janela (>= 262: 262 + linha do quadro seguinte)
DG_LATE = $0FD0             ; (pv6c, 2) quadros com escrita adiada
DG_JMAX = $0FD2             ; (pv6c) maximo de tiles pendentes no diario
; (pv6c, DIAGRIT) DgEnd: no fim do trecho de video do IRQ -- linha mais tarde (DG_IEND), quadros adiados (DG_LATE), maximo do diario (DG_JMAX)
DgEnd:  lda.w $213F
        lda.w $2137
        lda.w $213D
        sta.w VOKV
        lda.w $213D
        and.b #$01
        xba
        lda.w VOKV
        rep #$20
        cmp.w #225
        bcs .e1
        clc
        adc.w #262              ; ja' na imagem seguinte
.e1:    cmp.w DG_IEND
        bcc .e2
        sta.w DG_IEND
.e2:    sep #$20
        lda.w LATEF
        beq .e3
        rep #$20
        inc.w DG_LATE
        sep #$20
.e3:    lda.w WIN+10
        and.b #$7F
        cmp.w DG_JMAX
        bcc .e4
        sta.w DG_JMAX
.e4:    rts
; ---- (pv5) MAPA POR MARCAS -----------------------------------------------------------------------------------------------------------------------
; O core (pv5) grava no cabecalho de cada quadro, palavras 12-14: tela 0 {faixas de colunas $8018, faixas de linhas $8019}, tela 1 {$801A, $801B},
; $801C bit 0 = copiar o mapa inteiro, $801D bit 7 = marcas validas (core antigo: 0 -> o player copia o mapa inteiro quando a versao muda, como antes).
; Faixa de linhas k = linhas de tiles 4k..4k+3 de uma tela = 256 B contiguos (no buffer e na VRAM): um DMA cada (~1,6 linha do vblank).  O mapa da VRAM e'
; o do quadro VRF; um quadro mais novo h junta as marcas de VRF+1..h (os intermediarios ainda estao nos outros buffers: o contador do cabecalho e' a
; ULTIMA palavra que o core escreve); se algum ja' foi sobrescrito, mapa inteiro.
DCNT    = $0EF9             ; (pv6b) contador do quadro exibido
DCNTV   = $0EFA             ; (pv6b) 1 = DCNT valido
RFB     = $0EF8             ; (pv6b) proxima faixa do rodizio do mapa (0..15 = tela*8 + faixa)
FBK     = $0EF0         ; (pv5) 1 = o IRQ apagou a tela por seguranca (religa no fim)
VRF     = $0ECE         ; quadro (contador do cabecalho) cujo mapa esta' na VRAM
VRFOK   = $0ECF         ; 0 = VRF desconhecido (copia inteira)
MKR0    = $0EE8         ; faixas de linhas a copiar, tela 0
MKR1    = $0EE9         ; tela 1
MKF     = $0EEA         ; 1 = algum quadro pediu o mapa inteiro
MPLAN   = $0EEB
MKH     = $0EEC         ; contador do quadro a exibir
MKT     = $0EED         ; quadro intermediario procurado
MKN     = $0EEE         ; faixas a copiar
MKB     = $0EEF         ; buffer (banco) em exame
MapPlan:
        lda.b KK
        sta.b HP+2
        ldx.w #$801D
        stx.b HP
        lda.b [HP]
        bmi .mk
        ldx.w #$8010            ; core sem marcas: como antes (versao diferente -> mapa inteiro)
        stx.b HP
        lda.b [HP]
        cmp.b MVER
        beq .none
        bra .full
.mk:    ldx.w #$8002
        stx.b HP
        lda.b [HP]
        sta.w MKH
        lda.w VRFOK
        beq .full
        lda.w MKH
        cmp.w VRF
        beq .none
        sec
        sbc.w VRF
        cmp.b #$05              ; mais de 4 quadros: os intermediarios ja' podem ter saido dos 4 buffers
        bcs .full
        stz.w MKR0
        stz.w MKR1
        stz.w MKF
        lda.b KK
        jsr MkOr
        lda.w MKH
        dec
        sta.w MKT
.lp:    lda.w MKT
        cmp.w VRF
        beq .dn
        jsr MkFind
        bcc .full
        jsr MkOr
        dec.w MKT
        bra .lp
.dn:    lda.w MKF
        bne .full
        lda.w MKR0
        jsr Pop8
        sta.w MKN
        lda.w MKR1
        jsr Pop8
        clc
        adc.w MKN
        sta.w MKN
        bne .som
        lda.w MKH               ; marcas validas e nada mudou: o mapa da VRAM ja' e' o deste quadro
        sta.w VRF
        bra .none
.som:   cmp.b #10               ; 10+ faixas (~19+ linhas): nao cabe depois da OAM e das paletas (comeca ~241) -> mapa inteiro agora (mais curto)
        bcs .full
        lda.b #$01
        rts
.none:  lda.b #$00
        rts
.full:  lda.b #$02
        rts
; MkOr: A = banco do buffer -> junta as faixas de linhas e o bit 'inteiro' do cabecalho dele
MkOr:   sta.b HP+2
        ldx.w #$8019
        stx.b HP
        lda.b [HP]
        ora.w MKR0
        sta.w MKR0
        ldx.w #$801B
        stx.b HP
        lda.b [HP]
        ora.w MKR1
        sta.w MKR1
        ldx.w #$801C
        stx.b HP
        lda.b [HP]
        and.b #$01
        ora.w MKF
        sta.w MKF
        lda.b KK
        sta.b HP+2
        rts
; MkFind: carry = 1 e A = banco do buffer com o quadro MKT (marcas validas); carry = 0 se nenhum
MkFind: ldx.w #$0000
.f:     lda.l BankTab,x
        sta.b HP+2
        sta.w MKB
        phx
        ldx.w #$8002
        stx.b HP
        lda.b [HP]
        cmp.w MKT
        bne .n
        ldx.w #$801D
        stx.b HP
        lda.b [HP]
        bpl .n
        plx
        lda.w MKB
        sec
        rts
.n:     plx
        inx
        cpx.w #$0004
        bne .f
        lda.b KK
        sta.b HP+2
        clc
        rts
Pop8:   phx
        ldx.w #$0000
.p:     lsr
        bcc .z
        inx
.z:     cmp.b #$00
        bne .p
        txa
        plx
        rts
; MapRefresh (pv6b, IRQ, depois das cargas do cache): REDE DE SEGURANCA.  Copia UMA faixa de linhas do mapa (256 B, ~1,6 linha) do buffer exibido, em rodizio
; (16 faixas = mapa inteiro a cada 16 quadros), so' quando o mapa da VRAM e' exatamente o desse buffer (VRFOK e VRF = contador dele) e ainda ha' vblank.
; Qualquer faixa que tenha ficado velha (marca perdida, etc.) se corrige em ate' 16 quadros.  Console: titulo do SMB3 com Start cedo (L+R corrigia).
MapRefresh:
        lda.w VRFOK
        beq .r
        lda.b KK
        sta.b HP+2
        ldx.w #$801D
        stx.b HP
        lda.b [HP]
        bpl .r                  ; core sem marcas: nada
        ldx.w #$8002
        stx.b HP
        lda.b [HP]
        cmp.w VRF
        bne .r                  ; o mapa da VRAM nao e' o deste buffer
        lda.w $2137             ; trava de linha: so' comeca se termina dentro do vblank
        lda.w $213D
        xba
        lda.w $213D
        and.b #$01
        xba
        rep #$20
        cmp.w #258
        bcs .r16
        cmp.w #225
        bcc .r16
        lda.w RFB
        and.w #$000F
        tax
        xba                     ; X * $100 = deslocamento no buffer
        clc
        adc.w #$A000
        sta.w $4302
        txa
        asl
        asl
        asl
        asl
        asl
        asl
        asl                     ; X * $80 palavras
        clc
        adc.w #$0800
        sta.w $2116
        lda.w #$0100
        sta.w $4305
        sep #$20
        lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b KK
        sta.w $4304
        lda.b #$01
        sta.w $420B
        inc.w RFB
        rts
.r16:   sep #$20
.r:     rts
; MapPart: copia as faixas marcadas (KK:$A000 + tela*$800 + k*$100 -> VRAM $0800 + tela*$400 + k*$80), cada uma so' se ainda couber no vblank
; (linha < 259 antes do DMA); se nao couber, o mapa da VRAM fica desconhecido e o proximo quadro copia inteiro.
MapPart:
        %vmark(1)
        lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b KK
        sta.w $4304
        ldx.w #$0000            ; X = tela*8 + faixa
        lda.w MKR0
        sta.w MKB               ; mascara da tela em curso (desloca 1 bit por faixa: uma varredura so')
.b:     lsr.w MKB
        bcc .nx
        lda.w $2137             ; trava de linha: so' comeca se termina dentro do vblank
        lda.w $213D
        xba
        lda.w $213D
        and.b #$01
        xba
        rep #$20
        cmp.w #258              ; (pv5) faixa (~1,6 linha + codigo) tem de terminar ate' a 261
        bcs .ab
        cmp.w #225
        bcc .ab
        txa
        xba                     ; X * $100 = deslocamento no buffer (tela*$800 + faixa*$100)
        clc
        adc.w #$A000
        sta.w $4302
        txa
        asl
        asl
        asl
        asl
        asl
        asl
        asl                     ; X * $80 palavras (tela*$400 + faixa*$80)
        clc
        adc.w #$0800
        sta.w $2116
        lda.w #$0100
        sta.w $4305
        sep #$20
        lda.b #$01
        sta.w $420B
.nx:    inx
        cpx.w #$0008
        bne .n8
        lda.w MKR1              ; tela 1
        sta.w MKB
.n8:    cpx.w #$0010
        bne .b
        lda.w MKH
        sta.w VRF
        lda.b #$01
        sta.w VRFOK
        %vmark(2)
        rts
.ab:    sep #$20
        stz.w VRFOK             ; nao coube: copia inteira no proximo quadro
        %vmark(2)
        rts

BuildHud:
        rep #$10
        sep #$20
if !DIAGRIT == 1
        jmp DiagHud
endif
        ldx.w #$0000
        ldy.w #SPC
        jsr PutS
        lda.w WIN+5
        jsr PutH
        lda.w WIN+4
        jsr PutH
        ldy.w #SFR
        jsr PutS
        lda.w WIN+13
        jsr PutH
        ldy.w #SNM
        jsr PutS
        lda.w WIN+6
        jsr PutH
        ldy.w #SS0
        jsr PutS
        lda.w WIN+9
        jsr PutH
        ldx.w #$0020
        ldy.w #SP1
        jsr PutS
        lda.w WIN+10
        jsr PutH
        ldy.w #SN
        jsr PutS
        lda.b TILC
        jsr PutH
        ldy.w #S2002
        jsr PutS
        lda.b BLANKED
        jsr PutH
        ldy.w #SPUB
        jsr PutS
        lda.w WIN+1
        jsr PutH
        ldy.w #SRS
        jsr PutS
        lda.w WIN+8
        jsr PutH
        ldx.w #$0040
        ldy.w #SCT
        jsr PutS
        lda.w WIN+2
        jsr PutH
        ldy.w #SMK
        jsr PutS
        lda.w WIN+3
        jsr PutH
        ldy.w #SST
        jsr PutS
        lda.w WIN+15
        jsr PutH
        ldy.w #SIRQ
        jsr PutS
        lda.b IRQC
        jsr PutH
        ldy.w #SRD
        jsr PutS
        lda.w WIN+14
        jsr PutH
        rts
; ---- DIAGRIT: contadores do ritmo (IRQ) e texto (laco principal) ----
if !DIAGRIT == 1
DiagZero:                       ; zera a janela (partida e ao fechar a tela); DG_SKP = 1
        php
        rep #$20
        stz.w DG_HLD
        stz.w DG_CAC
        stz.w DG_PUL
        stz.w DG_VOL
        stz.w DG_Q
        stz.w DG_IEND           ; (pv6c)
        stz.w DG_LATE
        sep #$20
        stz.w DG_JMAX
        stz.w DG_INI
        stz.w DG_MAX
        lda.b #$01
        sta.w DG_SKP
        plp
        rts
DiagIrq:                        ; A/X livres (o IRQ salvou); HP salvo pelo IRQ
        php
        sep #$20
        rep #$10
        lda.w DG_SKP
        beq .cnt
        lda.b C_PREPOK          ; recarga depois da tela: espera o 1o quadro exibido COM o cache confirmado (logo apos o CacheReset o player exibe
        beq .skp                ; um quadro sem verificacao: CMODE zerado); cores sem cache: C_PREPOK = 1 ja' no 1o preparo
        lda.b HOLD
        bne .skp
        stz.w DG_SKP
.skp:   stz.w DG_INI            ; o proximo quadro e' a referencia (sem passo)
        plp
        rts
.cnt:
        ldx.w #$8002            ; cabecalho do buffer exibido, palavra 1: contador de quadros publicados (o mesmo dfr do replay)
        stx.b HP
        lda.b KK
        sta.b HP+2
        lda.b [HP]
        pha
        lda.w DG_INI
        beq .first
        pla
        pha
        sec
        sbc.w DG_LST            ; passo
        beq .seg
        cmp.b #$01
        beq .fim
        bmi .vol
        dec                     ; pulados = passo - 1
        rep #$20
        and.w #$00FF
        clc
        adc.w DG_PUL
        sta.w DG_PUL
        sep #$20
        bra .fim
.seg:   pla
        pha
        cmp.w WIN+1             ; havia quadro mais novo publicado?
        beq .segc
        rep #$20
        inc.w DG_CAC            ; sim: o cache nao estava pronto
        sep #$20
        bra .fim
.segc:  rep #$20
        inc.w DG_HLD            ; nao: o core nao publicou quadro novo
        sep #$20
        bra .fim
.vol:   rep #$20
        inc.w DG_VOL
        sep #$20
        bra .fim
.first: lda.b #$01
        sta.w DG_INI
.fim:   pla
        sta.w DG_LST
        lda.w WIN+1             ; publicados (o mais novo)
        sec
        sbc.w DG_LST
        sta.w DG_ATR
        cmp.w DG_MAX
        bcc .nm
        cmp.b #$80              ; ignora valores negativos (contador do exibido a frente: nao deveria acontecer)
        bcs .nm
        sta.w DG_MAX
.nm:    rep #$20
        inc.w DG_Q
        plp
        rts
DiagScreen:                     ; no vblank (IRQ): BG3 com a fonte e o texto, so' ele ligado
        sep #$20
        rep #$10
        stz.w $420C             ; sem HDMA
        lda.b #$04
        sta.w $212C             ; so' o BG3
        stz.w $212D
        stz.w $212E
        stz.w $212F
        lda.b #$1C
        sta.w $2109             ; mapa do BG3 em $1C00
        lda.b #$01
        sta.w $210C             ; CHR do BG3 em $1000 (fonte nos tiles 256+)
        stz.w $2111
        stz.w $2111
        stz.w $2112
        stz.w $2112
        lda.w DG_SCR            ; (pv6c) fonte e mapa ja' na VRAM: so' o texto
        beq .ld
        brl .txt
.ld:
        lda.b #$80
        sta.w $2115
        ldx.w #$1800
        stx.w $2116             ; fonte -> VRAM $1800
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        ldx.w #FontTiles
        stx.w $4302
        stz.w $4304
        ldx.w #$0400
        stx.w $4305
        lda.b #$01
        sta.w $420B
        ldx.w #$1C00            ; mapa: byte alto = 1 em todas as palavras (tiles 256+), byte baixo = 0 (espaco)
        stx.w $2116
        lda.b #$08              ; endereco fixo, 1 registrador
        sta.w $4300
        lda.b #$19
        sta.w $4301
        ldx.w #DgOne
        stx.w $4302
        stz.w $4304
        ldx.w #$0400
        stx.w $4305
        lda.b #$01
        sta.w $420B
        stz.w $2115             ; incrementa depois do byte baixo
        ldx.w #$1C00
        stx.w $2116
        lda.b #$18
        sta.w $4301
        ldx.w #DgZero
        stx.w $4302
        ldx.w #$0400
        stx.w $4305
        lda.b #$01
        sta.w $420B
.txt:
        stz.w $2115             ; (pv6c) incrementa depois do byte baixo (texto: so' o byte baixo de cada palavra)
        lda.b #$18
        sta.w $4301
        ldx.w #$1D80            ; texto (9 linhas de 32) nas linhas 12..20
        stx.w $2116
        stz.w $4300
        ldx.w #HBUF
        stx.w $4302
        lda.b #$7E
        sta.w $4304
        ldx.w #$0120
        stx.w $4305
        lda.b #$01
        sta.w $420B
        lda.b #$40
        sta.w $2121             ; paleta 0 do BG3: 0 transparente, 1 branco
        stz.w $2122
        stz.w $2122
        lda.b #$FF
        sta.w $2122
        lda.b #$7F
        sta.w $2122
        stz.w $2121
        stz.w $2122             ; fundo preto
        stz.w $2122
        lda.b #$0F
        sta.w $2100
        lda.b #$01
        sta.w DG_SCR
        rts
DgOne:  db $01
DgZero: db $00
DiagHud:
        ldx.w #$0000
        ldy.w #DSEG
        jsr PutS
        lda.w DG_HLD+1
        jsr PutH
        lda.w DG_HLD
        jsr PutH
        ldy.w #DCAC
        jsr PutS
        lda.w DG_CAC+1
        jsr PutH
        lda.w DG_CAC
        jsr PutH
        ldy.w #DPUL
        jsr PutS
        lda.w DG_PUL+1
        jsr PutH
        lda.w DG_PUL
        jsr PutH
        ldx.w #$0020
        ldy.w #DATR
        jsr PutS
        lda.w DG_ATR
        jsr PutH
        ldy.w #DMAX
        jsr PutS
        lda.w DG_MAX
        jsr PutH
        ldy.w #DPRE
        jsr PutS
        lda.w $03D6             ; linha V (byte baixo) no inicio e no fim do ultimo preparo do cache
        jsr PutH
        lda.w $03D7
        jsr PutH
        ldx.w #$0060            ; linha 4: pre-carga (iniciadas, acertos, faltas de composto novo; byte baixo)
        ldy.w #DPF
        jsr PutS
        lda.w DG_PFL
        jsr PutH
        ldy.w #DPFH
        jsr PutS
        lda.w DG_PFH
        jsr PutH
        ldy.w #DPFM
        jsr PutS
        lda.w DG_PFM
        jsr PutH
        ldx.w #$0040
        ldy.w #DTM
        jsr PutS
        lda.b TM
        jsr PutH
        ldy.w #DHLD
        jsr PutS
        lda.b HOLDN
        jsr PutH
        ldy.w #DQ
        jsr PutS
        lda.w DG_Q+1
        jsr PutH
        lda.w DG_Q
        jsr PutH
        ldy.w #DVOL
        jsr PutS
        lda.w DG_VOL+1
        jsr PutH
        lda.w DG_VOL
        jsr PutH
        ; linhas 5-6: as 4 posicoes do fundo no cache: P{n} {4 bancos da etiqueta} {1 = valida}; linhas 7-8: trechos do conjunto confirmado:
        ; {linha NES}:{4 bancos do fundo informados pelo core}>{posicao usada}
        ldx.w #$0080
        stz.w DGT
.dp:    lda.b #'P'-$20
        jsr PutC
        lda.w DGT
        jsr PutNib
        lda.b #$00
        jsr PutC
        rep #$20
        lda.w DGT
        and.w #$0003
        asl
        asl
        tay
        sep #$20
        lda.w CBT,y
        jsr PutH
        lda.w CBT+1,y
        jsr PutH
        lda.w CBT+2,y
        jsr PutH
        lda.w CBT+3,y
        jsr PutH
        lda.b #$00
        jsr PutC
        rep #$20
        lda.w DGT
        and.w #$0003
        tay
        sep #$20
        lda.w CBV,y
        and.b #$0F
        jsr PutNib
        lda.b #$00
        jsr PutC
        jsr PutC
        inc.w DGT
        lda.w DGT
        cmp.b #$02
        bne .dp2
        ldx.w #$00A0
.dp2:   cmp.b #$04
        bne .dp
        ldx.w #$00C0
        stz.w DGT
.ds:    lda.w DGT
        cmp.w C_SEGN
        bcs .dse
        rep #$20
        lda.w DGT
        and.w #$00FF
        tay
        sep #$20
        lda.w C_SEGL,y
        jsr PutH
        lda.b #':'-$20
        jsr PutC
        lda.w C_SEGF,y
        and.b #$01
        asl
        asl
        sta.w DGT2
        stz.w DGT2+1
        rep #$20
        lda.w DGT
        and.w #$00FF
        asl
        asl
        asl
        clc
        adc.w DGT2
        tay
        sep #$20
        lda.w C_SEGB,y
        jsr PutH
        lda.w C_SEGB+1,y
        jsr PutH
        lda.w C_SEGB+2,y
        jsr PutH
        lda.w C_SEGB+3,y
        jsr PutH
        lda.b #'>'-$20
        jsr PutC
        rep #$20
        lda.w DGT
        and.w #$00FF
        tay
        sep #$20
        lda.w C_SEGBG,y
        and.b #$0F
        jsr PutNib
        lda.b #$00
        jsr PutC
        inc.w DGT
        lda.w DGT
        cmp.b #$02
        bne .ds2
        ldx.w #$00E0
.ds2:   cmp.b #$04
        beq .dse
        brl .ds
.dse:   ldx.w #$0100            ; (pv6c) linha 9: FIM = linha mais tarde do fim do IRQ (>= 0106 = 262 + linha da imagem seguinte), ADI = quadros
        ldy.w #DFIM             ; com escrita adiada, JM = maximo de tiles pendentes no diario (desde a abertura da janela)
        jsr PutS
        lda.w DG_IEND+1
        jsr PutH
        lda.w DG_IEND
        jsr PutH
        ldy.w #DADI
        jsr PutS
        lda.w DG_LATE+1
        jsr PutH
        lda.w DG_LATE
        jsr PutH
        ldy.w #DJM
        jsr PutS
        lda.w DG_JMAX
        jsr PutH
        rts
DFIM:   db "FIM ",0
DADI:   db " ADI ",0
DJM:    db " JM ",0
PutC:   sta.l $7E0000+HBUF,x
        inx
        rts
DCAC:   db " CAC ",0
DPF:    db "PF ",0
DPFH:   db " ACE ",0
DPFM:   db " FAL ",0
DSEG:   db "SEG ",0
DPUL:   db " PUL ",0
DVOL:   db " VOL ",0
DATR:   db "ATR ",0
DMAX:   db " MAX ",0
DPRE:   db " PRE ",0
DIRQ:   db " IRQ ",0
DTM:    db "TM ",0
DNUF:   db " NUF ",0
DHLD:   db " HN ",0
DQ:     db " Q ",0
endif
SPC:    db "PC ",0
SFR:    db " FR ",0
SNM:    db " NM ",0
SS0:    db " S0 ",0
SP1:    db "JN ",0
SN:     db " TC ",0
S2002:  db " BL ",0
SPUB:   db " PUB ",0
SCT:    db "CT ",0
SMK:    db " MK ",0
SST:    db " ST ",0
SIRQ:   db " IRQ ",0
SRD:    db " RD ",0
SRS:    db " RS ",0

; ---------------------------------------------------------------- audio: tira o S-DSP do mudo ----
; Programa de 8 bytes no SPC700 pelo protocolo da ROM de boot ($2140-$2143): DSP FLG ($6C) = $20 (mudo desligado, eco desligado); desiste em silencio se a ROM nao responder.
SpcUnmute:
        ldx.w #$FFFF
.w1:
        lda.w $2140
        cmp.b #$AA
        bne .w1n
        lda.w $2141
        cmp.b #$BB
        beq .ready
.w1n:
        dex
        bne .w1
        rts
.ready:
        ldx.w #$0200
        stx.w $2142
        lda.b #$01
        sta.w $2141
        lda.b #$CC
        sta.w $2140
        ldx.w #$FFFF
.w2:
        lda.w $2140
        cmp.b #$CC
        beq .go
        dex
        bne .w2
        rts
.go:
        ldy.w #$0000
.nb:
        lda.w SpcProg,y
        sta.w $2141
        tya
        sta.w $2140
        ldx.w #$FFFF
.w3:
        cmp.w $2140
        beq .ok
        dex
        bne .w3
        rts
.ok:
        iny
        cpy.w #$0008
        bne .nb
        ldx.w #$0200
        stx.w $2142
        stz.w $2141
        lda.b #$09
        sta.w $2140
        rts

SpcProg:
        db $8F,$6C,$F2          ; mov $F2,#$6C
        db $8F,$20,$F3          ; mov $F3,#$20
        db $2F,$FE              ; bra $

; ---------------------------------------------------------------- cabecalho e vetores ----
        incsrc "cache.asm"
FontInc:
        incsrc "pal_emph.inc"
        incsrc "font.inc"
        incsrc "m5_irq.asm"     ; (player_mmc5) AREA NOVA: tudo o que o MMC5 acrescenta fica daqui para frente
        incsrc "pal_sel.asm"    ; (player_pc) AREA NOVA: paleta no core
        incsrc "lpl_irq.asm"    ; (player_lpl) AREA NOVA: o $2107 por linha fora do MMC5
org $00FFC0
if !FDS == 1
        db "FDS VIDEO PLAYER V2  "   ; 21 bytes (FDS: nome proprio)
else
        db "NES VIDEO PLAYER V2  "   ; 21 bytes
endif
        db $20                  ; LoROM, lento
        db $00                  ; so' ROM
        db $05                  ; 32 KB
        db $00                  ; sem SRAM
        db $01                  ; NTSC
        db $00
        db $00                  ; versao
        dw $FFFF, $0000         ; complemento / soma, ajustados por fix_snes_checksum.py
org $00FF00
if !FDS == 1
        db "NES",$A3,$01,$0E,$00,$02,$00,$01   ; (FDS) magia, registrador 8 = disco dentro/lado A, PRG 14 x 16 KB, sem CHR-ROM, vertical, NTSC, 1 lado (o firmware reescreve: fdsmk2.c)
else
        db "NES",$A3,$00,$02,$01,$02,$00   ; magia, mapper 0, PRG 2 x 16 KB, CHR 1 x 8 KB, vertical (padrao SMB; mk_nes_package.py reescreve)
endif
org $00FFE4
        dw Dummy, Dummy, Dummy, Dummy
org $00FFEC
        db $00,$00
        dw IrqSel               ; IRQ nativo (player_mmc5: despacho pelo mapper, m5_irq.asm; o Irq original continua no mesmo endereco)
        db $00,$00,$00,$00      ; $FFF0/$FFF1: o firmware do Atari grava aqui (mapper, $A2); nao usados
        dw Dummy, $0000, Dummy, Dummy, Reset, Dummy
