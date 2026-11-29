/* SPDX-License-Identifier: GPL-2.0-only */
/* Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm. */
/* Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)
 *
 * fds_disco.h -- lado de disco "esticado" (como o drive entregaria) a partir de um lado .fds, e o caminho de volta.
 * EM FLUXO (marco 4): a fonte e o destino sao lidos e gravados aos pedacos, por funcoes de quem chama, com um buffer de trabalho
 * dado por quem chama (no firmware, 512 bytes).  Sem alocacao dinamica, sem tabelas: o mesmo codigo compila no host
 * (tests/host/run_fds.sh e as provas do projeto STorm FDS) e no firmware (fdsmk2.c, overlay de cartao 7: cartao -> PSRAM
 * na carga; modules/fdsdisk/fdsmod.c, modulo de sessao: PSRAM -> cartao no save).
 * So' biblioteca padrao (stdint/string).
 * FONTE: NESdev "FDS disk format" e "FDS file format" (lidas em 19/11/2026; notas do projeto STorm FDS).
 */
#ifndef FDS_DISCO_H
#define FDS_DISCO_H
#include <stdint.h>

#define FDS_LADO          65500u   /* FONTE: FDS file format: cada lado tem 65.500 bytes, sem CRC e sem lacunas */
#define FDS_CAB           16u      /* cabecalho opcional: "FDS" $1A, byte 4 = lados */
#define FDS_ESTICADO      81920u   /* escolha nossa: um lado esticado ocupa $14000 bytes na PSRAM (4 lados = $50000) */
#define FDS_LACUNA_INI    3538u    /* FONTE: lacuna inicial tipica 28.300 bits = 3.537,5 bytes (minimo 26.150 bits) */
#define FDS_LACUNA_TIP    122u     /* FONTE: lacuna entre blocos tipica 976 bits = 122 bytes (minimo 480 bits = 60) */
#define FDS_LACUNA_MIN    72u      /* escolha nossa (marco antigo): a BIOS espera ~5 ms (~60 bytes) entre blocos antes de procurar a marca */
#define FDS_MARCA         0x80u    /* FONTE: a lacuna (zeros) termina num bit 1; em bytes, $80 */
#define FDS_MAX_BLOCOS    512u
#define FDS_BUF_MIN       32u      /* menor buffer de trabalho aceito */

/* erros (valores negativos) */
#define FDS_E_BLOCO1     (-1)   /* lado nao comeca com o bloco 1 ("*NINTENDO-HVC*") */
#define FDS_E_BLOCO2     (-2)   /* falta o bloco 2 */
#define FDS_E_TAMANHO    (-3)   /* bloco passa do fim do lado */
#define FDS_E_RESTO      (-4)   /* sobra nao-zero depois do ultimo bloco (nao caberia na volta byte a byte) */
#define FDS_E_NAO_CABE   (-5)   /* nao cabe em FDS_ESTICADO nem com a lacuna minima */
#define FDS_E_CRC        (-6)   /* desesticar: CRC errado */
#define FDS_E_MARCA      (-7)   /* desesticar: bloco com codigo desconhecido */
#define FDS_E_MUITOS     (-8)   /* blocos demais */
#define FDS_E_IO         (-9)   /* leitura ou gravacao de quem chama falhou, ou buffer pequeno demais */

/* Entrada e saida.  Os deslocamentos sao relativos ao inicio do lado (fonte e destino).  0 = ok, outro valor = falha.
 *   ler    : fonte (o lado de 65.500 bytes ao esticar; o esticado de 81.920 ao desesticar)
 *   gravar : destino; o destino e' gravado em ordem crescente, do byte 0 ao ultimo, sem buracos
 *   zerar  : destino, n zeros a partir de ofs (NULL = gravar() com o buffer zerado) */
typedef struct {
  int (*ler)(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n);
  void *ctx_ler;
  int (*gravar)(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n);
  int (*zerar)(void *ctx, uint32_t ofs, uint32_t n);
  void *ctx_gravar;
  uint8_t *buf;       /* buffer de trabalho */
  uint32_t tam;       /* tamanho do buffer (>= FDS_BUF_MIN) */
} fds_io_t;

/* FDS_IO_FIXED (fds_disco.c compilado no overlay de cartao do firmware): quem chama define estas tres, chamadas
 * pelo nome em vez de io->ler / io->gravar / io->zerar (mesmos argumentos e retorno). */
int fds_io_ler(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n);
int fds_io_gravar(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n);
int fds_io_zerar(void *ctx, uint32_t ofs, uint32_t n);

/* CRC-16/KERMIT (polinomio $1021 refletido = $8408, inicial 0, sem inversao final), sobre a marca $80 e o bloco; incremental. */
uint16_t fds_crc(const uint8_t *p, uint32_t n, uint16_t crc);

/* Estica um lado de 65.500 bytes (io->ler) em FDS_ESTICADO bytes (io->gravar).  Devolve o numero de blocos (> 0) ou um erro.
 * *lacuna recebe a lacuna entre blocos usada (FDS_LACUNA_TIP, ou menor ate' FDS_LACUNA_MIN quando o lado e' cheio).
 * Le a fonte duas vezes (1a passada: so' cabecalhos e a sobra; 2a: copia); grava o destino uma vez, em ordem.
 * io->gravar = NULL: so' a 1a passada (confere o lado e devolve blocos/lacuna; nada e' gravado). */
int fds_esticar_lado(const fds_io_t *io, uint32_t *lacuna);

/* Volta: le um lado esticado (io->ler) e grava os 65.500 bytes (io->gravar): blocos sem CRC, zeros no fim.  Devolve o numero de blocos
 * ou um erro.  Le cada bloco duas vezes (CRC, depois copia): nada e' gravado de um bloco antes de o CRC conferir. */
int fds_desesticar_lado(const fds_io_t *io);

#endif
