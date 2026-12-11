; SPDX-License-Identifier: GPL-2.0-only
; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
;
; m5_irq.asm -- GERADO por roteiros/gera_player_mmc5.py (nao editar: edite player_m5c/nes_player_r6.asm e gere de novo).
; AREA NOVA do player final do MMC5 (incluida depois do font.inc: nada do pv6c muda de endereco).
;   IrqSel: o vetor de IRQ vem para ca'.  Mapper do bloco de configuracao do firmware ($00:FF04, constante durante o jogo) != 5 -> o Irq ORIGINAL do
;     pv6c; = 5 -> IrqM5.  Custo para os outros jogos: ~15 ciclos da CPU na entrada do IRQ (lda.l, cmp, beq, jml; o rep/pha sao os do proprio Irq).
;   IrqM5, MapPlanM5, MkOrM5: copias do player_m5c (= pv6c + os desvios por PPLF).  MapPartM/MapRefreshM: sem o bit 1 do $801C, as rotinas ORIGINAIS.
;   Variaveis novas $0FE0-$0FE4 (PPLF, MKR2, MKR3, PND2, PND3) zeradas na 1a entrada no IrqM5 (marca $354D em $0FE5: o Reset do pv6c nao zera a WRAM).
PPLF    = $0FE0             ; (m5c) 2 = paginas por linha neste quadro (bit 1 do $801C); zerado no inicio
MKR2    = $0FE1             ; (m5c) faixas a copiar, pagina 2 (ExRAM)
MKR3    = $0FE2             ; (m5c) pagina 3 (preenchimento)
PND2    = $0FE3             ; (m5c) faixas pendentes da pagina 2 (depois de um mapa inteiro); PND3 logo depois (lidas como palavra)
PND3    = $0FE4

M5MAG   = $0FE5             ; (player_mmc5) marca de 2 bytes: variaveis da m5c ja' zeradas
M5R30   = $0FE7             ; (player_mmc5) 1 = linhas 30-31 do mapa ja' na VRAM (copia inteira seguinte = 2 x 1920 B)
M5VIRQ  = 204               ; (player_mmc5) linha do V-IRQ no MMC5 (pv6c: 225): a preparacao (so' CPU) leva 7 a 11 linhas medidas (MapPlan 3 a 5); M5Wait segura a 1a escrita no video ate' a 225
M5OAML  = 255               ; (player_mmc5) OAM so' comeca ate' a 254
M5PALL  = 261               ; (player_mmc5) paletas A/B so' ate' a 260

IrqSel:                         ; vetor de IRQ nativo.  Faz as 2 primeiras instrucoes do Irq (rep #$30, pha: as mesmas no Irq e no IrqM5) e entra depois delas:
        rep #$30                ; custo a mais para os outros jogos = lda.l + cmp + beq + jml (~15 ciclos da CPU)
        pha
        lda.l $00FF03           ; $A3 (4o byte da marca do bloco de configuracao do firmware) | mapper << 8 (nesmk2.h NESMK2_CFG_ADDR + 3/+4)
        cmp.w #$05A3
        beq .m5
        jml IrqL+3              ; (player_lpl) todos os outros jogos: o Irq do pv6c com o desvio do LPL (lpl_irq.asm) --: o IRQ do pv6c, no mesmo endereco, depois do 'rep #$30 / pha' (3 bytes)
.m5:    lda.l $000000|M5MAG
        cmp.w #$354D
        beq .ok
        lda.w #$0000
        sta.l $000000|PPLF      ; PPLF, MKR2
        sta.l $000000|MKR3      ; MKR3, PND2
        sta.l $000000|PND3      ; PND3 (e o byte baixo da marca, regravado abaixo)
        sta.l $000000|M5R30     ; M5R30 e o byte seguinte
        lda.w #$354D
        sta.l $000000|M5MAG
.ok:    jml IrqM5+3             ; idem: o IrqM5 comeca com as mesmas 2 instrucoes

M5Wait:                         ; (player_mmc5) IRQ adiantado: espera a linha 225 antes de escrever no video.  So' espera na faixa 200..224 (adiantado); em
        php                     ; qualquer outra linha (vblank, ou IRQ muito atrasado ja' na imagem seguinte) volta na hora.
        sep #$20
        pha
.w:     lda.w $213F             ; zera o seletor de byte de $213D
        lda.w $2137             ; trava H/V
        lda.w $213D
        sta.w VOKV              ; V (baixo)
        lda.w $213D
        and.b #$01
        bne .x                  ; V >= 256: vblank
        lda.w VOKV
        cmp.b #225
        bcs .x                  ; 225..255: vblank
        cmp.b #200
        bcs .w                  ; 200..224: adiantado -> espera
.x:     pla
        plp
        rts

M5VOkE:                         ; (player_mmc5) carry = em tempo: o VOk(250) do pv6c, ou a faixa 200..224 do IRQ adiantado.  A de 8 bits.
        lda.b #250-200
        jsr VOk
        bcs .r
        lda.w $213F
        lda.w $2137
        lda.w $213D
        sta.w VOKV
        lda.w $213D
        and.b #$01
        bne .n
        lda.w VOKV
        cmp.b #200
        bcc .n                  ; 0..199: atrasado
        cmp.b #225
        bcs .n                  ; 225..: o VOk ja' recusou (depois da 250)
        sec
.r:     rts
.n:     clc
        rts

MapPartM:                       ; sem o bit: o MapPart do pv6c (o mesmo de todos os jogos)
        lda.w PPLF
        bne .n
        jmp MapPart
.n:     jmp MapPart4
MapRefreshM:
        lda.w PPLF
        bne .n
        jmp MapRefresh
.n:     jmp MapRefresh4

IrqM5:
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
        lda.b #M5VIRQ           ; (player_mmc5) proximo IRQ adiantado (o trabalho so' de CPU corre antes do vblank; M5Wait antes de escrever no video)
        sta.w $4209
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
        jsr M5Wait              ; (player_mmc5) IRQ adiantado: a tela de texto escreve na VRAM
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
        jsr M5VOkE              ; (player_mmc5) o VOk(250) do pv6c; o IRQ adiantado (linha 200..224) tambem esta' em tempo
        bcs .intime
        jsr Late
        lda.b #$01
        sta.b HOLD
        brl .vlate
.intime:
        lda.w PENDBLK           ; (pv6c) apagar adiado do IRQ anterior: agora, no inicio do vblank
        beq .npb
        stz.w PENDBLK
        jsr M5Wait              ; (player_mmc5) apagar so' no vblank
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
        pha                     ; (player_mmc5) A = banco do buffer.  MapPlan ainda na imagem (so' le o cabecalho); depois espera o vblank
        stz.w MPLAN
        lda.b HOLD
        bne .m5ph
        jsr MapPlanM5
        sta.w MPLAN
.m5ph:  jsr M5Wait
        pla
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
        lda.b HOLD
        beq .hok
        brl .nomapdma
.hok:   lda.w MPLAN             ; (player_mmc5) plano feito antes do M5Wait             ; (pv5) 0 = nada; 1 = faixas marcadas (depois da OAM e das paletas); 2 = mapa inteiro (aqui, antes de tudo)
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
        lda.b MVER              ; (player_mmc5) $FF = copia forcada (saida da tela de texto, combinacao do controle): VRAM do mapa desconhecida
        cmp.b #$FF
        bne .m5r
        stz.w M5R30
.m5r:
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
        ora.w M5R30             ; (player_mmc5) linhas 30-31 ja' copiadas uma vez: so' as 0..29 (256 B, ~1,6 linha a menos)
        bne .m30
        ldx.w #$1000
        stx.w $4305
        lda.b #$01
        sta.w $420B
        sta.w M5R30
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
.mfe:   lda.w PPLF              ; (m5c) desvio
        beq .mfp
        jsr PplFull
.mfp:   ldx.w #$8002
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
        lda.w PPLF              ; (m5c) desvio
        beq .nppl
        jsr PplHdma
.nppl:  lda.b HDM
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
        bmi .osd                ; (player_pc) bit 7 = aviso da paleta (so' depois de uma troca)
        dec.b NOTE
        lda.b #$04              ; aviso: so' o BG3 (texto)
        sta.b TM
        bra .nonote2
.osd:   jsr OsdIrq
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
        cmp.w #225              ; (player_mmc5) linha 0..224: o IRQ ja' passou para o quadro seguinte -- atrasado tambem (o pv6c so' olhava >= 252)
        bcc .m5wr
        cmp.w #M5OAML           ; (player_mmc5) OAM + paletas + o resto = ~7,2 linhas medidas: comecando ate' a 254 terminam antes da 262
        sep #$20
        bcc .nofb
        bra .m5lt
.m5wr:  sep #$20
.m5lt:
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
        lda.b #M5PALL-200       ; (player_mmc5) paletas A/B e lista de trocas (CGRAM + canal 6): ~0,9 linha medida, ate' a 260 (pv6c: 257)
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
        jsr MapPartM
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
        jsr MapRefreshM          ; (pv6b) rede de seguranca do mapa: uma faixa por quadro em rodizio, so' com o vblank que SOBROU (depois do cache e dos tiles de CHR-RAM)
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
if !PADTST != 0
        jsr PadTst              ; (player_pc) so' no teste
endif
        ; ---- combos (regra do Mk.III 2.18.1, fw/base_2.18.1/snes/nes/nes_transport_device.a65: nes_dev_igr_check): comparacao EXATA da palavra {$4219,$4218}; dispara so' na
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
.cb3:   cmp.b #$42              ; (player_pc) L+R+Esquerda+Y: proxima paleta
        bne .cbdone
        lda.b #$04
        sta.b CMB
        bra .cbdone
.cb2:
        cmp.b #$18
        bne .cb3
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
        bne .cbpal
        lda.b HUD
        eor.b #$01
        sta.b HUD
        bra .nocmb
.cbpal: cmp.b #$04              ; (player_pc) paleta
        bne .cbmcu
        jsr PalNext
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


MapPlanM5:
        lda.b KK
        sta.b HP+2
        ldx.w #$801C            ; (m5c) TESTE DO BIT: PPLF = bit 1 do $801C do buffer exibido
        stx.b HP
        lda.b [HP]
        and.b #$02
        sta.w PPLF
        beq .pp0
        stz.w MKR2
        stz.w MKR3
.pp0:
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
        jsr MkOrM5
        lda.w MKH
        dec
        sta.w MKT
.lp:    lda.w MKT
        cmp.w VRF
        beq .dn
        jsr MkFind
        bcc .full
        jsr MkOrM5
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
        jsr PplCnt              ; (m5c) desvio dentro da rotina (3 bytes: os desvios antigos do MapPlan continuam ao alcance); volta com as flags de MKN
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
MkOrM5:   sta.b HP+2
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
        lda.w PPLF              ; (m5c) desvio
        beq .np
        jsr PplOr
.np:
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
; ---- (m5c) PAGINAS POR LINHA: rotinas novas (so' chamadas com PPLF != 0) ----
PplCnt:                         ; MapPlan: com o bit, MKN += faixas das paginas 2/3; sempre volta com A = MKN e as flags dele (o 'bne .som' original testava o adc)
        lda.w PPLF
        beq .r
        lda.w MKR2
        jsr Pop8
        clc
        adc.w MKN
        sta.w MKN
        lda.w MKR3
        jsr Pop8
        clc
        adc.w MKN
        sta.w MKN
.r:     lda.w MKN
        rts
PplOr:                          ; MkOr: HP+2 = banco do buffer em exame (HP e' refeito pelo MkOr logo depois)
        ldx.w #$801E
        stx.b HP
        lda.b [HP]
        ora.w MKR2
        sta.w MKR2
        ldx.w #$801F
        stx.b HP
        lda.b [HP]
        ora.w MKR3
        sta.w MKR3
        rts
PplFull:                        ; mapa inteiro copiado (paginas 0/1): as 2/3 ficam pendentes
        lda.b #$FF
        sta.w PND2
        sta.w PND3
        rts
PplHdma:                        ; canal 4: $2107 por linha (indireto, modo 0, +$1E00 + L do buffer travado; banco no $4347); liga o bit 4 do HDM
        lda.b #$7E              ; tabela de entrada do canal 4 em $7E:20E0 (livre: HTB4 usa $20A0 + ate' ~22 B; copia 1 em $21C0)
        pha
        plb
        lda.b #$F0
        sta.w TBLS+$E0
        ldx.w #$9E08            ; $1E00 + 8
        stx.w TBLS+$E1
        lda.b #$F0
        sta.w TBLS+$E3
        ldx.w #$9E78            ; $9E08 + 112
        stx.w TBLS+$E4
        stz.w TBLS+$E6
        phk
        plb
        lda.b #$40
        sta.w $4340
        lda.b #$07
        sta.w $4341
        ldx.w #TBLS+$E0
        stx.w $4342
        lda.b #$7E
        sta.w $4344
        lda.b HDM
        ora.b #$10
        sta.b HDM
        rts
PplVAddr:                       ; A 16 bits = $0800 + X*$80; X = faixa (0..31): paginas 2/3 (X >= 16) em $2800 -> +$1800; grava $2116
        cpx.w #$0010
        bcc .s
        clc
        adc.w #$1800
.s:     sta.w $2116
        rts
PplMkb:                         ; MapPart4: X = 16 -> MKB = MKR2; X = 24 -> MKR3
        cpx.w #$0010
        bne .n
        lda.w MKR2
        sta.w MKB
.n:     cpx.w #$0018
        bne .r
        lda.w MKR3
        sta.w MKB
.r:     rts
; PendPart (m5c, IRQ): copia as faixas PENDENTES das paginas 2/3 (PND2/PND3: deixadas por um mapa inteiro), da mais baixa para a mais alta, enquanto a faixa
; ainda terminar no vblank (linha 225..257 antes do DMA, como o MapRefresh).  Fonte KK:$B000 + k*$100 (pagina 2 = k 0..7, 3 = 8..15), VRAM $2800 + k*$80.
PendPart:
.lp:    rep #$20
        lda.w PND2              ; 16 bits: PND2 (k 0..7) e PND3 (k 8..15)
        beq .r16
        ldx.w #$0000
.f:     lsr
        bcs .got
        inx
        bra .f
.got:   sep #$20                ; (8 bits: $2137 lido em 16 bits leria tambem o $2138 = dado da OAM)
        lda.w $2137             ; trava de linha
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
        txa
        xba                     ; k * $100
        clc
        adc.w #$B000
        sta.w $4302
        txa
        asl
        asl
        asl
        asl
        asl
        asl
        asl                     ; k * $80 palavras
        clc
        adc.w #$2800
        sta.w $2116
        lda.w #$0100
        sta.w $4305
        lda.w #$0001            ; mascara do bit k
        cpx.w #$0000
        beq .m0
.ms:    asl
        dex
        bne .ms
.m0:    eor.w #$FFFF
        and.w PND2
        sta.w PND2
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
        bra .lp
.r16:   sep #$20
        rts
MapRefresh4:                    ; (m5c) copia do MapRefresh: 32 faixas (4 paginas); antes, as faixas pendentes do mapa inteiro
        jsr PendPart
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
        and.w #$001F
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
        jsr PplVAddr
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
MapPart4:                       ; (player_mmc5) copia as faixas marcadas das 4 paginas (MKR0..MKR3), da faixa 0 a' 31, enquanto cada uma termina no vblank
        %vmark(1)
        lda.b #$80
        sta.w $2115
        lda.b #$01
        sta.w $4300
        lda.b #$18
        sta.w $4301
        lda.b KK
        sta.w $4304
        ldx.w #$0000            ; X = pagina*8 + faixa
        lda.w MKR0
        jsr .pg
        bcs .ab
        ldx.w #$0008
        lda.w MKR1
        jsr .pg
        bcs .ab
        ldx.w #$0010
        lda.w MKR2
        jsr .pg
        bcs .ab
        ldx.w #$0018
        lda.w MKR3
        jsr .pg
        bcs .ab
        lda.w MKH
        sta.w VRF
        lda.b #$01
        sta.w VRFOK
        %vmark(2)
        rts
.ab:    stz.w VRFOK             ; nao coube: copia inteira no proximo quadro
        %vmark(2)
        rts
.pg:    sta.w MKB               ; A = marcas da pagina (bit 0 = faixa X); volta com carry = nao coube
.b:     lda.w MKB
        beq .ok                 ; nenhuma marca a mais nesta pagina
        lsr.w MKB
        bcc .nx
        lda.w $2137             ; trava de linha: so' comeca se termina dentro do vblank
        lda.w $213D
        xba
        lda.w $213D
        and.b #$01
        xba
        rep #$20
        cmp.w #258              ; (pv5) faixa (~1,6 linha + codigo) tem de terminar ate' a 261
        bcs .abp
        cmp.w #225
        bcc .abp
        txa
        xba                     ; X * $100 = deslocamento no buffer (pagina*$800 + faixa*$100)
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
        jsr PplVAddr            ; paginas 2/3 (X >= 16): +$1800
        lda.w #$0100
        sta.w $4305
        sep #$20
        lda.b #$01
        sta.w $420B
.nx:    inx
        bra .b
.ok:    clc
        rts
.abp:   sep #$20
        sec
        rts
