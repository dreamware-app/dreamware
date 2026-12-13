/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le funzioni sceIo* che usa vita/client/avvio_auto.c, finte e in memoria: pochi file, i codici d'errore della PSVITA e un
 * guasto a scelta all'operazione numero N (test_avvio_auto.c). Nient'altro della PSVITA è imitato. */
#ifndef DW_FINTO_SCEIO_H
#define DW_FINTO_SCEIO_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef int SceUID;
typedef int64_t SceOff;
typedef unsigned SceSize;
typedef int SceSSize;
typedef struct {
	SceOff st_size;
} SceIoStat;

/* psp2common/kernel/iofilemgr.h */
#define SCE_O_RDONLY 0x0001
#define SCE_O_WRONLY 0x0002
#define SCE_O_APPEND 0x0100
#define SCE_O_CREAT 0x0200
#define SCE_O_TRUNC 0x0400
#define SCE_SEEK_SET 0
#define SCE_SEEK_END 2
#define SCE_CST_SIZE 0x0004

#define FS_ENOENT ((int)0x80010002)
#define FS_EIO ((int)0x80010005)
#define FS_EEXIST ((int)0x80010011)
#define FS_N 8
#define FS_BYTE (80 * 1024)

typedef struct {
	char nome[64]; /* "" = posto libero */
	char b[FS_BYTE];
	size_t n;
} fs_file;

typedef enum {
	FS_SANO,
	FS_ERRORE,   /* quella operazione sola risponde errore e non fa niente */
	FS_PIENA,    /* da lì in poi ogni scrittura ne mette solo una parte (scheda piena) */
	FS_CORRENTE, /* manca la corrente: una scrittura arriva a metà, poi niente fa più niente */
	FS_ROVINA,   /* quella scrittura risponde bene, ma rovina anche i byte di prima */
	FS_MUORE,    /* come FS_ROVINA, e da lì in poi non si scrive più niente: si legge soltanto */
	FS_MUTA,     /* quella scrittura risponde bene e non scrive niente */
	FS_LENTA,    /* da lì ogni operazione dà errore, finché chi chiama non ha aspettato tre volte (scheda dopo uno standby) */
} fs_guasto;

static struct {
	fs_file f[FS_N];
	struct {
		fs_file *f;
		size_t pos;
		int modo;
	} aperto[4];
	fs_guasto guasto;
	int quando;   /* a quale operazione, da 1; 0 = mai */
	size_t parte; /* byte che passano con FS_PIENA e FS_CORRENTE */
	int fatte;    /* operazioni fatte */
	bool morto;
	int lenta;    /* attese che mancano perché la scheda risponda di nuovo */
	bool sync_no; /* un sync ha risposto errore: quei byte possono non essere sulla scheda */
	const char *protetto; /* i file che finiscono così: mai creati, troncati, tolti o rinominati */
	int proibite;         /* volte che non è stato così */
} FS;

static fs_file *fs_cerca(const char *nome)
{
	for (int i = 0; i < FS_N; i++)
		if (FS.f[i].nome[0] && strcmp(FS.f[i].nome, nome) == 0)
			return &FS.f[i];
	return NULL;
}

static fs_file *fs_metti(const char *nome, const char *b, size_t n)
{
	fs_file *f = fs_cerca(nome);
	for (int i = 0; i < FS_N && !f; i++)
		if (!FS.f[i].nome[0])
			f = &FS.f[i];
	if (!f || n > FS_BYTE)
		return NULL;
	strncpy(f->nome, nome, sizeof(f->nome) - 1);
	if (n)
		memcpy(f->b, b, n);
	f->n = n;
	return f;
}

/* una operazione in più: true = questa non riesce */
static bool fs_no(void)
{
	if (FS.morto)
		return true;
	FS.fatte++;
	if (FS.fatte == FS.quando && FS.guasto == FS_LENTA)
		FS.lenta = 3;
	if (FS.lenta)
		return true;
	if (FS.fatte != FS.quando)
		return false;
	if (FS.guasto == FS_CORRENTE)
		FS.morto = true;
	return FS.guasto == FS_ERRORE || FS.guasto == FS_CORRENTE;
}

static bool fs_protetto(const char *nome)
{
	const size_t l = strlen(FS.protetto), n = strlen(nome);
	return n >= l && strcmp(nome + n - l, FS.protetto) == 0;
}

static SceUID sceIoOpen(const char *nome, int modo, int permessi)
{
	(void)permessi;
	if (fs_protetto(nome) && (modo & (SCE_O_TRUNC | SCE_O_CREAT)))
		FS.proibite++;
	if (fs_no())
		return FS_EIO;
	fs_file *f = fs_cerca(nome);
	if (!f && !(modo & SCE_O_CREAT))
		return FS_ENOENT;
	if (!f)
		f = fs_metti(nome, "", 0);
	for (int i = 0; f && i < 4; i++)
		if (!FS.aperto[i].f) {
			if (modo & SCE_O_TRUNC)
				f->n = 0;
			FS.aperto[i].f = f;
			FS.aperto[i].pos = 0;
			FS.aperto[i].modo = modo;
			return 0x40010001 + i;
		}
	return FS_EIO;
}

#define FS_FD(fd) FS.aperto[(fd) - 0x40010001]

static SceOff sceIoLseek(SceUID fd, SceOff dove, int da)
{
	if (fs_no())
		return FS_EIO;
	FS_FD(fd).pos = (size_t)((da == SCE_SEEK_END ? (SceOff)FS_FD(fd).f->n : 0) + dove);
	return (SceOff)FS_FD(fd).pos;
}

static SceSSize sceIoRead(SceUID fd, void *b, SceSize n)
{
	if (fs_no() || !(FS_FD(fd).modo & SCE_O_RDONLY))
		return FS_EIO;
	const fs_file *f = FS_FD(fd).f;
	size_t resta = f->n > FS_FD(fd).pos ? f->n - FS_FD(fd).pos : 0, k = n < resta ? n : resta;
	k = k > 1000 ? 1000 : k; /* a pezzi: chi legge deve insistere */
	memcpy(b, f->b + FS_FD(fd).pos, k);
	FS_FD(fd).pos += k;
	return (SceSSize)k;
}

static SceSSize sceIoWrite(SceUID fd, const void *b, SceSize n)
{
	const bool vivo = !FS.morto, no = fs_no(), adesso = vivo && FS.fatte == FS.quando;
	size_t k = n;
	if (adesso && FS.guasto == FS_CORRENTE)
		k = FS.parte < n ? FS.parte : n;
	else if (no || !(FS_FD(fd).modo & SCE_O_WRONLY) || (FS.guasto == FS_MUORE && FS.quando && FS.fatte > FS.quando))
		return FS_EIO;
	if (FS.guasto == FS_PIENA && FS.quando && FS.fatte >= FS.quando)
		k = FS.parte < n ? FS.parte : n;
	if (adesso && FS.guasto == FS_MUTA)
		return (SceSSize)n;
	fs_file *f = FS_FD(fd).f;
	if (FS_FD(fd).modo & SCE_O_APPEND)
		FS_FD(fd).pos = f->n;
	if (FS_FD(fd).pos + k > FS_BYTE)
		return FS_EIO;
	memcpy(f->b + FS_FD(fd).pos, b, k);
	FS_FD(fd).pos += k;
	if (FS_FD(fd).pos > f->n)
		f->n = FS_FD(fd).pos;
	if (adesso && (FS.guasto == FS_ROVINA || FS.guasto == FS_MUORE))
		memset(f->b, 0, f->n < 40 ? f->n : 40);
	return no ? FS_EIO : (SceSSize)k;
}

static int sceIoSyncByFd(SceUID fd, int come)
{
	(void)fd;
	(void)come;
	if (!fs_no())
		return 0;
	FS.sync_no = true;
	return FS_EIO;
}

static int sceKernelDelayThread(unsigned us)
{
	(void)us;
	FS.lenta -= FS.lenta > 0;
	return 0;
}

static int sceIoClose(SceUID fd)
{
	FS_FD(fd).f = NULL; /* chiuso anche con un errore */
	return fs_no() ? FS_EIO : 0;
}

static int sceIoChstatByFd(SceUID fd, const SceIoStat *st, unsigned cosa)
{
	if (fs_no() || cosa != SCE_CST_SIZE || st->st_size > (SceOff)FS_FD(fd).f->n)
		return FS_EIO;
	FS_FD(fd).f->n = (size_t)st->st_size;
	return 0;
}

static int sceIoRemove(const char *nome)
{
	FS.proibite += fs_protetto(nome);
	if (fs_no())
		return FS_EIO;
	fs_file *f = fs_cerca(nome);
	if (!f)
		return FS_ENOENT;
	f->nome[0] = '\0';
	return 0;
}

static int sceIoRename(const char *da, const char *a)
{
	FS.proibite += fs_protetto(da) || fs_protetto(a);
	if (fs_no())
		return FS_EIO;
	fs_file *f = fs_cerca(da);
	if (!f)
		return FS_ENOENT;
	if (fs_cerca(a))
		return FS_EEXIST; /* come sulla PSVITA: 0x80010011 */
	strncpy(f->nome, a, sizeof(f->nome) - 1);
	return 0;
}

#endif
