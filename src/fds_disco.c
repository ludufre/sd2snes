/* SPDX-License-Identifier: GPL-2.0-only */
/* Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm. */
/* Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)
 *
 * fds_disco.c -- esticar / desesticar um lado de disco do FDS, EM FLUXO (marco 4).  Ver fds_disco.h.
 * Layout de um lado esticado (FDS_ESTICADO bytes):
 *   lacuna inicial (FDS_LACUNA_INI zeros) | $80 | bloco 1 | CRC | lacuna | $80 | bloco 2 | CRC | lacuna | ... | ultimo bloco | CRC | zeros ate' o fim
 * Blocos.  FONTE: NESdev "FDS disk format": 1 = informacao do disco (56 bytes), 2 = quantidade de arquivos (2), 3 = cabecalho de arquivo (16; tamanho em
 * +$0D, 16 bits), 4 = dados (1 + tamanho do bloco 3 anterior).  Ordem: 1, 2, (3, 4)...
 * CRC.  FONTE: mesma pagina: CRC-16/KERMIT, o bit 1 da marca entra no calculo.  Ordem dos 2 bytes gravados: a pagina nao diz; escolha nossa: byte baixo
 * primeiro (o KERMIT e' refletido: o primeiro bit transmitido e' o bit 0 do byte baixo).  O drive do core gera e confere o mesmo CRC (marco 3).
 * O lado .fds e' lido ate' o ultimo par de blocos 3/4 que comeca por um codigo valido; o que sobra tem de ser zero (FONTE: FDS file format: zeros ate' o fim).
 * Tambem entram blocos alem da quantidade declarada no bloco 2 (arquivos "escondidos" que alguns jogos leem): a volta tem de ser byte a byte.
 * Bloco 5 (dados de teste: $05 e depois $DB $B6 $6D repetidos).  FONTE: NESdev "FDS disk format" (cita o bloco 5 com CRC; nao da' o tamanho).
 *   Achado no acervo (19/11/2026): 30 lados trazem um bloco 5 de 18 bytes depois do ultimo arquivo.  Escolha nossa: o bloco 5 vai do $05 ate' o ultimo
 *   byte nao-zero do lado e e' sempre o ultimo bloco; na volta o tamanho sai do ultimo byte nao-zero do lado esticado, conferido pelo CRC.
 * Bloco final cru: 4 traducoes do acervo trazem um byte $FF solto (e numa delas o padrao do bloco 5) depois do ultimo arquivo.  Escolha nossa: qualquer
 *   sobra nao-zero depois do ultimo arquivo e' tratada como o bloco 5 (bloco final, do primeiro ao ultimo byte nao-zero), para a volta ser byte a byte.
 *   A BIOS nunca le esse bloco ao carregar (ela para depois do ultimo arquivo da contagem).
 * Volta de uma fita REGRAVADA (marco 3): a BIOS regrava blocos no lugar e acrescenta arquivos; depois do ultimo arquivo da contagem do bloco 2 podem sobrar
 *   restos do que havia antes (como no disco de verdade).  Escolha nossa: ja' lidos todos os arquivos da contagem, um bloco que nao confere (marca, codigo
 *   ou CRC) encerra o lado ali, sem erro; o que vem depois e' descartado (a BIOS tambem nao o le).  Antes disso, qualquer erro continua sendo erro.
 * Marco 4 (em fluxo): as regras acima nao mudaram; mudou so' o acesso.  Antes, o lado inteiro ficava na memoria e uma tabela de 512 blocos (4 KB)
 *   guardava inicio e tamanho de cada um.  Agora a 1a passada so' soma (blocos, bytes, sobra) e a 2a refaz o mesmo caminho pelos cabecalhos.
 */
#include <string.h>
#include "fds_disco.h"

uint16_t fds_crc(const uint8_t *p, uint32_t n, uint16_t crc)
{
  uint32_t i; int b;
  for (i = 0; i < n; i++) {
    crc ^= p[i];
    for (b = 0; b < 8; b++) crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u) : (uint16_t)(crc >> 1);
  }
  return crc;
}

/* tamanho do bloco pelo codigo, dado o tamanho do arquivo do ultimo bloco 3; 0 = codigo desconhecido */
static uint32_t tam_bloco(uint8_t codigo, uint32_t tam_arquivo)
{
  switch (codigo) {
    case 1: return 56u;
    case 2: return 2u;
    case 3: return 16u;
    case 4: return 1u + tam_arquivo;
    default: return 0u;
  }
}

/* ---- acesso ---- */

/* FDS_IO_FIXED (o overlay de cartao do firmware, que recusa chamada por ponteiro): as tres funcoes de quem chama
   pelo nome (fds_disco.h); os campos ler/gravar/zerar do fds_io_t so' dizem se cada uma e' pedida */
#ifdef FDS_IO_FIXED
#define IO_LER(io)    fds_io_ler
#define IO_GRAVAR(io) fds_io_gravar
#define IO_ZERAR(io)  fds_io_zerar
#else
#define IO_LER(io)    (io)->ler
#define IO_GRAVAR(io) (io)->gravar
#define IO_ZERAR(io)  (io)->zerar
#endif

static int ler(const fds_io_t *io, uint32_t ofs, uint8_t *p, uint32_t n) { return IO_LER(io)(io->ctx_ler, ofs, p, n) ? FDS_E_IO : 0; }

static int gravar(const fds_io_t *io, uint32_t ofs, const uint8_t *p, uint32_t n) { return IO_GRAVAR(io)(io->ctx_gravar, ofs, p, n) ? FDS_E_IO : 0; }

static int zerar(const fds_io_t *io, uint32_t ofs, uint32_t n)
{
  uint32_t c;
  if (!n) return 0;
  if (io->zerar) return IO_ZERAR(io)(io->ctx_gravar, ofs, n) ? FDS_E_IO : 0;
  memset(io->buf, 0, io->tam);
  while (n) {
    c = n < io->tam ? n : io->tam;
    if (gravar(io, ofs, io->buf, c)) return FDS_E_IO;
    ofs += c; n -= c;
  }
  return 0;
}

/* CRC de n bytes da fonte a partir de ofs (o buffer de trabalho e' usado) */
static int crc_fonte(const fds_io_t *io, uint32_t ofs, uint32_t n, uint16_t *crc)
{
  uint32_t c;
  while (n) {
    c = n < io->tam ? n : io->tam;
    if (ler(io, ofs, io->buf, c)) return FDS_E_IO;
    *crc = fds_crc(io->buf, c, *crc);
    ofs += c; n -= c;
  }
  return 0;
}

/* copia n bytes da fonte (ofs) para o destino (dst), somando o CRC se crc != 0 */
static int copiar(const fds_io_t *io, uint32_t ofs, uint32_t dst, uint32_t n, uint16_t *crc)
{
  uint32_t c;
  while (n) {
    c = n < io->tam ? n : io->tam;
    if (ler(io, ofs, io->buf, c)) return FDS_E_IO;
    if (crc) *crc = fds_crc(io->buf, c, *crc);
    if (gravar(io, dst, io->buf, c)) return FDS_E_IO;
    ofs += c; dst += c; n -= c;
  }
  return 0;
}

/* ---- esticar ---- */

/* bloco: marca, bytes da fonte, CRC (2 bytes, baixo primeiro), gravados em dst.  Devolve o deslocamento depois do CRC (ou erro < 0 em *r). */
static uint32_t gravar_bloco(const fds_io_t *io, uint32_t ofs, uint32_t t, uint32_t dst, int *r)
{
  uint8_t m = FDS_MARCA, c[2];
  uint16_t crc = fds_crc(&m, 1, 0);
  if (gravar(io, dst, &m, 1) || copiar(io, ofs, dst + 1, t, &crc)) { *r = FDS_E_IO; return 0; }
  c[0] = (uint8_t)(crc & 0xFF); c[1] = (uint8_t)(crc >> 8);
  if (gravar(io, dst + 1 + t, c, 2)) { *r = FDS_E_IO; return 0; }
  return dst + 3u + t;
}

int fds_esticar_lado(const fds_io_t *io, uint32_t *lacuna)
{
  uint8_t h[17];
  uint32_t pos, n, dados, tam_arq, t, gap, fim_tam = 0, i, c, dst;
  uint32_t prim = FDS_LADO, ult = 0;           /* 1o e ultimo byte nao-zero da sobra */
  uint8_t byte_pos = 0;
  int r = 0;
  if (!io->buf || io->tam < FDS_BUF_MIN) return FDS_E_IO;
  /* 1a passada: blocos 1 e 2, pares 3/4, sobra */
  if (ler(io, 0, h, 15)) return FDS_E_IO;
  if (h[0] != 1 || memcmp(h + 1, "*NINTENDO-HVC*", 14) != 0) return FDS_E_BLOCO1;
  if (ler(io, 56, h, 1)) return FDS_E_IO;
  if (h[0] != 2) return FDS_E_BLOCO2;
  n = 2; dados = (1u + 56u + 2u) + (1u + 2u + 2u); pos = 58;
  for (;;) {
    if (pos >= FDS_LADO) break;
    c = FDS_LADO - pos < 17u ? FDS_LADO - pos : 17u;
    if (ler(io, pos, h, c)) return FDS_E_IO;
    if (h[0] != 3) break;
    if (pos + 16 > FDS_LADO) return FDS_E_TAMANHO;
    tam_arq = (uint32_t)h[13] | ((uint32_t)h[14] << 8);
    if (pos + 16 >= FDS_LADO || h[16] != 4) break;                  /* bloco 3 sem o 4: fica para a sobra (tem de ser zero) */
    t = tam_bloco(4, tam_arq);
    if (pos + 16 + t > FDS_LADO) return FDS_E_TAMANHO;
    if (n + 2 > FDS_MAX_BLOCOS) return FDS_E_MUITOS;
    n += 2; dados += (1u + 16u + 2u) + (1u + t + 2u);
    pos += 16 + t;
  }
  for (i = pos; i < FDS_LADO; i += c) {                              /* sobra: 1o e ultimo nao-zero */
    uint32_t k;
    c = FDS_LADO - i < io->tam ? FDS_LADO - i : io->tam;
    if (ler(io, i, io->buf, c)) return FDS_E_IO;
    if (i == pos) byte_pos = io->buf[0];
    for (k = 0; k < c; k++) if (io->buf[k]) { if (prim == FDS_LADO) prim = i + k; ult = i + k; }
  }
  if (pos < FDS_LADO && byte_pos != 0) {                             /* bloco final (5 ou cru): ate' o ultimo byte nao-zero */
    if (n + 1 > FDS_MAX_BLOCOS) return FDS_E_MUITOS;
    fim_tam = ult + 1 - pos; n++; dados += 1u + fim_tam + 2u;
  } else if (prim != FDS_LADO) return FDS_E_RESTO;
  /* lacuna entre blocos: a tipica, ou a maior que couber, nunca abaixo da minima */
  gap = FDS_LACUNA_TIP;
  if (FDS_LACUNA_INI + dados + (n - 1) * gap > FDS_ESTICADO) {
    if (FDS_LACUNA_INI + dados > FDS_ESTICADO) return FDS_E_NAO_CABE;
    gap = (FDS_ESTICADO - FDS_LACUNA_INI - dados) / (n - 1);
    if (gap < FDS_LACUNA_MIN) return FDS_E_NAO_CABE;
  }
  if (!io->gravar) { if (lacuna) *lacuna = gap; return (int)n; }    /* so' conferir (o firmware, antes de aceitar a carga) */
  /* 2a passada: grava em ordem */
  if (zerar(io, 0, FDS_LACUNA_INI)) return FDS_E_IO;
  dst = gravar_bloco(io, 0, 56, FDS_LACUNA_INI, &r);
  if (r || zerar(io, dst, gap)) return FDS_E_IO;
  dst = gravar_bloco(io, 56, 2, dst + gap, &r);
  if (r) return FDS_E_IO;
  for (i = 58; i < pos; ) {
    if (ler(io, i, h, 16)) return FDS_E_IO;
    t = tam_bloco(4, (uint32_t)h[13] | ((uint32_t)h[14] << 8));
    if (zerar(io, dst, gap)) return FDS_E_IO;
    dst = gravar_bloco(io, i, 16, dst + gap, &r);
    if (r || zerar(io, dst, gap)) return FDS_E_IO;
    dst = gravar_bloco(io, i + 16, t, dst + gap, &r);
    if (r) return FDS_E_IO;
    i += 16 + t;
  }
  if (fim_tam) {
    if (zerar(io, dst, gap)) return FDS_E_IO;
    dst = gravar_bloco(io, pos, fim_tam, dst + gap, &r);
    if (r) return FDS_E_IO;
  }
  if (zerar(io, dst, FDS_ESTICADO - dst)) return FDS_E_IO;
  if (lacuna) *lacuna = gap;
  return (int)n;
}

/* ---- desesticar ---- */

/* primeiro byte nao-zero a partir de pos (FDS_ESTICADO se nao ha') */
static int pular_zeros(const fds_io_t *io, uint32_t *pos)
{
  uint32_t c, k;
  while (*pos < FDS_ESTICADO) {
    c = FDS_ESTICADO - *pos < io->tam ? FDS_ESTICADO - *pos : io->tam;
    if (ler(io, *pos, io->buf, c)) return FDS_E_IO;
    for (k = 0; k < c; k++) if (io->buf[k]) { *pos += k; return 0; }
    *pos += c;
  }
  return 0;
}

/* ultimo byte nao-zero do esticado (lido de tras para a frente); FDS_ESTICADO se o lado e' todo zero */
static int ultimo_nao_zero(const fds_io_t *io, uint32_t *e)
{
  uint32_t fim = FDS_ESTICADO, c, k;
  while (fim) {
    c = fim < io->tam ? fim : io->tam;
    if (ler(io, fim - c, io->buf, c)) return FDS_E_IO;
    for (k = c; k; k--) if (io->buf[k - 1]) { *e = fim - c + k - 1; return 0; }
    fim -= c;
  }
  *e = FDS_ESTICADO;
  return 0;
}

/* o bloco de 1 + L bytes em pos tem o CRC certo logo depois? (1 = sim, 0 = nao, < 0 erro) */
static int crc_confere(const fds_io_t *io, uint32_t pos, uint32_t L)
{
  uint8_t c[2];
  uint16_t crc = 0;
  if (crc_fonte(io, pos, 1u + L, &crc) || ler(io, pos + 1 + L, c, 2)) return FDS_E_IO;
  return c[0] == (uint8_t)(crc & 0xFF) && c[1] == (uint8_t)(crc >> 8);
}

int fds_desesticar_lado(const fds_io_t *io)
{
  uint32_t pos = 0, sai = 0, t, tam_arq = 0, decl = 0xFFFFFFFFu, arqs = 0, e = 0xFFFFFFFFu;
  uint8_t h[2];
  int n = 0, ok;
  if (!io->buf || io->tam < FDS_BUF_MIN) return FDS_E_IO;
  for (;;) {
    int completo = (decl != 0xFFFFFFFFu && arqs >= decl);            /* todos os arquivos da contagem ja' lidos: um bloco ruim encerra o lado */
    if (pular_zeros(io, &pos)) return FDS_E_IO;                        /* lacuna */
    if (pos >= FDS_ESTICADO) break;                                   /* fim do lado */
    h[1] = 0;
    if (ler(io, pos, h, pos + 1 < FDS_ESTICADO ? 2 : 1)) return FDS_E_IO;
    if (h[0] != FDS_MARCA) { if (completo) break; return FDS_E_MARCA; }
    t = tam_bloco(h[1], tam_arq);
    if (t == 0) {                                                     /* bloco 5 / final cru (o ultimo): termina 0, 1 ou 2 bytes antes do ultimo nao-zero (o CRC pode ter byte 0) */
      uint32_t c, L;
      if (e == 0xFFFFFFFFu && ultimo_nao_zero(io, &e)) return FDS_E_IO;
      for (c = 0; c < 3 && t == 0; c++) {
        if (e + c >= FDS_ESTICADO || e + c < pos + 3) continue;       /* L = e + c - pos - 2 >= 1 */
        L = e + c - pos - 2;                                          /* tamanho do bloco (codigo + dados) */
        if (ler(io, pos + L, h, 1)) return FDS_E_IO;
        if (h[0] == 0) continue;
        ok = crc_confere(io, pos, L);
        if (ok < 0) return ok;
        if (ok) t = L;
      }
      if (t == 0) { if (completo) break; return FDS_E_CRC; }
    }
    if (pos + 3u + t > FDS_ESTICADO || sai + t > FDS_LADO) { if (completo) break; return FDS_E_TAMANHO; }
    ok = crc_confere(io, pos, t);
    if (ok < 0) return ok;
    if (!ok) { if (completo) break; return FDS_E_CRC; }
    if (ler(io, pos + 1, h, 1)) return FDS_E_IO;
    if (h[0] == 3) { if (ler(io, pos + 1 + 13, h, 2)) return FDS_E_IO; tam_arq = (uint32_t)h[0] | ((uint32_t)h[1] << 8); }
    else if (h[0] == 2) { if (ler(io, pos + 2, h, 1)) return FDS_E_IO; decl = h[0]; }
    else if (h[0] == 4) arqs++;
    if (copiar(io, pos + 1, sai, t, 0)) return FDS_E_IO;
    sai += t; pos += 3u + t; n++;
  }
  if (zerar(io, sai, FDS_LADO - sai)) return FDS_E_IO;
  return n;
}
