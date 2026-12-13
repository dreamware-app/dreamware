# OpenSSL: GHASH NEON e AES per ARMv7 (solo build Vita)

Due routine in assembly di [OpenSSL](https://github.com/openssl/openssl), tag `openssl-4.1.1`,
licenza **Apache-2.0** (`LICENSE.txt`, compatibile con AGPL-3.0-or-later). Servono solo alla
build per PS Vita (Cortex-A9 con NEON), per abbassare il costo della crittografia dello stream
Remote Play: sul PC resta Mbed TLS. Scelta dell'utente del 2026-12-08 (vedi
`research_notes/Decifratura hardware Vita/sintesi.md`).

| File | Origine nell'albero di OpenSSL | Uso in Dreamware |
|---|---|---|
| `perlasm/ghash-armv4.pl` | `crypto/modes/asm/ghash-armv4.pl` | `gcm_init_neon`, `gcm_gmult_neon`, `gcm_ghash_neon`: il GHASH del GMAC di Takion |
| `perlasm/aes-armv4.pl` | `crypto/aes/asm/aes-armv4.pl` | `AES_set_encrypt_key`, `AES_encrypt`: keystream di GKCrypt e chiave del GMAC |
| `perlasm/arm-xlate.pl` | `crypto/perlasm/arm-xlate.pl` | traduttore usato dai due script |
| `include/arch/arm_arch.h` | `include/arch/arm_arch.h` | macro `__ARM_ARCH__` / `__ARM_MAX_ARCH__` incluse dall'assembly |
| `ghash-armv4.S`, `aes-armv4.S` | generati dagli script, **senza modifiche** | compilati in `dwcore` solo per la Vita (`core/CMakeLists.txt`) |

Per rigenerarli (perl di MSYS2), dalla cartella del progetto:

```
perl third_party/openssl/perlasm/ghash-armv4.pl linux32 third_party/openssl/ghash-armv4.S
perl third_party/openssl/perlasm/aes-armv4.pl linux32 third_party/openssl/aes-armv4.S
```

Il codice che li usa è in `core/src/gkcrypt.c` (sezione `DW_OPENSSL_ARM`); la verifica bit a bit
contro Mbed TLS è il comando `bench` dell'app di prova (`vita/probe/stream_test.c`).
