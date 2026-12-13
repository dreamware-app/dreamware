/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "videodec_async.h"

#include "dw/log.h"

#include <taihen.h>

#include <stddef.h>
#include <string.h>

/* NID dal database di VitaSDK (db/360/SceAvcodecUser.yml): dati di interoperabilità */
static const struct {
	const char *name;
	uint32_t nid;
	size_t offset; /* campo di dwa_api */
} k_funcs[] = {
	{"sceVideodecInitLibraryNongameapp", 0x26F3C35D, offsetof(dwa_api, init_library)},
	{"sceAvcdecQueryDecoderMemSizeNongameapp", 0xFA072F66, offsetof(dwa_api, query_mem)},
	{"sceAvcdecCreateDecoderNongameapp", 0x3102196C, offsetof(dwa_api, create_decoder)},
	{"sceAvcdecDecodeAuNongameapp", 0x867C75AD, offsetof(dwa_api, decode_au)},
	{"sceAvcdecDecodeGetPictureNongameapp", 0xCF3CFC70, offsetof(dwa_api, get_picture)},
	{"sceVideodecSetConfig", 0x9B871779, offsetof(dwa_api, set_config)},
	{"sceAvcdecSetLowDelayModeNongameapp", 0xD57F82C1, offsetof(dwa_api, low_delay)},
	{"sceAvcdecDecodeAvailableSize", 0x441673E3, offsetof(dwa_api, available_size)},
};

/* librerie note del modulo, solo per dire nel log dove sta ogni funzione */
static const struct {
	const char *name;
	uint32_t nid;
} k_libs[] = {
	{"SceVideodecUser", 0x163C3727},
	{"SceVideodecAsyncUser", 0x7D00D21F},
	{"SceVideodecLowDelayUser", 0x6354EEFF},
};

/* nome del modulo caricato che esporta il decoder (il primo che risponde) */
static const char *const k_modules[] = {"SceAvcodecUser", "SceAvcodec", "SceVideodecUser"};

static dwa_api g_api;
static bool g_done;

const dwa_api *dwa_get(void)
{
	if (g_done)
		return &g_api;
	g_done = true;
	memset(&g_api, 0, sizeof(g_api));
	for (size_t i = 0; i < sizeof(k_funcs) / sizeof(k_funcs[0]); i++) {
		uintptr_t addr = 0;
		const char *mod = NULL;
		int r = -1;
		for (size_t m = 0; m < sizeof(k_modules) / sizeof(k_modules[0]) && !addr; m++) {
			r = taiGetModuleExportFunc(k_modules[m], TAI_ANY_LIBRARY, k_funcs[i].nid, &addr);
			if (r < 0)
				addr = 0;
			else
				mod = k_modules[m];
		}
		if (!addr) {
			DW_LOGI("decoder asincrono: %s (0x%08x) non trovata (0x%08x)", k_funcs[i].name, (unsigned)k_funcs[i].nid,
			        (unsigned)r);
			continue;
		}
		const char *lib = "?";
		for (size_t l = 0; l < sizeof(k_libs) / sizeof(k_libs[0]); l++) {
			uintptr_t a2 = 0;
			if (taiGetModuleExportFunc(mod, k_libs[l].nid, k_funcs[i].nid, &a2) >= 0 && a2 == addr) {
				lib = k_libs[l].name;
				break;
			}
		}
		memcpy((char *)&g_api + k_funcs[i].offset, &addr, sizeof(void *));
		DW_LOGI("decoder asincrono: %s trovata in %s/%s a 0x%08x", k_funcs[i].name, mod, lib, (unsigned)addr);
	}
	return &g_api;
}

bool dwa_complete(const dwa_api *a)
{
	return a && a->init_library && a->query_mem && a->create_decoder && a->decode_au && a->get_picture;
}
