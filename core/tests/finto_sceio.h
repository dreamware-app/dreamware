/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le funzioni sceIo* che usano vita/client/avvio_auto.c e vita/common/segreti.c, finte e in memoria: pochi file, i codici
 * d'errore della PSVITA e un guasto a scelta all'operazione numero N (test_avvio_auto.c, test_segreti.c). Nient'altro della
 * PSVITA è imitato. Ogni test ha la sua copia: FS_N, FS_BYTE, FS_NOME, FS_CARTELLE e FS_CARTELLA si possono dare prima di
 * includerlo. finto_promoter.h (test_installa_update.c) ci aggiunge le funzioni del sistema che installano. */
#ifndef DW_FINTO_SCEIO_H
#define DW_FINTO_SCEIO_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define FS_FORSE static __attribute__((unused)) /* non tutti i test le usano tutte */

typedef int SceUID;
typedef int64_t SceOff;
typedef unsigned SceSize;
typedef int SceSSize;
typedef struct {
	unsigned short year, month, day, hour, minute, second;
	unsigned microsecond;
} SceDateTime;
typedef struct {
	SceOff st_size;
	unsigned st_mode; /* solo da sceIoDread con FS.sottocartelle */
	SceDateTime st_ctime; /* solo da sceIoGetstat: FS.anno */
} SceIoStat;
typedef struct {
	SceIoStat d_stat;
	char d_name[256];
} SceIoDirent;
typedef struct {
	char id[16];
} SceKernelOpenPsId;
typedef int SceKernelLwMutexWork;

/* psp2common/kernel/iofilemgr.h */
#define SCE_O_RDONLY 0x0001
#define SCE_O_WRONLY 0x0002
#define SCE_O_APPEND 0x0100
#define SCE_O_CREAT 0x0200
#define SCE_O_TRUNC 0x0400
#define SCE_O_EXCL 0x0800
#define SCE_SEEK_SET 0
#define SCE_SEEK_END 2
#define SCE_CST_SIZE 0x0004
#define SCE_S_ISDIR(m) (((m) & 0xF000) == 0x1000)

#define FS_ENOENT ((int)0x80010002)
#define FS_EIO ((int)0x80010005)
#define FS_EEXIST ((int)0x80010011)
#ifndef FS_N
#define FS_N 8
#endif
#ifndef FS_BYTE
#define FS_BYTE (80 * 1024)
#endif
#ifndef FS_NOME
#define FS_NOME 64
#endif
#ifndef FS_CARTELLE
#define FS_CARTELLE 6
#define FS_CARTELLA 48
#endif

typedef struct {
	char nome[FS_NOME]; /* "" = posto libero */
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
	/* una parte della memoria che non collabora, per tutto il tempo: i file che cominciano così */
	const char *rotta;
	bool no_leggi, no_scrivi, no_togli, no_sync;
	int cambi_rotta; /* scritture, creazioni e cancellazioni riuscite lì */
	/* cartelle: se cartelle_vere un file si crea solo dove c'è la sua */
	bool cartelle_vere;
	char cartella[FS_CARTELLE][FS_CARTELLA];
	unsigned short anno; /* la data di ogni file, per sceIoGetstat */
	bool sottocartelle; /* sceIoDread le dà, dopo i file; sceIoMkdir vuole quella sopra */
	int dread_no;    /* sceIoDread dà errore dopo tanti nomi; 0 = mai */
	int dread_i;
	int dread_volte; /* per quante aperture della cartella */
	uint8_t psid[16];
	bool psid_no;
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

static bool fs_rotta(const char *nome) { return FS.rotta && strncmp(nome, FS.rotta, strlen(FS.rotta)) == 0; }

static bool fs_protetto(const char *nome)
{
	if (!FS.protetto)
		return false;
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
	if (fs_rotta(nome) && ((FS.no_leggi && (modo & SCE_O_RDONLY)) || (FS.no_scrivi && (modo & SCE_O_WRONLY))))
		return FS_EIO;
	if (!f && !(modo & SCE_O_CREAT))
		return FS_ENOENT;
	if (f && (modo & SCE_O_EXCL))
		return FS_EEXIST;
	if (!f && FS.cartelle_vere) {
		bool c = false;
		for (int i = 0; i < FS_CARTELLE; i++) {
			const size_t l = strlen(FS.cartella[i]);
			c = c || (l && strncmp(nome, FS.cartella[i], l) == 0 && nome[l] == '/' && !strchr(nome + l + 1, '/'));
		}
		if (!c)
			return FS_ENOENT;
	}
	if (!f)
		f = fs_metti(nome, "", 0);
	if (f && (modo & SCE_O_WRONLY))
		FS.cambi_rotta += fs_rotta(nome);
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
	if (!fs_no() && !(FS.no_sync && FS_FD(fd).f && fs_rotta(FS_FD(fd).f->nome)))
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

FS_FORSE int sceIoChstatByFd(SceUID fd, const SceIoStat *st, unsigned cosa)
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
	if (fs_rotta(nome) && FS.no_togli)
		return FS_EIO;
	FS.cambi_rotta += fs_rotta(nome);
	f->nome[0] = '\0';
	return 0;
}

FS_FORSE int sceIoRename(const char *da, const char *a)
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

FS_FORSE int sceIoGetstat(const char *nome, SceIoStat *st)
{
	if (fs_no() || (fs_rotta(nome) && FS.no_leggi))
		return FS_EIO;
	const fs_file *f = fs_cerca(nome);
	if (!f)
		return FS_ENOENT;
	st->st_size = (SceOff)f->n;
	st->st_ctime.year = FS.anno;
	return 0;
}

/* c'è la cartella che contiene nome? */
FS_FORSE bool fs_sopra_c_e(const char *nome)
{
	const size_t l = (size_t)(strrchr(nome, '/') - nome);
	for (int i = 0; i < FS_CARTELLE; i++)
		if (strlen(FS.cartella[i]) == l && strncmp(FS.cartella[i], nome, l) == 0)
			return true;
	return false;
}

FS_FORSE int sceIoMkdir(const char *nome, int permessi)
{
	(void)permessi;
	if (fs_no() || (fs_rotta(nome) && FS.no_scrivi))
		return FS_EIO;
	for (int i = 0; i < FS_CARTELLE; i++)
		if (strcmp(FS.cartella[i], nome) == 0)
			return FS_EEXIST;
	if (FS.sottocartelle && !fs_sopra_c_e(nome))
		return FS_ENOENT;
	for (int i = 0; i < FS_CARTELLE; i++)
		if (!FS.cartella[i][0]) {
			strncpy(FS.cartella[i], nome, sizeof(FS.cartella[0]) - 1);
			return 0;
		}
	return FS_EIO;
}

/* una cartella sola alla volta: quella dei dati. I nomi che cominciano con un'altra cartella si saltano. */
static char fs_dir[FS_NOME];

FS_FORSE SceUID sceIoDopen(const char *nome)
{
	if (fs_no())
		return FS_EIO;
	bool c = !FS.cartelle_vere;
	for (int i = 0; i < FS_CARTELLE; i++)
		c = c || strcmp(FS.cartella[i], nome) == 0;
	if (!c)
		return FS_ENOENT;
	strncpy(fs_dir, nome, sizeof(fs_dir) - 1);
	FS.dread_i = 0;
	return 0x40020001;
}

FS_FORSE int sceIoDread(SceUID fd, SceIoDirent *d)
{
	(void)fd;
	const size_t l = strlen(fs_dir);
	if (fs_no())
		return FS_EIO;
	for (; FS.dread_i < FS_N; FS.dread_i++) {
		if (FS.dread_no && FS.dread_volte && FS.dread_i + 1 >= FS.dread_no) {
			FS.dread_volte--;
			return FS_EIO;
		}
		const char *n = FS.f[FS.dread_i].nome;
		if (strncmp(n, fs_dir, l) == 0 && n[l] == '/' && !strchr(n + l + 1, '/')) {
			strncpy(d->d_name, n + l + 1, sizeof(d->d_name) - 1);
			FS.dread_i++;
			return 1;
		}
	}
	for (int i = 0; FS.sottocartelle && i < FS_CARTELLE; i++) { /* una volta sola: chi le legge ne toglie una alla volta */
		const char *n = FS.cartella[i];
		if (strncmp(n, fs_dir, l) == 0 && n[l] == '/' && !strchr(n + l + 1, '/')) {
			strncpy(d->d_name, n + l + 1, sizeof(d->d_name) - 1);
			d->d_stat.st_mode = 0x1000;
			return 1;
		}
	}
	return 0;
}

FS_FORSE int sceIoRmdir(const char *nome)
{
	const size_t l = strlen(nome);
	if (fs_no())
		return FS_EIO;
	for (int i = 0; i < FS_N; i++)
		if (strncmp(FS.f[i].nome, nome, l) == 0 && FS.f[i].nome[l] == '/')
			return FS_EEXIST; /* non vuota */
	int io = -1;
	for (int i = 0; i < FS_CARTELLE; i++) {
		if (strncmp(FS.cartella[i], nome, l) == 0 && FS.cartella[i][l] == '/')
			return FS_EEXIST;
		if (strcmp(FS.cartella[i], nome) == 0)
			io = i;
	}
	if (io < 0)
		return FS_ENOENT;
	FS.cartella[io][0] = '\0';
	return 0;
}

FS_FORSE int sceIoDclose(SceUID fd)
{
	(void)fd;
	return fs_no() ? FS_EIO : 0;
}

FS_FORSE int sceKernelGetOpenPsId(SceKernelOpenPsId *id)
{
	if (FS.psid_no)
		return FS_EIO;
	memcpy(id->id, FS.psid, sizeof(FS.psid));
	return 0;
}

FS_FORSE int sceKernelCreateLwMutex(SceKernelLwMutexWork *m, const char *nome, unsigned a, int n, const void *o)
{
	(void)nome, (void)a, (void)n, (void)o;
	*m = 0;
	return 0;
}
FS_FORSE int sceKernelLockLwMutex(SceKernelLwMutexWork *m, int n, unsigned *t)
{
	(void)n, (void)t;
	return ++*m == 1 ? 0 : -1;
}
FS_FORSE int sceKernelUnlockLwMutex(SceKernelLwMutexWork *m, int n)
{
	(void)n;
	return --*m == 0 ? 0 : -1;
}

#endif
